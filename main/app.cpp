/* app.cpp -- the p4frame shell.
 *
 * Extracted from espos' nano_386.ino.cpp (the Tab5 PC application): the whole
 * board bring-up and user-interface shell is kept verbatim in behaviour, and
 * the x86 emulator that used to own the central screen area is replaced by
 * the application API in app.h.
 *
 *   Core 0 (display_task): polls keyboard, touch, battery, serial, WiFi and
 *   the clock; ~30 fps calls app_render() and PPA-rotates its canvas into the
 *   panel's portrait frame buffer; the side bars (side_ui.h) live in the
 *   margins; the settings panel (settings_ui.h) takes over the screen while
 *   open, exactly as on the Tab5 PC.
 *   Core 1 (loop()): calls app_update() in a tight loop -- the emulator's
 *   slot, now yours.
 *
 * Serial console (the framework-relevant subset of the PC's):
 *   S (stats) | F (dump the app canvas, tools/shot.py) | P (the panel's frame
 *   buffer, tools/shot.py --panel) | type <text> (\n Enter, \e Esc, \b
 *   Backspace, \t Tab) | mouse <gain> | wifi on|off | wifi <ssid> <password>
 *   | ip | panel | shot (a screenshot to /sdcard/screenshots) | clock [...] |
 *   sdbench | i2c <addr> <reg> [<val>] | i2cwatch 0|1
 */
#include <Arduino.h>
#include <M5Unified.h>
#include <M5GFX.h>
#include <SD_MMC.h>
#include <lgfx/v1/platforms/esp32p4/Panel_DSI.hpp>
#include <driver/ppa.h>
#include <esp_cache.h>
#include <soc/ext_mem_defs.h>
#ifdef ESP386_TARGET_XC34C
#include <soc/mipi_dsi_host_struct.h>   // "dsi" diagnostics: latched host error bits
#endif
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <atomic>

#include "frame_config.h"
#include "app.h"
#include "xiaozhi.h"   // serial "xz": the session's state / activation code / volume

static constexpr const char* FIRMWARE_VERSION = "p4frame 1.0";
// The plain-named screen constants the UI modules were written against (the sketch had these at file scope).
static constexpr int SCR_W = frame::SCR_W, SCR_H = frame::SCR_H;
// where the app's canvas goes: centred 960 x 720 of the logical desktop, the side bars beside it
static constexpr int OUT_W = frame::APP_W, OUT_H = frame::APP_H, OUT_X = (frame::SCR_W - OUT_W) / 2;
static int64_t g_frame_us = 33333;                 // canvas refresh: ~30 fps

static PC* g_pc = nullptr;                         // the stand-in (frame_config.h): power handshake only
static uint16_t* g_app_fb = nullptr;               // the application's canvas (app_render draws here)
static uint16_t* g_panel_fb = nullptr;
static ppa_client_handle_t g_ppa = nullptr;
static int g_rot = 1;                              // 1 = landscape, 3 = upside down (docked in the keyboard)
static std::atomic<bool> g_pc_off{false};          // the canvas off: "Tap POWER to turn it on", as the PC was
static std::atomic<bool> g_pc_stopped{false};

struct Stats { uint32_t frames, skipped, ppa_errors; uint64_t ppa_us, refresh_us; };
static Stats g_stats = {};

// ---- input for the app ----------------------------------------------------------------------------------------
// Keys and pointer events arrive from core 0 (keyboard, touch, serial) and are queued; core 1's app_update
// drains the queue between ticks (the emulator handed them to its keyboard controller the same way).
struct InputEvent { int8_t kind; int8_t down_or_buttons; int16_t code_or_dx, dy; };   // kind 0: key, 1: mouse
static QueueHandle_t g_input;   // created in setup()
static int g_ptr_x = frame::APP_W / 2, g_ptr_y = frame::APP_H / 2;   // the app's pointer (integrated, clamped)
static uint8_t g_ptr_buttons = 0;

static void input_put(const InputEvent& e) {
  if (xQueueSend(g_input, &e, 0) != pdTRUE) Serial.println("input: queue full, event dropped");
}

// "tap x y <hold>" diagnostics: release the synthesized press from a timer so
// the serial command returns immediately and the UI keeps running.
static void tap_up_cb(void *) { input_put({1, 0, 0, 0}); }
static esp_timer_handle_t s_tap_timer;
static void tap_up_after(int ms) {
  if (!s_tap_timer) {
    const esp_timer_create_args_t a = { .callback = tap_up_cb, .arg = nullptr,
                                        .dispatch_method = ESP_TIMER_TASK,
                                        .name = "tap_up", .skip_unhandled_events = true };
    if (esp_timer_create(&a, &s_tap_timer) != ESP_OK) { input_put({1, 0, 0, 0}); return; }
  }
  esp_timer_stop(s_tap_timer);
  esp_timer_start_once(s_tap_timer, (uint64_t)ms * 1000);
}

#ifdef ESP386_TARGET_XC34C
// The round-screen device is a touch UI, not a PC touchpad: the pointer sits
// under the finger (absolute), so taps land where the finger touched.
void touch_pointer_warp(int x, int y) {
  if (x < 0) x = 0;
  if (x >= frame::APP_W) x = frame::APP_W - 1;
  if (y < 0) y = 0;
  if (y >= frame::APP_H) y = frame::APP_H - 1;
  g_ptr_x = x;
  g_ptr_y = y;
}
#endif

// The volume keys of an attached keyboard (keyboard.h): no emulator mixer here, the value is kept for the app.
static uint8_t g_volume = 160;
static void set_volume(int v) { g_volume = (uint8_t)constrain(v, 0, 255); }

