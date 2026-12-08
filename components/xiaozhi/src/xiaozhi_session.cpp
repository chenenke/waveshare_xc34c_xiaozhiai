/* xiaozhi_session.cpp -- the Xiaozhi session state machine (W4).
 *
 * espressif/esp_xiaozhi reports protocol facts only; this file owns the
 * device state (IDLE -> LISTENING -> THINKING -> SPEAKING -> IDLE), the wake
 * word -> listening hand-off, push-to-talk and the reconnect loop.
 *
 * States follow the factory XiaozhiApp.hpp but collapsed to what a voice-first
 * round screen needs. The UI polls xz_state() from its render task.
 */
#include <cstring>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_xiaozhi_chat.h"
#include "esp_xiaozhi_info.h"
#include "esp_xiaozhi_protocol.h"

#include "xiaozhi_internal.h"

static const char *TAG = "xz_session";

namespace xz {

atomic_int  g_state = XZ_OFF;
atomic_bool g_voice_on = false;
atomic_bool g_mic_open = false;
atomic_int  g_up_drops = 0;

static xz_callbacks_t g_cbs;
Pins g_pins = {};
static esp_xiaozhi_chat_handle_t g_chat;
static TaskHandle_t g_task;
static bool g_started = false;
static volatile bool g_running = false;
static EventGroupHandle_t g_ev;
#define EV_NET_READY (1 << 0)
#define EV_STOP      (1 << 1)

// The transport flags the server's bootstrap handed out (esp_xiaozhi_chat_get_info).
// This component speaks WebSocket only: no MQTT engine / UDP probe path is wired,
// so MQTT is never advertised and never selected even if the server offers it.
static bool g_has_ws_cfg = false;
// While the device waits to be claimed: the one-time code for xiaozhi.me.
static char g_activation_code[16] = {0};
// g_chat's lifetime guard: the session task stops/frees the chat while the AFE
// task (audio frames, wake word) and the app's task (push-to-talk) still hold
// the handle -- an unguarded call in that window is a use-after-free (the PTT
// press crash). Everyone takes this lock around their use.
static SemaphoreHandle_t g_chat_lock;
// Last transport progress (CONNECTED / AUDIO_CHANNEL_OPENED), ms: the session
// loop's watchdog clock. A hello handshake takes 1-2 s; a blind 500-ms
// "still connecting?" check tore the chat down mid-hello in a reconnect loop.
static atomic_uint g_alive_ms = 0;
static constexpr int64_t CHAT_STALL_MS = 15000;   // no progress this long: really dead

// ---- listening lifecycle -------------------------------------------------------
// AUTO mode closes the mic itself on trailing silence ("停顿即发送"), MANUAL
// (push-to-talk) only closes when the button is released -- a VAD silence edge
// must NOT end a held utterance mid-word. on_vad() (AFE task) only records
// timestamps; the close decisions run on the session task's 500-ms tick.
static atomic_int  g_listen_mode = 0;       // 0 none / 1 AUTO / 2 MANUAL
static atomic_uint g_listen_start_ms = 0;   // when this round opened
static atomic_uint g_last_speech_ms = 0;    // last VAD-speech frame (debounced)
static atomic_bool g_had_speech = false;    // any speech this round
static atomic_int  g_empty_rounds = 0;      // consecutive silent AUTO rounds
static constexpr unsigned AUTO_SILENCE_CLOSE_MS = 700;    // trailing silence ends the round
static constexpr unsigned AUTO_NO_SPEECH_CLOSE_MS = 8000; // nobody spoke at all
// Transport up, hello not yet run. The CONNECTED event fires on the esp-event
// task (2304-byte stack!): calling esp_xiaozhi_chat_open_audio_channel() there
// (cJSON + a TLS write) overflowed it -- "Core 0 Stack protection fault". The
// handshake runs on the session task instead (16 KB), triggered by this flag.
static atomic_int g_ws_up = 0;

static void alive_touch(void) { atomic_store(&g_alive_ms, (unsigned)(esp_timer_get_time() / 1000)); }

static void set_state(xz_state_t s) {
  atomic_store(&g_state, (int)s);
  if (g_cbs.on_state) g_cbs.on_state(s, nullptr);
}

static void notify_chat_text(bool from_user, const char *text) {
  // The server's live STT transcript on serial: what xiaozhi ACTUALLY heard.
  ESP_LOGI(TAG, "%s: %s", from_user ? "STT" : "LLM", text ? text : "");
  if (g_cbs.on_chat_text) g_cbs.on_chat_text(from_user, text, nullptr);
}

// ---- protocol event plumbing -------------------------------------------------

static void start_listening(int mode) {   // AUTO or MANUAL
  audio_set_voice(true);
  audio_set_wake(false);
  atomic_store(&g_listen_mode, mode);
  atomic_store(&g_listen_start_ms, (unsigned)(esp_timer_get_time() / 1000));
  atomic_store(&g_had_speech, false);
  esp_xiaozhi_chat_send_start_listening(g_chat, mode);
  set_state(XZ_LISTENING);
}

static void stop_listening(void) {
  esp_xiaozhi_chat_send_stop_listening(g_chat);
  audio_set_voice(false);
  atomic_store(&g_listen_mode, 0);
  set_state(XZ_THINKING);
}

// Called from the AFE task on EVERY fetch result (not just edges): it only
// records facts, never decides. A VAD silence edge here used to close the mic
// mid-word in MANUAL mode -- "按住说话只收到一个字".
void on_vad(bool speaking) {
  if (speaking) {
    atomic_store(&g_last_speech_ms, (unsigned)(esp_timer_get_time() / 1000));
    atomic_store(&g_had_speech, true);
  }
}

// Called from the AFE task (xiaozhi_audio.cpp) when WakeNet fires.
void on_wake_word(const char *word) {
  ESP_LOGI(TAG, "wake word: %s", word);
  if (!g_chat_lock || xSemaphoreTake(g_chat_lock, pdMS_TO_TICKS(500)) != pdTRUE) return;
  if (g_chat) {
    atomic_store(&g_empty_rounds, 0);   // explicit user intent: back in the game
    esp_xiaozhi_chat_send_wake_word(g_chat, word);
    start_listening(ESP_XIAOZHI_CHAT_LISTENING_MODE_AUTO);
  }
  xSemaphoreGive(g_chat_lock);
}

// AFE uplink frames (60 ms opus) -> the chat's transport.
void chat_send_audio(const uint8_t *opus, int len) {
  // The hot path: never block long -- during a teardown the frame is dropped.
  if (!g_chat_lock || xSemaphoreTake(g_chat_lock, pdMS_TO_TICKS(100)) != pdTRUE) {
    atomic_fetch_add(&g_up_drops, 1);
    return;
  }
  if (g_chat) esp_xiaozhi_chat_send_audio_data(g_chat, (const char *)opus, len);
  else atomic_fetch_add(&g_up_drops, 1);
  xSemaphoreGive(g_chat_lock);
}

// ---- chat callbacks (run on the chat's tasks) --------------------------------

static void chat_audio_cb(const uint8_t *data, int len, void *ctx) {
  audio_play_opus(data, len);
}

// Transport-level facts (connected / audio channel / goodbye) arrive on the
// ESP event loop as bits, not through the chat callback's event enum.
static void chat_transport_event(void *arg, esp_event_base_t base, int32_t id, void *) {
  if (!g_chat) return;
  switch (id) {
    case ESP_XIAOZHI_CHAT_EVENT_CONNECTED:
      alive_touch();   // hello is starting: the watchdog must not shoot it down
      ESP_LOGI(TAG, "connected");
      atomic_store(&g_ws_up, 1);   // the session task opens the audio channel (stack!)
      break;
    case ESP_XIAOZHI_CHAT_EVENT_AUDIO_CHANNEL_OPENED: {
      alive_touch();
      set_state(XZ_IDLE);
      audio_set_wake(true);
      esp_xiaozhi_chat_audio_t p = {};
      if (esp_xiaozhi_chat_get_audio_params(g_chat, &p) == ESP_OK)
        ESP_LOGI(TAG, "audio: %s %d Hz %d ch %d ms", p.format ? p.format : "?",
                 p.sample_rate, p.channels, p.frame_duration);
      break;
    }
    case ESP_XIAOZHI_CHAT_EVENT_AUDIO_CHANNEL_CLOSED:
    case ESP_XIAOZHI_CHAT_EVENT_DISCONNECTED:
    case ESP_XIAOZHI_CHAT_EVENT_SERVER_GOODBYE:
      audio_set_voice(false);
      set_state(XZ_CONNECTING);   // the session task retries
      break;
    default:
      break;
  }
}

static void chat_event_cb(esp_xiaozhi_chat_event_t event, void *data, void *ctx) {
  switch (event) {
    case ESP_XIAOZHI_CHAT_EVENT_CHAT_TTS_STATE: {
      auto *tts = (esp_xiaozhi_chat_tts_state_t *)data;
      if (tts->state == ESP_XIAOZHI_CHAT_TTS_STATE_START) {
        audio_set_wake_strict(true);   // echo of a spoken wake phrase must not retrigger
        set_state(XZ_SPEAKING);
      } else if (tts->state == ESP_XIAOZHI_CHAT_TTS_STATE_STOP) {
        audio_set_wake_strict(false);
        // Continuous conversation: after a reply, the mic reopens right away
        // (AUTO mode, closes itself on trailing silence) -- the user talks on
        // without touching the button. After two silent rounds (nobody said
        // anything), fall back to wake-word mode so it cannot chatter in a
        // loop; 唤醒 or a PTT press re-arms it.
        if (g_chat && atomic_load(&g_empty_rounds) < 2) {
          start_listening(ESP_XIAOZHI_CHAT_LISTENING_MODE_AUTO);
        } else {
          audio_set_wake(true);
          set_state(XZ_IDLE);
        }
      }
      break;
    }
    case ESP_XIAOZHI_CHAT_EVENT_CHAT_TEXT: {
      auto *t = (esp_xiaozhi_chat_text_data_t *)data;
      notify_chat_text(t->role == ESP_XIAOZHI_CHAT_TEXT_ROLE_USER, t->text);
      break;
    }
    case ESP_XIAOZHI_CHAT_EVENT_CHAT_ERROR: {
      auto *e = (esp_xiaozhi_chat_error_info_t *)data;
      ESP_LOGW(TAG, "chat error: %s (%s)", esp_err_to_name(e->code), e->source);
      break;
    }
    default:
      break;
  }
}

// ---- network wait -------------------------------------------------------------

static void net_event_cb(void *arg, esp_event_base_t base, int32_t id, void *data) {
  if (base == IP_EVENT && (id == IP_EVENT_STA_GOT_IP || id == IP_EVENT_PPP_GOT_IP)) {
    xEventGroupSetBits(g_ev, EV_NET_READY);
  }
}

static bool wait_network(void) {
  // Already up? (the shell connects WiFi before the app starts)
  esp_netif_t *st = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  if (st) {
    esp_netif_ip_info_t ip = {};
    if (esp_netif_get_ip_info(st, &ip) == ESP_OK && ip.ip.addr) return true;
  }
  esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, net_event_cb, nullptr);
  EventBits_t bits = xEventGroupWaitBits(g_ev, EV_NET_READY | EV_STOP, pdFALSE, pdFALSE,
                                         pdMS_TO_TICKS(15000));
  esp_event_handler_unregister(IP_EVENT, ESP_EVENT_ANY_ID, net_event_cb);
  return (bits & EV_NET_READY) != 0;
}

