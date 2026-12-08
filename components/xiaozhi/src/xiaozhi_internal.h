/* xiaozhi_internal.h -- glue between the session state machine
 * (xiaozhi_session.cpp) and the audio pipeline (xiaozhi_audio.cpp).
 */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdatomic.h>
#include "xiaozhi.h"

namespace xz {

/* Pin map, set once by xz_start() (owned by the session file). */
struct Pins {
  int i2c_sda, i2c_scl;
  int i2s_mclk, i2s_sclk, i2s_lrck, i2s_dout, i2s_din;
  int amp_en;
};
extern Pins g_pins;

/* Session -> audio */
bool audio_start(void);                 // codecs + AFE + opus + tasks (blocking)
void audio_stop(void);
void audio_set_wake(bool enable);       // arm/disarm the wake word
void audio_set_wake_strict(bool on);    // raise the wake threshold during TTS
void audio_set_voice(bool enable);      // route AFE output to the uplink
void audio_play_opus(const uint8_t *data, int len);   // chat -> decode -> speaker
int  audio_out_frames_ms(void);         // buffered downlink, for the UI meter
void xz_audio_set_volume(int vol);      // 0..100, esp_codec_dev + NVS
int  xz_audio_get_volume(void);

/* Audio -> session (implemented in xiaozhi_session.cpp) */
void on_wake_word(const char *word);
void on_vad(bool speaking);             // user voice activity (while listening)
void chat_send_audio(const uint8_t *opus, int len);   // AFE uplink -> chat (no-op if no session)

/* Shared with the UI thread. */
extern atomic_int  g_state;
extern atomic_bool g_voice_on;          // uplink sending armed
extern atomic_bool g_mic_open;          // capture feeding the AFE
extern atomic_int  g_up_drops;          // uplink frames dropped (no session / lock)

}  // namespace xz