// The shell's settings (brightness, side bars, WiFi, the clock's zone) and the shared I2C bus's lock
// (codec, touch, backlight): in the PC firmware these lived in audio.h, which the framework leaves out.
#include <Preferences.h>
static Preferences g_prefs;
static SemaphoreHandle_t g_i2c_lock;
// Serial "diag <mask>": NVS-backed boot-time subsystem skips for bisecting the
// black-screen cause. Bits: 1=usb 2=ppa 4=sd 8=wifi 16=xz(app_init); 99=white test.
static uint8_t g_diag = 0;

#include "keyboard.h"
#include "usb_hid.h"
#include "touch.h"

// ---- the app's power state (the side bar's power button) ------------------------------------------------------
static std::atomic<int> g_hold{0};
static std::atomic<bool> g_held{false};
static bool g_user_pause = false;

static void pc_hold(bool on) {
  if (!on) { --g_hold; return; }
  ++g_hold;
  while (!g_held) vTaskDelay(1);
}

static void pc_set_paused(bool on) {
  if (on == g_user_pause) return;
  g_user_pause = on;
  pc_hold(on);
}

// The side bar's disk LED ticks these (the emulator's counters): inert here, the LED rests.
static uint32_t t386_disk_cmds = 0, t386_disk_hits = 0;
static std::atomic<bool> g_cold_reset{false};   // a reset confirmed (the side bar's RESET, held a second)

// Restart more thoroughly than ESP.restart (see the Tab5 note): here a plain software reset is reliable.
static void tab5_restart() {
  Serial.flush();
  ESP.restart();
}

#include "start_guard.h"
#include "net.h"

// The PC's own network (guest_net.h): nothing is emulated, so its two hooks
// from net.h -- the netif at startup, the link when WiFi comes up -- idle.
static void guest_net_start() {}
static void guest_net_wifi_up() {}

#include "disk_access.h"
#include "clock.h"
#include "web.h"
#include "battery.h"

// ---- machine/install stubs: the settings panel's DOS/Linux tabs, inert in the framework ------------------------
// (machines_scan() finding none makes the panel show "(none yet)" and disable Start, as a card without
// machines did; the entries stay visible so a framework app can repurpose them later.)
struct Machine { char file[40]; char name[32]; };
static Machine g_machines[8];
static int g_machine_count = 0;
static String g_machine;

static void machines_scan() { g_machine_count = 0; }
static String machine_path() { return g_machine; }
static bool machine_name_ok(const char*) { return false; }
static bool machine_name_used(const char*) { return false; }
static void machine_choose(const char* name) { g_machine = name; }
static void install_request(char, const char*) {}
static bool lx_installed(const char*) { return false; }
static void install_mode_run() {}
static void fd_find_isos() {}
static bool fd_install(const char*) { return false; }

// The CD tray the side bar shows: no drive in the framework, "No drive" as a machine without one.
// (cd_drive.h's API, stubbed; the side panel's own g_cd_* widgets stay theirs.)
static int g_cd_drive = -1;
static bool g_cd_busy = false;
static std::atomic<uint32_t> g_cd_seq{0};
static const char* cd_disc() { return ""; }
static String cd_disc_name() { return String(); }
static bool cd_change(const char*) { return false; }

// The installer ISO list of the settings panel's Install ISO dialog (fd_install.h's globals): none found here,
// so the dialog's dropdown says so and its Install stays disabled.
static constexpr int FD_MAX_ISOS = 8;
static String g_fd_isos[FD_MAX_ISOS];
static int g_fd_iso_count = 0;

// No emulator sound: the side bar's speaker LED rests.
static bool g_audio_quiet = true;

static const char* pc_state() {
  return g_pc_stopped ? "stopped" : g_pc_off ? "off" : g_user_pause ? "paused" : "running";
}

// Defined below (the drawing helpers): the screenshot/side-bar UI takes them.
static bool pc_picture(const uint16_t** px, int* w, int* h, int* stride);
static void show_status(const char* line1, const char* line2);

#include "settings_ui.h"
#include "screenshot.h"
#include "side_ui.h"

// ---- drawing helpers -------------------------------------------------------------------------------------------

// A halt that still accepts serial "diag <n>" (the full console lives in display_task, which diag skips).
static void diag_halt() {
  String line;
  for (;;) {
    while (Serial.available()) {
      const char c = (char)Serial.read();
      if (c == '\n' || c == '\r') {
        line.trim();
        if (line.startsWith("diag")) {
          const int m = line.length() > 5 ? line.substring(5).toInt() : -1;
          if (m >= 0) {
            Preferences p;
            p.begin("diag", false);
            p.putUChar("mask", (uint8_t)m);
            p.end();
            Serial.printf("diag -> %d, rebooting\n", m);
            delay(200);
            esp_restart();
          }
          Serial.printf("diag mask=%u (bits: 1 usb, 2 ppa, 4 sd, 8 wifi, 16 xz, 32 cpu-copy; 0 normal; 99 white)\n", g_diag);
        }
        line = "";
      } else if (line.length() < 32) {
        line += c;
      }
    }
    delay(50);
  }
}

// Text drawn by M5GFX goes through the CPU cache; write it back so a later DMA write by the PPA can't be
// overwritten by stale cache lines.
static void fb_sync() {
  fb_msync(g_panel_fb, (size_t)FB_W * FB_H * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE);
}

static void show_status(const char* line1, const char* line2) {
  M5.Display.drawCard(line1, line2);
  fb_sync();
  Serial.printf("status: %s | %s\n", line1, line2);
}