// ---- server bootstrap (the missing "websocket" NVS namespace) -------------------
//
// esp_xiaozhi_websocket_start() reads its url/token from the NVS namespace
// "websocket" READ-ONLY: the namespace must exist and hold a url before the
// chat can ever start. The official way to fill it is the HTTP bootstrap
// (esp_xiaozhi_chat_get_info): the device POSTs its board facts to the OTA
// endpoint, the answer carries the WebSocket/MQTT endpoints -- which the
// component persists into NVS itself -- and, for an unbound device, an
// activation challenge. The user claims the device by entering the one-time
// code at xiaozhi.me; esp_xiaozhi_chat_activate() polls until the server
// confirms. This is the test_app's init sequence + the README's flow.

static constexpr int64_t ACTIVATION_TIMEOUT_MS = 300000;   // 5 min to type the code
static constexpr int64_t ACTIVATION_POLL_MS = 3000;

// Previously persisted transport config: lets a session start when the OTA
// endpoint is unreachable but the device was already activated once.
static bool have_saved_websocket_url(void) {
  nvs_handle_t h = 0;
  if (nvs_open("websocket", NVS_READONLY, &h) != ESP_OK) return false;
  size_t n = 0;
  const bool ok = nvs_get_str(h, "url", nullptr, &n) == ESP_OK && n > 1;
  nvs_close(h);
  return ok;
}

