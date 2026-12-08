/* xiaozhi.h -- C interface to the Xiaozhi voice session for the p4xiao shell.
 *
 * Wraps espressif/esp_xiaozhi (protocol) + esp-sr AFE/WakeNet (front end) +
 * esp_codec_dev (ES7210 dual-mic capture, ES8311/NS4150 playback) into the
 * small surface the round-screen app needs. UI code lives on core 0 and only
 * ever touches this header.
 *
 * Ownership: while a session is running, this component owns the I2S bus and
 * both codecs (the shell's NanoSpeaker stays quiet on xc34c).
 */
#pragma once
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  XZ_OFF = 0,        /* not started (or stopped) */
  XZ_STARTING,       /* bringing up audio + session */
  XZ_CONNECTING,     /* transport connecting / hello pending */
  XZ_ACTIVATING,     /* server bootstrap done; waiting for the user to enter the activation code */
  XZ_IDLE,           /* online: wake word listening */
  XZ_LISTENING,      /* user is speaking (VAD active) */
  XZ_THINKING,       /* mic closed, waiting for the server's answer */
  XZ_SPEAKING,       /* assistant TTS playing */
  XZ_ERROR,          /* session dead; see log */
} xz_state_t;

typedef struct {
  /* State transitions (called from the session's task; keep it quick). */
  void (*on_state)(xz_state_t state, void *ctx);
  /* Chat sentences: STT (from_user=true) and assistant replies. The string is
   * only valid during the call -- copy it. */
  void (*on_chat_text)(bool from_user, const char *text, void *ctx);
} xz_callbacks_t;

/* Audio bus pins, filled from the shell's board.h by the app layer (the
 * component itself has no board knowledge). */
typedef struct {
  int i2c_sda, i2c_scl;
  int i2s_mclk, i2s_sclk, i2s_lrck, i2s_dout, i2s_din;
  int amp_en;
} xz_pins_t;

/* Boot the whole voice stack. Idempotent: returns 0 if already running.
 * Blocks until the audio pipeline is up (a few seconds for the model
 * partition); the network/session part proceeds in the background and
 * reports through on_state. */
int xz_start(const xz_pins_t *pins, const xz_callbacks_t *cbs);

/* Tear everything down and release the audio bus. */
void xz_stop(void);

xz_state_t xz_state(void);
const char *xz_state_name(xz_state_t s);

/* While the device is unbound (first boot, XZ_ACTIVATING): the one-time code
 * the user enters at xiaozhi.me to claim this device. Empty string otherwise;
 * the UI polls it while rendering the activating state. */
const char *xz_activation_code(void);

/* Speaker volume 0..100 (persisted in NVS). */
void xz_set_volume(int vol);
int  xz_volume(void);

/* Push-to-talk from the UI (a touch button):
 *   press   while IDLE/SPEAKING -> abort TTS, open the mic (MANUAL mode)
 *   release while LISTENING     -> close the mic, let the server answer */
void xz_talk_press(void);
void xz_talk_release(void);

/* True when audio + models came up (for the boot screen). */
bool xz_audio_ready(void);

/* Uplink source: true = raw slot-0 mic PCM straight into the opus encoder
 * (bypasses the AFE's AEC/SE stage -- AFE still runs for wake word/VAD);
 * false = AFE-processed output. Toggle live over serial: "uplink raw|afe". */
void xz_set_uplink_raw(bool raw);
bool xz_uplink_raw(void);

/* Serial diagnostics (live, no reflash): raw ES7210 register access and a
 * live front-mic PGA change. "esreg" / "esreg <hexreg> <hexval>" /
 * "micgain <db>" in the shell console use these. */
int xz_es7210_read(int reg);            /* value 0..255, -1 on I2C error */
int xz_es7210_write(int reg, int val);  /* 0 ok */
int xz_audio_set_mic_gain(float db);    /* front mic PGA, live */

#ifdef __cplusplus
}
#endif