// The app's part of the panel black (its canvas doesn't cover the margins of the area)
static void clear_pc_area() {
  memset(g_panel_fb + (size_t)FB_W * OUT_X, 0, (size_t)FB_W * OUT_W * 2);
  fb_msync(g_panel_fb + (size_t)FB_W * OUT_X, (size_t)FB_W * OUT_W * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
}

// The whole canvas onto the panel, rotated by the PPA (the emulator's ppa_block with the app canvas as the
// source, 1:1, whole-frame). Logical (x, y) -> portrait panel coordinates with the 40-px pad centred.
static void app_canvas_to_panel() {
  const int64_t t0 = esp_timer_get_time();
#ifdef ESP386_TARGET_XC34C
  if (g_diag & 32) {   // diag bit5: CPU copy instead of the PPA op (is the PPA the stream killer?)
    memcpy(g_panel_fb, g_app_fb, (size_t)FB_W * FB_H * 2);
    fb_sync();
    ++g_stats.frames;
    g_stats.ppa_us += esp_timer_get_time() - t0;
    return;
  }
#endif
  ppa_srm_oper_config_t op = {};
  op.in.buffer = g_app_fb;
  op.in.pic_w = frame::APP_W;
  op.in.pic_h = frame::APP_H;
  op.in.block_w = frame::APP_W;
  op.in.block_offset_x = 0;
  op.in.block_offset_y = 0;
  op.in.block_h = frame::APP_H;
  op.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
  op.out.buffer = g_panel_fb;
  op.out.buffer_size = FB_W * FB_H * 2;
  op.out.pic_w = FB_W;
  op.out.pic_h = FB_H;
  op.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
#ifdef ESP386_TARGET_XC34C
  // Square 800x800 glass: logical == panel coords; the PPA pass degenerates to
  // a straight DMA copy (still the right cache owner for the panel fb).
  (void)g_rot;
  op.rotation_angle = PPA_SRM_ROTATION_ANGLE_0;
  op.out.block_offset_x = 0;
  op.out.block_offset_y = 0;
#else
  if (g_rot == 1) {           // logical (x, y) -> panel (799 - y, x), 40-px pad centred
    op.rotation_angle = PPA_SRM_ROTATION_ANGLE_270;
    op.out.block_offset_x = FB_W - PANEL_PAD - frame::SCR_H;
    op.out.block_offset_y = OUT_X;
  } else {                    // logical (x, y) -> panel (y + PAD, 1279 - x)
    op.rotation_angle = PPA_SRM_ROTATION_ANGLE_90;
    op.out.block_offset_x = PANEL_PAD;
    op.out.block_offset_y = FB_H - (OUT_X + frame::SCR_H);
  }
#endif
  op.scale_x = 1;
  op.scale_y = 1;
  op.mode = PPA_TRANS_MODE_BLOCKING;
  if (ppa_do_scale_rotate_mirror(g_ppa, &op) == ESP_OK) ++g_stats.frames;
  else ++g_stats.ppa_errors;
  g_stats.ppa_us += esp_timer_get_time() - t0;
}

// The canvas' pixels for a screenshot (screenshot.h): the PPA wrote the panel, read through the uncached alias
static bool pc_picture(const uint16_t** px, int* w, int* h, int* stride) {
  if (!g_app_fb) return false;
  *px = g_app_fb; *w = frame::APP_W; *h = frame::APP_H; *stride = frame::APP_W;
  return true;
}

// Typed text: one key event every KEY_STEP_MS (a program's input buffer fills at once otherwise)
static constexpr int64_t KEY_STEP_MS = 25;
static String g_typing;
static int64_t g_type_next = 0;

// The USB HID code (and Shift) that types an ASCII character, US layout; false if none does.
static bool ascii_to_hid(char c, uint8_t& code, bool& shift) {
  static const char lower[] = "abcdefghijklmnopqrstuvwxyz1234567890\n\x1b\b\t -=[]\\#;'`,./";
  static const char upper[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()\n\x1b\b\t _+{}|~:\"~<>?";
  for (int i = 0; lower[i]; ++i) {
    if (lower[i] == c) { code = 0x04 + i; shift = false; return true; }
    if (upper[i] == c) { code = 0x04 + i; shift = true; return true; }
  }
  return false;
}

static void type_poll() {
  const int64_t now = esp_timer_get_time() / 1000;
  if (g_typing.isEmpty() || now < g_type_next) return;
  uint8_t code;
  bool shift;
  if (ascii_to_hid(g_typing[0], code, shift)) {
    if (shift) pc_key(true, LK_LSHIFT);
    pc_key(true, HID_TO_LINUX[code]);
    pc_key(false, HID_TO_LINUX[code]);
    if (shift) pc_key(false, LK_LSHIFT);
  }
  g_typing.remove(0, 1);
  g_type_next = now + KEY_STEP_MS;
}

static String unescape(const String& s) {
  String out;
  for (size_t i = 0; i < s.length(); ++i) {
    if (s[i] != '\\' || i + 1 == s.length()) { out += s[i]; continue; }
    const char c = s[++i];
    out += c == 'n' ? '\n' : c == 'e' ? '\x1b' : c == 'b' ? '\b' : c == 't' ? '\t' : c;
  }
  return out;
}

static void print_stats() {
  static int64_t t_last = 0;
  static Stats st_last = {};
  const int64_t now = esp_timer_get_time();
  const double dt = (now - t_last) / 1e6;
  const uint32_t frames = g_stats.frames - st_last.frames, skipped = g_stats.skipped - st_last.skipped;
  Serial.printf("p4frame %s | %.1f fps drawn, %.1f unchanged | PPA %.1f ms%s | backlight %u | keyboard %s, %u keys | "
                "taps %u + %u right | psram free %u | internal free %u (lowest %u, largest block %u)\n",
                FIRMWARE_VERSION, frames / dt, skipped / dt,
                frames ? (g_stats.ppa_us - st_last.ppa_us) / 1000.0 / frames : 0.0,
                g_stats.ppa_errors ? ", PPA errors!" : "", (unsigned)g_side_bri,
                g_kbd.present ? "yes" : "no", g_kbd.keys,
                g_tp.taps, g_tp.right_taps,
                heap_caps_get_free_size(MALLOC_CAP_SPIRAM), heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
  t_last = now;
  st_last = g_stats;
  char batt[128];
  battery_text(batt, sizeof(batt));
  Serial.printf("battery | %s (%d mV) | usb: %u keyboards, %u reports; %u mice, %u reports\n", batt, g_batt.mv,
                g_ustats.keyboards, g_ustats.reports, g_ustats.mice, g_ustats.mouse_reports);
}

// The app canvas (or the panel's portrait frame buffer) as raw RGB565 (little endian), after a header line
// "FB <w> <h> <bytes>".
static uint32_t fb_mix(uint32_t h, const void* p, size_t n) {   // FNV-1a, as t386_mix was
  const uint8_t* b = (const uint8_t*)p;
  for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 0x01000193; }
  return h;
}
static void dump_screen(bool panel) {
  const int w = panel ? FB_W : frame::APP_W, h = panel ? FB_H : frame::APP_H;
  const size_t n = (size_t)w * h * 2;
  // the panel's buffer (the PPA writes it, not the CPU) through PSRAM's uncached alias
  const uint8_t* p = panel ? (const uint8_t*)((uintptr_t)g_panel_fb + SOC_NON_CACHEABLE_OFFSET)
                           : (const uint8_t*)g_app_fb;
  Serial.setTxTimeoutMs(200);   // wait for the host instead of dropping bytes
  const uint32_t sum0 = fb_mix(0x811C9DC5u, p, n);
  Serial.printf("FB %d %d %u\n", w, h, (unsigned)n);
  for (size_t off = 0; off < n;) {
    const size_t sent = Serial.write(p + off, min((size_t)512, n - off));
    if (sent == 0) delay(1);
    off += sent;
  }
  const uint32_t sum1 = fb_mix(0x811C9DC5u, p, n);
  Serial.printf("\nSUM %08x\n", (unsigned)sum1);   // tools/shot.py checks what it got
  if (sum0 != sum1) Serial.printf("dump: the picture changed while it was sent (%08x before)\n", (unsigned)sum0);
  Serial.setTxTimeoutMs(0);
}

// The I2C bus watched: at boot everything on it answers, later the codec -- and the backlight with it -- go
// quiet. Every 500 ms the codec's and the backlight's addresses are probed, and a change is printed.
static bool g_i2c_watch = true;
static void i2c_watch_poll(int64_t now) {
  static int64_t next = 0;
  if (!g_i2c_watch || now < next) return;
  next = now + 500000;
  static uint8_t was = 0xFF;
  uint8_t is = 0;
  xSemaphoreTake(g_i2c_lock, portMAX_DELAY);
  if (M5.In_I2C.scanID(BOARD_ES8311_ADDR)) is |= 1;
#ifdef BOARD_BACKLIGHT_ADDR   // PWM-backlight boards (BOARD_BACKLIGHT_GPIO) have no LDO on the bus
  if (M5.In_I2C.scanID(BOARD_BACKLIGHT_ADDR)) is |= 2;
#endif
  xSemaphoreGive(g_i2c_lock);
  if (is != was) {
    if (was != 0xFF)
      Serial.printf("[nano] i2c at %lld ms: codec %s, backlight %s\n", (long long)(now / 1000),
                    is & 1 ? "ok" : "GONE", is & 2 ? "ok" : "GONE");
    was = is;
  }
}

static void handle_serial() {
  static String line;
  while (Serial.available()) {
    const char c = Serial.read();
    if (c != '\n' && c != '\r') {
      if (line.length() < 512) line += c;
      continue;
    }
    if (line.isEmpty()) continue;
    if (line.startsWith("diag")) {   // boot-time subsystem skips (see g_diag)
      if (line.length() > 5) {
        const int m = line.substring(5).toInt();
        Preferences p;
        p.begin("diag", false);
        p.putUChar("mask", (uint8_t)m);
        p.end();
        Serial.printf("diag mask=%d stored; rebooting\n", m);
        delay(300);
        esp_restart();
      }
      Serial.printf("diag mask=%u (bits: 1 usb, 2 ppa, 4 sd, 8 wifi, 16 xz; 0 normal; 99 white test)\n", g_diag);
    }
    if (line == "dsi") {   // panel link diagnostics: DCS read power/ID, test wake
      auto io = M5.Display.panelIO();
      if (!io) { Serial.println("dsi: no panel io"); continue; }
#ifdef ESP386_TARGET_XC34C
      {  // DSI host latched status (since boot): proof whether HS video is transmitting
        volatile dsi_host_dev_t* h = &MIPI_DSI_HOST;
        uint32_t s1 = h->int_st1.val;
        Serial.printf("dsi: host phy_st=%08x st0=%08x st1=%08x", (unsigned)h->phy_status.val,
                      (unsigned)h->int_st0.val, (unsigned)s1);
        if (s1 & (1 << 0)) Serial.print(" TO_HS_TX");
        if (s1 & (1 << 1)) Serial.print(" TO_LP_RX");
        if (s1 & (1 << 4)) Serial.print(" CRC_ERR");
        if (s1 & (1 << 5)) Serial.print(" PKT_SIZE");
        if (s1 & (1 << 6)) Serial.print(" EOPT");
        if (s1 & (1 << 19)) Serial.print(" DPI_PLD_UNDER");
        if (h->int_st0.val & 0x001F0000) Serial.print(" DPHY_ERR");
        Serial.println();
      }
#endif
      uint8_t v = 0;
      esp_err_t e1 = esp_lcd_panel_io_rx_param(io, 0x04, &v, 1);
      Serial.printf("dsi: power_mode=0x%02X (%s)\n", v, esp_err_to_name(e1));
      uint8_t id[3] = {0};
      esp_err_t e2 = esp_lcd_panel_io_rx_param(io, 0xDA, &id[0], 1);
      esp_err_t e3 = esp_lcd_panel_io_rx_param(io, 0xDB, &id[1], 1);
      Serial.printf("dsi: id=%02X %02X (%s/%s)\n", id[0], id[1], esp_err_to_name(e2), esp_err_to_name(e3));
      uint8_t pf = 0;
      esp_err_t e4 = esp_lcd_panel_io_rx_param(io, 0x0C, &pf, 1);   // DCS get pixel format
      Serial.printf("dsi: pixel_fmt=0x%02X (%s)\n", pf, esp_err_to_name(e4));
      esp_lcd_panel_io_tx_param(io, 0x11, nullptr, 0);   // SLPOUT
      delay(150);
      esp_lcd_panel_io_tx_param(io, 0x29, nullptr, 0);   // DISPON
      delay(50);
      v = 0;
      e1 = esp_lcd_panel_io_rx_param(io, 0x04, &v, 1);
      Serial.printf("dsi: after wake power_mode=0x%02X (%s)\n", v, esp_err_to_name(e1));
      continue;
    }
    if (line == "S") {   // the run statistics
      print_stats();
    } else if (line == "F") {   // the app canvas as RGB565 (tools/shot.py)
      dump_screen(false);
    } else if (line == "P") {   // the panel's frame buffer (tools/shot.py --panel)
      dump_screen(true);
    } else if (line.startsWith("type ")) {   // type <text>: into the app as keys
      g_typing = unescape(line.substring(5));
    } else if (line.startsWith("mouse ")) {   // mouse <gain>: the touchpad's pointer gain
      g_mouse_gain = line.substring(6).toFloat();
      if (g_mouse_gain < 0.25f) g_mouse_gain = 0.25f;
      if (g_mouse_gain > 4.0f) g_mouse_gain = 4.0f;
      g_prefs.putFloat("mouse", g_mouse_gain);
      Serial.printf("mouse gain %f\n", g_mouse_gain);
    } else if (line == "touch") {   // the touch mapping's state (GT911 range + remaps)
      M5.Touch.cfgPrint();
    } else if (line.startsWith("touch ")) {   // touch dbg|swap|mx|my 0|1: persist a remap
      const int sp = line.indexOf(' ', 6);
      const String what = sp > 0 ? line.substring(6, sp) : line.substring(6);
      const int v = sp > 0 ? line.substring(sp + 1).toInt() : -1;
      if (v < 0 || !M5.Touch.cfgSet(what.c_str(), v)) M5.Touch.cfgPrint();
    } else if (line.startsWith("wifi ")) {   // wifi <ssid> <password> | wifi on|off
      const String rest = line.substring(5);
      if (rest == "on" || rest == "off") wifi_choose(rest == "on");
      else {
        const int sp = rest.indexOf(' ');
        if (sp > 0) wifi_start(rest.substring(0, sp), rest.substring(sp + 1));   // join now
        else Serial.println("usage: wifi <ssid> <password> | on | off");
      }
    } else if (line == "ip") {   // the addresses, when Wi-Fi is up
      Serial.printf("ip: %s\n", WiFi.localIP().toString().c_str());
    } else if (line == "xz") {   // the Xiaozhi session: state, activation code, volume
      Serial.printf("xz: %s, code %s, vol %d, uplink %s\n", xz_state_name(xz_state()),
                    xz_activation_code(), xz_volume(), xz_uplink_raw() ? "raw" : "afe");
    } else if (line.startsWith("uplink")) {   // uplink raw|afe: mic source for the uplink
      String rest = line.substring(6); rest.trim();
      if (rest == "raw" || rest == "afe") {
        xz_set_uplink_raw(rest == "raw");
        Serial.printf("uplink: %s\n", xz_uplink_raw() ? "raw" : "afe");
      } else Serial.println("usage: uplink raw|afe");
    } else if (line.startsWith("esreg")) {   // esreg [hexreg [hexval]]: ES7210 registers
      int r = -1, v = -1;
      const int n = sscanf(line.c_str() + 5, "%x %x", &r, &v);
      if (n >= 2) {
        xz_es7210_write(r, v);
        Serial.printf("es7210 0x%02X <- 0x%02X (readback 0x%02X)\n", r, v & 0xFF, xz_es7210_read(r));
      } else if (n == 1) {
        Serial.printf("es7210 0x%02X = 0x%02X\n", r, xz_es7210_read(r));
      } else {
        for (int reg = 0x40; reg <= 0x4C; ++reg)
          Serial.printf("es7210 0x%02X = 0x%02X\n", reg, xz_es7210_read(reg));
        Serial.printf("es7210 0x01=0x%02X 0x06=0x%02X 0x11=0x%02X 0x12=0x%02X\n",
                      xz_es7210_read(0x01), xz_es7210_read(0x06),
                      xz_es7210_read(0x11), xz_es7210_read(0x12));
      }
    } else if (line.startsWith("micgain")) {   // micgain <db>: live front-mic PGA
      float db = -999;
      if (sscanf(line.c_str() + 7, "%f", &db) == 1 && db >= 0 && db <= 40)
        Serial.printf("micgain %.1f: %s\n", db, xz_audio_set_mic_gain(db) == 0 ? "ok" : "fail");
      else Serial.println("usage: micgain <db 0..40>");
    } else if (line.startsWith("tap ")) {   // tap <x> <y> [hold_ms]: a synthesized tap
      int x = 0, y = 0, hold = 0;           // (reproduces a screen touch without a finger)
      const int n = sscanf(line.c_str() + 4, "%d %d %d", &x, &y, &hold);
      if (n >= 2) {
#ifdef ESP386_TARGET_XC34C
        touch_pointer_warp(x, y);
#endif
        input_put({1, 1, 0, 0});   // buttons 1: POINTER_DOWN at (x, y)
        if (n == 3 && hold > 0 && hold <= 15000) {   // held press: UP after hold_ms
          tap_up_after(hold);
        } else {
          input_put({1, 0, 0, 0});   // buttons 0: POINTER_UP
        }
      } else Serial.println("usage: tap <x> <y> [hold_ms]");
    } else if (line == "panel") {   // the settings panel, as a slide from the top
      panel_toggle();
    } else if (line == "shot") {   // a screenshot to /sdcard/screenshots
      shot_start(esp_timer_get_time() / 1000);
    } else if (line == "clock") {   // the clock (UTC), and the zone
      clock_print();
    } else if (line.startsWith("clock tz ")) {   // clock tz <POSIX TZ>: the zone for local time
      clock_set(time(nullptr), line.substring(9));
    } else if (line.startsWith("i2c ")) {   // i2c <addr> <reg> [<val>]: one register read (or write-then-read)
      unsigned a = 0, r = 0, v = 0;
      const int n = sscanf(line.c_str() + 4, "%x %x %x", &a, &r, &v);
      if (n >= 2) {
        const uint32_t freq = BOARD_I2C_FREQ;
        xSemaphoreTake(g_i2c_lock, portMAX_DELAY);
        const bool ok = n == 3 ? M5.In_I2C.writeRegister8(a, r, v, freq) : true;
        const uint8_t now = M5.In_I2C.readRegister8(a, r, freq);
        xSemaphoreGive(g_i2c_lock);
        Serial.printf("i2c %02x %02x: %s%02x\n", a, r, ok ? "" : "(write failed) ", now);
      }
    } else if (line == "i2cwatch 0" || line == "i2cwatch 1") {   // the codec/backlight watch
      g_i2c_watch = line.endsWith("1");
    } else {
      Serial.printf("? %s\n", line.c_str());
    }
    line = "";
  }
}

static void display_task(void*) {
  int64_t last_refresh = 0;
  guard_watch(true);   // (start_guard.h: until the second round of the loop below)
  Serial.printf("start: DMA-capable internal RAM %u free before Wi-Fi\n",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  Serial.flush();
  if (g_prefs.getBool("wifi", false) || g_prefs.getBool("wifiback", false)) {   // WiFi on as last chosen
    g_prefs.remove("wifiback");
    if (!g_guard_wifi) wifi_enable(true);
  }
  static bool g_guard_panel = false;   // the settings panel the guard opened; auto-closed once Wi-Fi is up
  if (g_guard_wifi) { g_guard_panel = true; panel_open(); }   // (it says what happened: ui_refresh_status)
  for (unsigned round = 0;; ++round) {
    if (round == 1) guard_watch(false);   // the start got through
    guard_poll(esp_timer_get_time() / 1000);
    kbd_poll();
    usb_kbd_poll();
    battery_poll();
    touch_poll();
    i2c_watch_poll(esp_timer_get_time());
    handle_serial();
    wifi_poll();
    if (g_guard_panel && g_wifi == WIFI_UP) {   // the note has done its job: back to the app
      g_guard_panel = false;                     // (e.g. to its activation code, freshly unhidden)
      panel_close();
    }
    clock_poll();
    type_poll();
    const int64_t now = esp_timer_get_time();
    if (g_diag & 64) {   // diag bit6: polls only, no rendering (the setup-time white stays if the stream lives)
      vTaskDelay(5);
      continue;
    }
    if (g_panel_open) {   // the settings panel instead of the app's canvas
      side_state_poll();
      ui_poll();
      vTaskDelay(1);
      continue;
    }
    if (g_redraw_pc) {    // back from the panel: everything again, and black margins beside the canvas
      g_redraw_pc = false;
      memset(g_panel_fb, 0, (size_t)FB_W * OUT_X * 2);
      memset(g_panel_fb + (size_t)FB_W * (OUT_X + OUT_W), 0, (size_t)FB_W * (FB_H - OUT_X - OUT_W) * 2);
      fb_sync();
      last_refresh = 0;
      side_invalidate();
    }
    if (g_pc_stopped) {   // (web.h, pc_stop) the canvas no longer changes: say why
      static bool stopped_shown = false;
      if (!stopped_shown) {
        show_status("The application is stopped", "Restart the device to start it again");
        side_invalidate();
      }
      stopped_shown = true;
      side_poll(now / 1000);
      vTaskDelay(20);
      continue;
    }
    static bool off_shown = false;
    if (g_pc_off) {   // (side_ui.h) the canvas' picture gone, a word where it was
      if (!off_shown) {
        clear_pc_area();
        M5.Display.drawCard("The app is off", g_side_on ? "Tap POWER to turn it on" : "Tap to turn it on");
        fb_sync();
        off_shown = true;
      }
      side_poll(now / 1000);
      vTaskDelay(10);
      continue;
    }
    if (off_shown) {   // on again: the picture in full
      off_shown = false;
      clear_pc_area();
    }
    side_poll(now / 1000);
    if (g_user_pause) {   // Paused (PAUSE, the settings panel): dimmed and left alone
      static bool paused_shown = false;
      if (!paused_shown) {
        app_canvas_to_panel();
        uint16_t* p = g_panel_fb + (size_t)FB_W * OUT_X;
        const size_t n = (size_t)FB_W * OUT_W;
        fb_msync(p, n * 2, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
        uint32_t* q = (uint32_t*)p;   // two pixels at a time: each colour halved
        for (size_t i = 0; i < n / 2; ++i) q[i] = (q[i] >> 1) & 0x7BEF7BEF;
        fb_msync(p, n * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
        paused_shown = true;
      }
      vTaskDelay(10);
      continue;
    }
    if (g_frame_us && now - last_refresh >= g_frame_us) {
      last_refresh = now;
      const int64_t t0 = esp_timer_get_time();
      if (!g_shot_hold) app_render(g_app_fb, frame::APP_W, frame::APP_H, (uint32_t)(now / 1000));
      g_stats.refresh_us += esp_timer_get_time() - t0;
      fb_msync(g_app_fb, (size_t)frame::APP_W * frame::APP_H * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
      if (!g_shot_hold) app_canvas_to_panel();
      else ++g_stats.skipped;
    }
    vTaskDelay(1);
  }
}

// ---- storage ---------------------------------------------------------------------------------------------------

static bool sd_mount() {
  // The board's card slot (SDMMC slot 0): SD_MMC.begin() sets up its power (the on-chip LDO channel and the
  // P-FET) itself, matching the verified BSP. One attempt only -- a retry leaves the card in a bad state.
  if (SD_MMC.begin("/sdcard", false, false, SDMMC_FREQ_HIGHSPEED)) return true;
  Serial.println("SD card: mount failed (single attempt; no retry, no reboot)");
  return false;
}

static bool file_exists(const char* path) {
  FILE* f = fopen(path, "rb");
  if (f) fclose(f);
  return f != nullptr;
}

struct PanelDsiHandle : lgfx::Panel_DSI {   // the DPI panel's handle, a protected member, reached by derivation
  static constexpr esp_lcd_panel_handle_t lgfx::Panel_DSI::*handle = &PanelDsiHandle::_disp_panel_handle;
};

// The shared Wire bus mutex, handed to components/xiaozhi (its codec control
// rides the same bit-banged pins as the touch poll; see wire_i2c_ctrl.cpp).
extern "C" void *p4frame_i2c_lock(void) { return g_i2c_lock; }

static void panel_free_second_fb(lgfx::Panel_DSI* panel) {
  esp_lcd_panel_handle_t h = panel->*PanelDsiHandle::handle;
  void *fb0 = nullptr, *fb1 = nullptr;
  if (h && esp_lcd_dpi_panel_get_frame_buffer(h, 2, &fb0, &fb1) == ESP_OK && fb0 == g_panel_fb && fb1 && fb1 != fb0)
    heap_caps_free(fb1);
}

// ---- start -----------------------------------------------------------------------------------------------------

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);
  auto cfg = M5.config();
  cfg.output_power = false;
  cfg.internal_imu = false;
  cfg.internal_mic = false;
  cfg.internal_spk = false;   // the framework runs silent (no emulator mixer); a board's codec stays unused
  M5.begin(cfg);
  // The shell's persistence (wifi credentials, brightness, tz, crash guard):
  // the PC firmware opened this in audio_setup(); the framework dropped that
  // file, and every g_prefs get/put silently no-opped since -- WiFi never
  // survived a reboot. One begin() here restores it all.
  g_prefs.begin("p4frame", false);
  {  // diag mask from NVS (own namespace; set by the serial "diag" command)
    Preferences p;
    p.begin("diag", false);
    g_diag = p.getUChar("mask", 0);
    p.end();
  }
  Serial.printf("diag mask %u (usb%s ppa%s sd%s wifi%s xz%s)\n", g_diag, (g_diag & 1) ? "off" : "on",
                (g_diag & 2) ? "off" : "on", (g_diag & 4) ? "off" : "on", (g_diag & 8) ? "off" : "on",
                (g_diag & 16) ? "off" : "on");
  if (g_diag == 99) {   // display-only white test: NanoDisplay + Arduino base, nothing else
    void* fb = M5.Display.fb();
    memset(fb, 0xFF, (size_t)FB_W * FB_H * 2);
    fb_msync(fb, (size_t)FB_W * FB_H * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    Serial.printf("diag99: fb=%p solid white, halted\n", fb);
    diag_halt();
  }
  g_i2c_lock = xSemaphoreCreateMutex();   // the shared bus's lock (was audio_setup()'s job in the PC firmware)
  xSemaphoreTake(g_i2c_lock, portMAX_DELAY);
  clock_setup();   // the RTC, before anything timestamps
  xSemaphoreGive(g_i2c_lock);
  Serial.printf("\np4frame %s (reset reason %d, wakeup cause %d)\n", FIRMWARE_VERSION, (int)esp_reset_reason(),
                (int)esp_sleep_get_wakeup_cause());
  guard_setup();
  kbd_begin();
  // xc34c: no USB keyboard/mouse (a round-screen voice device). The USB host
  // stack combined with the audio codec init corrupts GPIO state (conflict
  // warnings on 7/8/53, phantom touch storm, backlight zeroed -> DSI black).
#ifndef ESP386_TARGET_XC34C
  if (!(g_diag & 1)) usb_kbd_setup();
#endif
  g_rot = kbd_present_at_boot() ? 3 : 1;   // docked in the keyboard, the board is upside down
  M5.Display.setRotation(g_rot);
  g_brightness = g_prefs.getUChar("bri", 160);
  M5.Display.setBrightness(g_brightness);

#ifdef ESP386_TARGET_XC34C
  g_panel_fb = M5.Display.fb();            // the BSP-path display owns its DPI fb
#else
  auto* panel = static_cast<lgfx::Panel_DSI*>(M5.Display.getPanel());
  g_panel_fb = panel ? (uint16_t*)panel->config_detail().buffer : nullptr;
  if (panel) panel_free_second_fb(panel);
#endif
  g_app_fb = (uint16_t*)heap_caps_aligned_calloc(128, 1, (size_t)frame::APP_W * frame::APP_H * 2, MALLOC_CAP_SPIRAM);
  ppa_client_config_t pc = {};
  pc.oper_type = PPA_OPERATION_SRM;
  pc.data_burst_length = PPA_DATA_BURST_LENGTH_64;  // throttle PPA so DSI can fetch the framebuffer from PSRAM (fixes underrun/flicker)
  if (!g_panel_fb || !g_app_fb || (!(g_diag & 2) && ppa_register_client(&pc, &g_ppa) != ESP_OK)) {
    show_status("Hardware setup failed", "panel frame buffer / PPA / memory");
    for (;;) delay(1000);
  }
  g_disk_lock = xSemaphoreCreateMutex();

  g_side_on = g_prefs.getBool("side", true);
  ui_setup();
  side_setup();
  g_mouse_gain = g_prefs.getFloat("mouse", 1.0f);
  show_status("p4frame", "Starting...");
  const bool have_sd = (g_diag & 4) ? false : sd_mount();
  if (have_sd) Serial.printf("SD card: %llu MB\n", SD_MMC.cardSize() >> 20);
  else Serial.println("SD card: none");
  if (!have_sd) {
    show_status("No SD card", "Starting without storage");
    delay(1500);
  }

  M5.Display.fillScreen(TFT_BLACK);
  M5.Display.display();
  fb_sync();
  g_input = xQueueCreate(64, sizeof(InputEvent));
  g_pc = new PC();   // the stand-in: its shutdown_state handshake only
  g_pc->shutdown_state = 0;
  if (!(g_diag & 8)) wifi_setup();
  if (!(g_diag & 16)) app_init();   // the application's own start (app.h)
  if (!(g_diag & 2)) xTaskCreatePinnedToCore(display_task, "display", 8192, nullptr, 2, nullptr, 0);
  if (g_diag && g_diag != 99) {   // diag ladder: mark the stream alive; masks 1-31 halt here, 32/64 keep running
    memset(g_panel_fb, 0xFF, (size_t)FB_W * FB_H * 2);
    fb_sync();
    Serial.printf("diag%u: white filled%s\n", g_diag, (g_diag & 31) ? ", main halted" : "");
    if (g_diag & 31) diag_halt();
  }
}

// Core 1: the application's logic loop (the emulator's slot; its idle task isn't watched by the watchdog).
void loop() {
  for (;;) {
    if (g_hold) {   // paused (the side bar's PAUSE, an open settings dialog)
      g_held = true;
      delay(5);
      continue;
    }
    g_held = false;
    InputEvent e;
    while (xQueueReceive(g_input, &e, 0) == pdTRUE) {
      frame::Event ev{};
      if (e.kind == 0) {
        ev.kind = e.down_or_buttons ? frame::Event::KEY_DOWN : frame::Event::KEY_UP;
        ev.key_or_button = (uint8_t)e.code_or_dx;
        app_event(ev);
        continue;
      }
      // Pointer reports are RELATIVE (PS/2 style: dx/dy deltas from touch.h's
      // touchpad and usb_hid.h's mouse). The shell integrates them into an
      // absolute position in the app canvas and hands the app that -- the API
      // promises coordinates, not deltas. (Handing raw deltas over once let a
      // negative dx take an app's pointer to -24576 and its draw off the
      // canvas: a Store access fault on touch.)
      g_ptr_x = constrain(g_ptr_x + e.code_or_dx, 0, frame::APP_W - 1);
      g_ptr_y = constrain(g_ptr_y + e.dy, 0, frame::APP_H - 1);
      const uint8_t was_left = g_ptr_buttons & 1, left = e.down_or_buttons & 1;
      g_ptr_buttons = (uint8_t)e.down_or_buttons;
      ev.x = (uint16_t)g_ptr_x;
      ev.y = (uint16_t)g_ptr_y;
      ev.key_or_button = (uint8_t)e.down_or_buttons;
      ev.kind = !was_left && left ? frame::Event::POINTER_DOWN
                : was_left && !left ? frame::Event::POINTER_UP
                : frame::Event::POINTER_MOVE;
      app_event(ev);
    }
    app_update((uint32_t)(esp_timer_get_time() / 1000));
    vTaskDelay(1);   // the shell's tasks on core 0 keep their share
  }
}