static bool server_bootstrap(void) {
  // What this device actually speaks: neither MCP engine nor MQTT/UDP probes.
  esp_xiaozhi_protocol_capabilities_t caps = {};
  caps.mcp = false;
  caps.mcp_20260728 = false;
  caps.udp_probe = false;
  esp_xiaozhi_protocol_set_capabilities(&caps);

  esp_xiaozhi_chat_info_t info = {};
  esp_err_t err = esp_xiaozhi_chat_get_info(&info);
  bool ok = false;
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "bootstrap failed (%s); trying the saved transport config",
             esp_err_to_name(err));
    ok = g_has_ws_cfg = have_saved_websocket_url();
  } else {
    g_has_ws_cfg = info.has_websocket_config;
    if (g_has_ws_cfg)
      ESP_LOGI(TAG, "bootstrap ok; websocket config persisted (server %s MQTT)",
               info.has_mqtt_config ? "also offers" : "does not offer");
    ok = g_has_ws_cfg;
    if (info.has_activation_code && info.activation_code) {
      strncpy(g_activation_code, info.activation_code, sizeof g_activation_code - 1);
      g_activation_code[sizeof g_activation_code - 1] = 0;
      set_state(XZ_ACTIVATING);
      ESP_LOGI(TAG, "device not bound: enter the code %s at xiaozhi.me (settings - "
               "add device)", g_activation_code);
      const int64_t t0 = esp_timer_get_time() / 1000;
      err = ESP_ERR_TIMEOUT;
      while (g_running) {
        err = esp_xiaozhi_chat_activate(&info, nullptr);   // activation v1
        if (err == ESP_OK) {
          ESP_LOGI(TAG, "device activated");
          break;
        }
        if (err != ESP_ERR_TIMEOUT) {   // 202 = pending: the user hasn't typed it yet
          ESP_LOGW(TAG, "activate: %s", esp_err_to_name(err));
          break;
        }
        if (esp_timer_get_time() / 1000 - t0 > ACTIVATION_TIMEOUT_MS) {
          ESP_LOGW(TAG, "activation timed out; will retry");
          break;
        }
        xEventGroupWaitBits(g_ev, EV_STOP, pdFALSE, pdFALSE, pdMS_TO_TICKS(ACTIVATION_POLL_MS));
      }
      g_activation_code[0] = 0;
      ok = err == ESP_OK && g_has_ws_cfg;   // a failed binding: retry the whole round
    }
  }
  esp_xiaozhi_chat_free_info(&info);
  return ok;
}

// ---- session task --------------------------------------------------------------

static void session_task(void *) {
  // The stack lives in the shell's world; the heavy AFE/opus allocations happen
  // in audio_start() with their own caps.
  set_state(XZ_STARTING);
  if (!audio_start()) {
    ESP_LOGE(TAG, "audio pipeline failed to start");
    set_state(XZ_ERROR);
    g_task = nullptr;
    vTaskDelete(nullptr);
    return;
  }

  bool announced = false;
  while (g_running) {
    if (!wait_network()) {
      if (!announced) { ESP_LOGW(TAG, "no network yet; the UI can set WiFi"); announced = true; }
      set_state(XZ_CONNECTING);
      EventBits_t b = xEventGroupWaitBits(g_ev, EV_STOP, pdFALSE, pdFALSE, pdMS_TO_TICKS(3000));
      if (b & EV_STOP) break;
      continue;
    }
    announced = false;

    // The missing step: the HTTP bootstrap that fills NVS "websocket" (url,
    // token) and -- first boot -- binds the device through the activation code.
    if (!server_bootstrap()) {
      set_state(XZ_CONNECTING);
      EventBits_t b = xEventGroupWaitBits(g_ev, EV_STOP, pdFALSE, pdFALSE, pdMS_TO_TICKS(5000));
      if (b & EV_STOP) break;
      continue;
    }

    esp_xiaozhi_chat_config_t cfg = ESP_XIAOZHI_CHAT_DEFAULT_CONFIG();
    cfg.audio_callback = chat_audio_cb;
    cfg.event_callback = chat_event_cb;
    cfg.has_websocket_config = g_has_ws_cfg;   // from the bootstrap (or the saved NVS)
    cfg.has_mqtt_config = false;               // no MQTT/UDP path in this component
    esp_xiaozhi_chat_handle_t hd = 0;
    esp_err_t err = esp_xiaozhi_chat_init(&cfg, &hd);
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "chat_init: %s", esp_err_to_name(err));
      set_state(XZ_ERROR);
      break;
    }
    g_chat = hd;
    esp_event_handler_register(ESP_XIAOZHI_CHAT_EVENTS, ESP_EVENT_ANY_ID, chat_transport_event, nullptr);
    set_state(XZ_CONNECTING);
    alive_touch();   // the connect attempt itself is progress
    err = esp_xiaozhi_chat_start(hd);
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "chat_start: %s", esp_err_to_name(err));
      xSemaphoreTake(g_chat_lock, portMAX_DELAY);
      esp_xiaozhi_chat_deinit(hd);
      g_chat = 0;
      xSemaphoreGive(g_chat_lock);
      set_state(XZ_CONNECTING);
      xEventGroupWaitBits(g_ev, EV_STOP, pdFALSE, pdFALSE, pdMS_TO_TICKS(5000));
      continue;
    }
    // Connected: run until the task is asked to stop. The hello handshake runs
    // HERE (16 KB of stack: the cJSON + TLS-write chain overflowed the 2304-byte
    // esp-event task it used to run on). Reconnects are driven by the DISCONNECTED
    // event setting XZ_CONNECTING; the CONNECTED event re-arms g_ws_up.
    while (g_running) {
      EventBits_t b = xEventGroupWaitBits(g_ev, EV_STOP, pdFALSE, pdFALSE, pdMS_TO_TICKS(200));
      if (b & EV_STOP) break;
      if (atomic_exchange(&g_ws_up, 0) && g_chat) {   // transport just (re)connected
        alive_touch();
        ESP_LOGI(TAG, "opening audio channel");
        xSemaphoreTake(g_chat_lock, portMAX_DELAY);
        esp_err_t e = g_chat ? esp_xiaozhi_chat_open_audio_channel(g_chat, nullptr, nullptr, 0)
                             : ESP_ERR_INVALID_STATE;
        xSemaphoreGive(g_chat_lock);
        if (e != ESP_OK) {   // hello failed (timeout/rejected): restart the chat
          ESP_LOGW(TAG, "hello: %s; restarting the chat", esp_err_to_name(e));
          break;
        }
        continue;   // opened: the OPENED event set XZ_IDLE
      }
      if (!esp_xiaozhi_chat_is_audio_channel_opened(hd) &&
          atomic_load(&g_state) == XZ_CONNECTING &&
          (int64_t)(esp_timer_get_time() / 1000) - (int64_t)atomic_load(&g_alive_ms) > CHAT_STALL_MS) {
        ESP_LOGW(TAG, "chat stalled %lld s: restarting it",
                 (long long)CHAT_STALL_MS / 1000);
        break;  // fall out and re-init a fresh session
      }
      // AUTO listening lifecycle, decided here (the session task owns g_chat):
      // trailing silence after speech closes the round ("停顿即发送", debounced
      // against VAD flicker); a round where nobody spoke closes too and counts
      // toward falling back to wake-word mode.
      if (atomic_load(&g_state) == XZ_LISTENING &&
          atomic_load(&g_listen_mode) == (int)ESP_XIAOZHI_CHAT_LISTENING_MODE_AUTO) {
        const unsigned now = (unsigned)(esp_timer_get_time() / 1000);
        if (atomic_load(&g_had_speech)) {
          if (now - atomic_load(&g_last_speech_ms) > AUTO_SILENCE_CLOSE_MS) {
            atomic_store(&g_empty_rounds, 0);   // a real utterance was captured
            stop_listening();
          }
        } else if (now - atomic_load(&g_listen_start_ms) > AUTO_NO_SPEECH_CLOSE_MS) {
          const int n = atomic_fetch_add(&g_empty_rounds, 1) + 1;
          ESP_LOGI(TAG, "listening round was silent (%d): closing", n);
          stop_listening();
        }
      }
    }
    xSemaphoreTake(g_chat_lock, portMAX_DELAY);   // users (AFE/main task) drain out, then it is ours
    esp_event_handler_unregister(ESP_XIAOZHI_CHAT_EVENTS, ESP_EVENT_ANY_ID, chat_transport_event);
    g_chat = 0;          // from here every user that gets the lock sees a dead session
    esp_xiaozhi_chat_stop(hd);   // aborts an in-flight hello itself (CANCELLED), by design
    esp_xiaozhi_chat_deinit(hd);
    xSemaphoreGive(g_chat_lock);
    if (!g_running) break;
  }
  audio_stop();
  set_state(XZ_OFF);
  g_task = nullptr;
  vTaskDelete(nullptr);
}

}  // namespace xz

// ---- public C API ---------------------------------------------------------------

using namespace xz;

int xz_start(const xz_pins_t *pins, const xz_callbacks_t *cbs) {
  if (g_started) return 0;
  g_started = true;
  g_running = true;
  if (pins) {
    g_pins = { pins->i2c_sda, pins->i2c_scl, pins->i2s_mclk, pins->i2s_sclk,
               pins->i2s_lrck, pins->i2s_dout, pins->i2s_din, pins->amp_en };
  }
  if (cbs) g_cbs = *cbs; else memset(&g_cbs, 0, sizeof g_cbs);
  atomic_store(&g_state, (int)XZ_STARTING);
  if (!g_ev) g_ev = xEventGroupCreate();
  if (!g_chat_lock) g_chat_lock = xSemaphoreCreateMutex();
  xEventGroupClearBits(g_ev, EV_STOP);
  // 16 KB: the chat callbacks only forward pointers, but the HTTP bootstrap
  // (TLS handshake inside esp_xiaozhi_chat_get_info) runs on this stack too.
  if (xTaskCreate(session_task, "xz_session", 16 * 1024, nullptr, 4, &g_task) != pdPASS) {
    g_running = false;
    g_started = false;
    atomic_store(&g_state, (int)XZ_ERROR);
    return -1;
  }
  return 0;
}

void xz_stop(void) {
  if (!g_started) return;
  g_running = false;
  if (g_ev) xEventGroupSetBits(g_ev, EV_STOP);
  while (g_task) vTaskDelay(pdMS_TO_TICKS(10));
  g_started = false;
}

xz_state_t xz_state(void) { return (xz_state_t)atomic_load(&g_state); }

const char *xz_activation_code(void) { return g_activation_code; }

const char *xz_state_name(xz_state_t s) {
  switch (s) {
    case XZ_OFF: return "off";
    case XZ_STARTING: return "starting";
    case XZ_CONNECTING: return "connecting";
    case XZ_ACTIVATING: return "activating";
    case XZ_IDLE: return "idle";
    case XZ_LISTENING: return "listening";
    case XZ_THINKING: return "thinking";
    case XZ_SPEAKING: return "speaking";
    case XZ_ERROR: return "error";
  }
  return "?";
}

void xz_set_volume(int vol) {
  if (vol < 0) vol = 0;
  if (vol > 100) vol = 100;
  xz_audio_set_volume(vol);   // provided by xiaozhi_audio.cpp
}

int xz_volume(void) { return xz_audio_get_volume(); }

void xz_talk_press(void) {
  if (!g_chat_lock || xSemaphoreTake(g_chat_lock, portMAX_DELAY) != pdTRUE) return;
  if (g_chat) {
    const xz_state_t st = xz_state();
    if (st == XZ_SPEAKING) {
      esp_xiaozhi_chat_send_abort_speaking(g_chat, ESP_XIAOZHI_CHAT_ABORT_SPEAKING_REASON_STOP_LISTENING);
      audio_set_wake_strict(false);
    }
    atomic_store(&g_empty_rounds, 0);   // explicit user intent: re-arm the chat
    start_listening(ESP_XIAOZHI_CHAT_LISTENING_MODE_MANUAL);
  }
  xSemaphoreGive(g_chat_lock);
}

void xz_talk_release(void) {
  if (!g_chat_lock || xSemaphoreTake(g_chat_lock, portMAX_DELAY) != pdTRUE) return;
  if (g_chat && xz_state() == XZ_LISTENING) stop_listening();
  xSemaphoreGive(g_chat_lock);
}
