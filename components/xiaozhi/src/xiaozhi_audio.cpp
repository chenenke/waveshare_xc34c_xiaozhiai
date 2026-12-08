/* xiaozhi_audio.cpp -- the voice audio pipeline for the XC 3.4C (W2 + W3).
 *
 * Capture : ES7210 (I2C 0x40) in TDM, whole 4-slot frames at 16 kHz.
 *           PROVEN wiring (phone-speaker test): slot 1 = MIC3 REAL mic,
 *           slot 3 = MIC4 real mic, slot 0 = MIC1 amp-output loopback (the
 *           AEC reference), slot 2 = MIC2 not wired on this unit.
 * Front end: esp-sr AFE, "MR" = [MIC3, MIC1-ref] interleaved: AEC + VAD +
 *           WakeNet ("你好小智"), linear gain 4.0, mic PGA 30 dB.
 * Uplink  : default RAW MIC3 slot-1 PCM (x4) -> opus 60 ms -> chat ("uplink
 *           afe" over serial switches to the AFE-processed output).
 * Downlink: chat opus -> opus dec -> stereo dup -> ES8311/NS4150 (esp_codec_dev).
 *
 * All hardware facts from the Waveshare factory firmware (board_audio.h /
 * board_codec.c / XiaozhiAudioProcessor.cpp), MIT/Apache upstreams.
 */
#include <cstring>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/stream_buffer.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_partition.h"
#include "nvs.h"
#include "driver/i2s_std.h"
#include "Wire.h"

#include "esp_codec_dev.h"           // codec device framework
#include "esp_codec_dev_defaults.h"   // es8311/es7210 + ctrl/data/gpio ifs

#include "esp_afe_sr_models.h"
#include "esp_afe_sr_iface.h"
#include "model_path.h"

#include "esp_opus_enc.h"
#include "esp_opus_dec.h"

#include "xiaozhi_internal.h"
// Pin map arrives at runtime from xz_start() (no board.h dependency here).

static const char *TAG = "xz_audio";
extern "C" const audio_codec_ctrl_if_t *xz_wire_ctrl_new(uint8_t addr8);   // wire_i2c_ctrl.cpp

namespace xz {

// ---- board constants (PROVEN by the 12-04 phone-speaker experiment) ----------
// With an independent acoustic source (phone music 5 cm from the board):
//   s1 / s3 respond strongly (861 / 645 counts) -> REAL microphones.
//   s0 only ever moves when the device's own speaker plays (15000 during TTS,
//   80 for the phone) -> MIC1 is the AMP OUTPUT LOOPBACK (AEC reference).
//   s2: dead (5) -> MIC2 not wired on this unit.
// So the 3.4C wiring matches the 10_Mic_Record example (MIC3/MIC4 = real mics,
// 37.5 dB capable, bias fed), NOT the square-XC brookesia board_audio.h note.
// The esp_codec_dev es7210 driver only switches TDM on when >= 3 mics are
// selected, so all four stay enabled; the mapping happens in software.
static constexpr uint32_t SAMPLE_RATE = 16000;
static constexpr int      TDM_CHANNELS = 4;               // whole-frame capture
static constexpr uint16_t TDM_SLOT_MASK = 0x0F;           // all four slots
static constexpr uint16_t PHYS_FRONT_MIC_MASK = 0x04;     // ES7210 MIC3: REAL mic (slot 1)
static constexpr uint16_t PHYS_MIC4_MASK = 0x08;          // ES7210 MIC4: 2nd real mic (slot 3)
static constexpr uint16_t PHYS_ECHO_REF_MASK = 0x01;      // ES7210 MIC1: amp loopback (slot 0)
static constexpr float    MIC_GAIN_DB = 30.0f;            // factory value: speech ~600-2000 counts
static constexpr float    REF_GAIN_DB = 0.0f;             // line level: gain would clip the AEC reference
// TDM slots: [MIC1(loopback), MIC3(mic), MIC2(dead), MIC4(mic)]. The AFE "MR"
// feed is [mic, ref] interleaved -> mic = slot 1 (MIC3), ref = slot 0 (the
// amp loopback): the AEC finally cancels against the REAL echo signal.
static constexpr int MMR_SLOT[2] = {1, 0};

static constexpr int PCM_FRAME_SAMPLES = 960;             // 60 ms @ 16 kHz
static constexpr int READ_FRAMES = SAMPLE_RATE / 100;     // 10 ms capture blocks

// The AFE output gain: at 30 dB PGA speech reaches only ~-45 dBFS, too quiet
// for server-side ASR; 4.0 adds about 12 dB (factory value).
static constexpr float AFE_LINEAR_GAIN = 4.0f;
// Raise the wake threshold while the speaker plays TTS so the echo remaining
// after AEC cannot retrigger the wake word (factory value).
static constexpr float WAKE_STRICT_THRESHOLD = 0.85f;

// ---- runtime state ------------------------------------------------------------
static esp_codec_dev_handle_t s_play, s_rec;
static const audio_codec_ctrl_if_t *s_es7210_ctrl;   // serial "esreg" diagnostics
static const esp_afe_sr_iface_t *s_afe_iface;
static esp_afe_sr_data_t *s_afe;
static srmodel_list_t *s_models;
static void *s_enc, *s_dec;
static int s_enc_in_bytes;                                // one 60 ms opus input frame
static StreamBufferHandle_t s_opus_ring;                  // chat -> out task framing
static TaskHandle_t s_in_task, s_afe_task, s_out_task;
static bool s_up = false;
static int s_volume = 80;
static char s_wake_word[32];

// Uplink metering (diagnosing "the server cannot hear me"): per-TDM-slot raw
// peaks vs the AFE's processed output. A slot with signal = wired mic; near
// zero = not connected. Both near zero = the capture path itself; high raw +
// near-zero AFE = AEC cancelling (wrong reference slot).
static atomic_int s_slot_peak[4] = {0, 0, 0, 0};   // slots 0..3 = MIC1..MIC4
static atomic_int s_afe_peak = 0;
static atomic_int s_afe_rms = 0;     // ~RMS of the encoded frames
static int s_meter_div = 0;          // 1 Hz log divider (afe task only)

// Uplink source switch (serial "uplink raw|afe"). Raw = slot-0 PCM straight to
// the opus encoder: the AFE's AEC/SE stage was the prime suspect for the
// server "only hears one word" symptom (its processed output collapsed while
// the raw slot showed healthy speech). Wake word / VAD still run on the AFE.
static atomic_bool s_raw_uplink = true;
static StreamBufferHandle_t s_raw_ring;         // in task -> afe task, slot-0 PCM
static atomic_int s_frames = 0;                 // opus frames handed to the chat
static atomic_int s_enc_fail = 0;               // encoder failures

// ---- codecs ---------------------------------------------------------------------

static esp_err_t codecs_init(void) {
  // One full-duplex standard I2S controller; esp_codec_dev reconfigures the
  // rx side into TDM when it opens the ES7210 with 4 channels.
  i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  cc.auto_clear = true;
  cc.dma_desc_num = 8;
  cc.dma_frame_num = 240;
  i2s_chan_handle_t tx = nullptr, rx = nullptr;
  ESP_RETURN_ON_ERROR(i2s_new_channel(&cc, &tx, &rx), TAG, "i2s_new_channel");

  i2s_std_config_t std = {};
  std.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE);
  std.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  std.gpio_cfg = {
    .mclk = (gpio_num_t)g_pins.i2s_mclk,
    .bclk = (gpio_num_t)g_pins.i2s_sclk,
    .ws = (gpio_num_t)g_pins.i2s_lrck,
    .dout = (gpio_num_t)g_pins.i2s_dout,
    .din = (gpio_num_t)g_pins.i2s_din,
    .invert_flags = {},
  };
  ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(tx, &std), TAG, "i2s tx init");
  ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(rx, &std), TAG, "i2s rx init");
  ESP_RETURN_ON_ERROR(i2s_channel_enable(tx), TAG, "i2s tx en");
  ESP_RETURN_ON_ERROR(i2s_channel_enable(rx), TAG, "i2s rx en");

  audio_codec_i2s_cfg_t i2s_data = {};
  i2s_data.port = 0;
  i2s_data.rx_handle = rx;
  i2s_data.tx_handle = tx;
  auto *data_if = audio_codec_new_i2s_data(&i2s_data);
  ESP_RETURN_ON_FALSE(data_if, ESP_FAIL, TAG, "i2s data if");
  auto *gpio_if = audio_codec_new_gpio();

  // Control bus: the shell's Wire (bit-bang on GPIO 7/8) is the ONLY owner of
  // the pins -- a second hardware i2c controller made both drivers fight
  // mid-transaction and destabilised everything on the first bring-up. The
  // Wire-backed ctrl below serialises against the touch poll with the shell's
  // bus mutex; codec control is a few register writes, bit-bang is plenty.
  Wire.begin(g_pins.i2c_sda, g_pins.i2c_scl, 400000);

  // ES8311 playback (addr 0x30 8-bit notation = 0x18), PA on GPIO53.
  auto *es8311_ctrl = xz_wire_ctrl_new(ES8311_CODEC_DEFAULT_ADDR);
  ESP_RETURN_ON_FALSE(es8311_ctrl, ESP_FAIL, TAG, "es8311 ctrl");
  es8311_codec_cfg_t es8311_cfg = {};
  es8311_cfg.ctrl_if = es8311_ctrl;
  es8311_cfg.gpio_if = gpio_if;
  es8311_cfg.codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC;
  es8311_cfg.pa_pin = g_pins.amp_en;
  es8311_cfg.pa_reverted = false;
  es8311_cfg.master_mode = false;
  es8311_cfg.use_mclk = true;
  es8311_cfg.hw_gain = { .pa_voltage = 5.0, .codec_dac_voltage = 3.3, .pa_gain = 1.0 };
  auto *es8311_dev = es8311_codec_new(&es8311_cfg);
  ESP_RETURN_ON_FALSE(es8311_dev, ESP_FAIL, TAG, "es8311 dev");

  esp_codec_dev_cfg_t out_cfg = { .dev_type = ESP_CODEC_DEV_TYPE_OUT, .codec_if = es8311_dev, .data_if = data_if };
  s_play = esp_codec_dev_new(&out_cfg);
  ESP_RETURN_ON_FALSE(s_play, ESP_FAIL, TAG, "play dev");

  // ES7210 capture (addr 0x80 8-bit notation = 0x40 on the wire).
  auto *es7210_ctrl = xz_wire_ctrl_new(ES7210_CODEC_DEFAULT_ADDR);
  ESP_RETURN_ON_FALSE(es7210_ctrl, ESP_FAIL, TAG, "es7210 ctrl");
  s_es7210_ctrl = es7210_ctrl;
  es7210_codec_cfg_t es7210_cfg = {};
  es7210_cfg.ctrl_if = es7210_ctrl;
  // All four inputs: >= 3 selected is what makes the driver switch TDM mode
  // on (each mic then lands on its own I2S slot). The default (0 -> MIC1|MIC2)
  // stayed in stereo with the mics this board does not have wired: the
  // capture was literally all zeros ("server cannot hear me").
  // (es7210_input_mics_t bits: MIC1=0x01 MIC2=0x02 MIC3=0x04 MIC4=0x08)
  es7210_cfg.mic_selected = 0x0F;
  auto *es7210_dev = es7210_codec_new(&es7210_cfg);
  ESP_RETURN_ON_FALSE(es7210_dev, ESP_FAIL, TAG, "es7210 dev");

  esp_codec_dev_cfg_t in_cfg = { .dev_type = ESP_CODEC_DEV_TYPE_IN, .codec_if = es7210_dev, .data_if = data_if };
  s_rec = esp_codec_dev_new(&in_cfg);
  ESP_RETURN_ON_FALSE(s_rec, ESP_FAIL, TAG, "rec dev");

  // Voice format on both sides (factory board_codec_set_voice_fs).
  esp_codec_dev_sample_info_t out_fs = {};
  out_fs.sample_rate = SAMPLE_RATE;
  out_fs.channel = 2;
  out_fs.bits_per_sample = 16;
  ESP_RETURN_ON_ERROR(esp_codec_dev_open(s_play, &out_fs), TAG, "play open");
  ESP_RETURN_ON_ERROR(esp_codec_dev_set_out_mute(s_play, false), TAG, "unmute");

  esp_codec_dev_sample_info_t in_fs = {};
  in_fs.sample_rate = SAMPLE_RATE;
  in_fs.channel = TDM_CHANNELS;
  in_fs.channel_mask = TDM_SLOT_MASK;   // whole TDM frames; MMR picked in software
  in_fs.bits_per_sample = 16;
  ESP_RETURN_ON_ERROR(esp_codec_dev_open(s_rec, &in_fs), TAG, "rec open");
  // Real mics (MIC3, MIC4) loud -- the 30 dB PGA is what the capsule needs;
  // the MIC1 amp-loopback reference stays at line level (gain would clip it
  // and the AEC would see a reference that no longer matches the echo).
  esp_codec_dev_set_in_channel_gain(s_rec, PHYS_FRONT_MIC_MASK, MIC_GAIN_DB);
  esp_codec_dev_set_in_channel_gain(s_rec, PHYS_MIC4_MASK, MIC_GAIN_DB);
  esp_codec_dev_set_in_channel_gain(s_rec, PHYS_ECHO_REF_MASK, REF_GAIN_DB);
  return ESP_OK;
}

// ---- AFE + models --------------------------------------------------------------

static bool afe_init(void) {
  const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "model");
  if (!part) {
    ESP_LOGE(TAG, "no 'model' partition -- flash srmodels.bin there (see docs/PLAN.md)");
    return false;
  }
  s_models = esp_srmodel_init("model");
  if (!s_models || s_models->num <= 0) {
    ESP_LOGE(TAG, "model partition empty/unreadable (count=%d) -- flash build_xc34c/srmodels.bin",
             s_models ? s_models->num : -1);
    return false;
  }
  char *wn = esp_srmodel_filter(s_models, ESP_WN_PREFIX, nullptr);
  if (!wn) { ESP_LOGE(TAG, "no WakeNet model"); return false; }
  char *vad = esp_srmodel_filter(s_models, ESP_VADN_PREFIX, nullptr);
  ESP_LOGI(TAG, "models: %d, wakenet=%s vad=%s", s_models->num, wn, vad ? vad : "-");

  afe_config_t *cfg = afe_config_init("MR", s_models, AFE_TYPE_FD, AFE_MODE_LOW_COST);
  if (!cfg) { ESP_LOGE(TAG, "afe_config_init failed"); return false; }
  // One live mic (slot 0, metered 12-04): the "MR" feed is [mic, ref]. AEC
  // uses the MIC2 slot as reference -- if that input is not a loopback the
  // reference stays silent and AEC passes the mic through uncancelled.
  cfg->aec_init = true;
  cfg->se_init = true;                  // single-mic: spectral enhancement, not BSS
  cfg->ns_init = false;
  cfg->vad_init = true;
  cfg->vad_mode = VAD_MODE_0;
  cfg->vad_min_noise_ms = 100;
  if (vad) cfg->vad_model_name = vad;
  cfg->wakenet_init = true;
  cfg->wakenet_model_name = wn;
  cfg->agc_init = false;
  cfg->afe_linear_gain = AFE_LINEAR_GAIN;
  cfg->memory_alloc_mode = AFE_MEMORY_ALLOC_MORE_PSRAM;

  s_afe_iface = esp_afe_handle_from_config(cfg);
  if (s_afe_iface) s_afe = s_afe_iface->create_from_config(cfg);
  afe_config_free(cfg);
  if (!s_afe_iface || !s_afe) { ESP_LOGE(TAG, "AFE create failed"); return false; }

  s_afe_iface->disable_wakenet(s_afe);   // armed later, when the session is IDLE
  ESP_LOGI(TAG, "AFE up: feed=%d frames", (int)s_afe_iface->get_feed_chunksize(s_afe));

  // The wake word name for the protocol message (first entry of the model list).
  const char *words = esp_srmodel_get_wake_words(s_models, wn);
  if (words) {
    const char *semi = strchr(words, ';');
    size_t n = semi ? (size_t)(semi - words) : strlen(words);
    if (n >= sizeof s_wake_word) n = sizeof s_wake_word - 1;
    memcpy(s_wake_word, words, n);
    s_wake_word[n] = 0;
  }
  return true;
}

// ---- opus ------------------------------------------------------------------------

static bool opus_init(void) {
  esp_opus_enc_config_t enc = {};
  enc.sample_rate = SAMPLE_RATE;
  enc.channel = 1;
  enc.bits_per_sample = 16;
  enc.bitrate = ESP_OPUS_BITRATE_AUTO;
  enc.frame_duration = ESP_OPUS_ENC_FRAME_DURATION_60_MS;
  enc.application_mode = ESP_OPUS_ENC_APPLICATION_AUDIO;
  enc.complexity = 0;
  if (esp_opus_enc_open(&enc, sizeof enc, &s_enc) != 0) { ESP_LOGE(TAG, "opus enc open"); return false; }
  int in_size = 0, out_size = 0;
  esp_opus_enc_get_frame_size(s_enc, &in_size, &out_size);
  s_enc_in_bytes = in_size ? in_size : PCM_FRAME_SAMPLES * 2;

  esp_opus_dec_cfg_t dec = {};
  dec.sample_rate = SAMPLE_RATE;
  dec.channel = 1;
  dec.frame_duration = ESP_OPUS_DEC_FRAME_DURATION_60_MS;  // matches our hello
  if (esp_opus_dec_open(&dec, sizeof dec, &s_dec) != 0) { ESP_LOGE(TAG, "opus dec open"); return false; }
  return true;
}

// ---- tasks -------------------------------------------------------------------------

// TDM capture -> [mic, ref] -> AFE feed ("MR" format)
static int16_t* s_mmr;   // feed_frames*2 interleaved, sized in audio_start()
static void in_task_fn(void *) {
  const int feed_frames = s_afe_iface->get_feed_chunksize(s_afe);
  static int16_t tdm[READ_FRAMES * TDM_CHANNELS];
  int16_t* mmr = s_mmr;
  int mmr_frames = 0;
  while (s_up) {
    if (!mmr || !feed_frames) break;
    if (esp_codec_dev_read(s_rec, tdm, (int)sizeof tdm) != ESP_OK) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
    int pk[4] = {0, 0, 0, 0};   // meter each TDM slot of this 10 ms block
    for (int f = 0; f < READ_FRAMES; ++f) {
      mmr[mmr_frames * 2 + 0] = tdm[f * TDM_CHANNELS + MMR_SLOT[0]];
      mmr[mmr_frames * 2 + 1] = tdm[f * TDM_CHANNELS + MMR_SLOT[1]];
      for (int s = 0; s < TDM_CHANNELS; ++s) {
        const int v = tdm[f * TDM_CHANNELS + s];
        const int a = v < 0 ? -v : v;
        if (a > pk[s]) pk[s] = a;
      }
      ++mmr_frames;
      if (mmr_frames == feed_frames) {
        s_afe_iface->feed(s_afe, mmr);
        mmr_frames = 0;
      }
    }
    for (int s = 0; s < TDM_CHANNELS; ++s) {   // window max with decay
      const int prev = atomic_load(&s_slot_peak[s]);
      if (pk[s] > prev) atomic_store(&s_slot_peak[s], pk[s]);
      else if (prev > 100) atomic_store(&s_slot_peak[s], prev - 100);
    }
    // Raw uplink feed: slot 0 straight to the encoder task (non-blocking; the
    // afe task drains it every cycle, so a full ring only means it stalled).
    // 4x software gain mirrors AFE_LINEAR_GAIN: at 30 dB PGA speech peaks land
    // around -30 dBFS, a touch quiet for server-side ASR without it.
    if (s_raw_ring) {
      static int16_t raw0[READ_FRAMES];
      for (int f = 0; f < READ_FRAMES; ++f) {
        int v = tdm[f * TDM_CHANNELS + MMR_SLOT[0]] << 2;   // 4x, clamp to int16
        if (v > 32767) v = 32767;
        else if (v < -32768) v = -32768;
        raw0[f] = (int16_t)v;
      }
      xStreamBufferSend(s_raw_ring, raw0, sizeof raw0, 0);
    }
  }
  vTaskDelete(nullptr);
}

// AFE fetch: wake word / VAD / 60 ms PCM frames -> opus -> chat uplink
static void afe_task_fn(void *) {
  static int16_t pcm_acc[PCM_FRAME_SAMPLES];
  int pcm_have = 0;
  static uint8_t opus_out[1024];
  while (s_up) {
    afe_fetch_result_t *r = s_afe_iface->fetch_with_delay(s_afe, pdMS_TO_TICKS(250));
    if (!r || r->ret_value == ESP_FAIL) continue;

    if (r->wakeup_state == WAKENET_DETECTED) {
      s_afe_iface->disable_wakenet(s_afe);
      on_wake_word(s_wake_word[0] ? s_wake_word : "wakenet");
    }
    // Every fetch, not just edges: on_vad only records timestamps (it never
    // closes the mic -- a silence edge used to end a held PTT utterance).
    const bool vad_now = r->vad_state == VAD_SPEECH;
    on_vad(vad_now);
    if (++s_meter_div >= 16) {   // ~1 Hz always: which slots are alive?
      s_meter_div = 0;
      ESP_LOGI(TAG, "mic: s0 %d s1 %d s2 %d s3 %d, up pk %d rms' %d, vad %d, up %d, %s, sent %d drop %d encfail %d",
               atomic_load(&s_slot_peak[0]), atomic_load(&s_slot_peak[1]),
               atomic_load(&s_slot_peak[2]), atomic_load(&s_slot_peak[3]),
               atomic_load(&s_afe_peak), atomic_load(&s_afe_rms),
               vad_now ? 1 : 0, atomic_load(&g_voice_on) ? 1 : 0,
               atomic_load(&s_raw_uplink) ? "raw" : "afe",
               atomic_load(&s_frames), atomic_load(&g_up_drops), atomic_load(&s_enc_fail));
    }

    // Pick this cycle's uplink samples: raw slot-0 PCM from the capture task,
    // or the AFE's processed output. Accumulate into 60 ms opus frames; the
    // loop consumes ALL samples (an earlier guard dropped boundary frames).
    static int16_t raw_tmp[2048];
    const int16_t *up_src = r->data;
    int samples = 0;
    const bool sending = atomic_load(&g_voice_on);
    if (atomic_load(&s_raw_uplink)) {
      if (sending)
        samples = (int)(xStreamBufferReceive(s_raw_ring, raw_tmp, sizeof raw_tmp, 0) / sizeof(int16_t));
      else
        while (xStreamBufferReceive(s_raw_ring, raw_tmp, sizeof raw_tmp, 0) > 0) {}  // drain stale
      up_src = raw_tmp;
    } else {
      while (xStreamBufferReceive(s_raw_ring, raw_tmp, 512, 0) > 0) {}  // keep the ring fresh
      if (sending) samples = r->data_size / (int)sizeof(int16_t);
    }
    if (!sending) pcm_have = 0;   // no stale partial frame across mic open/close
    for (int off = 0; off < samples; ++off) {
      pcm_acc[pcm_have++] = up_src[off];
      if (pcm_have == PCM_FRAME_SAMPLES) {
        if (atomic_load(&g_voice_on)) {
          // Meter the frame that is about to be encoded & sent.
          {
            int pk = 0; int64_t acc = 0;
            for (int i = 0; i < PCM_FRAME_SAMPLES; ++i) {
              const int a = pcm_acc[i] < 0 ? -pcm_acc[i] : pcm_acc[i];
              if (a > pk) pk = a;
              acc += (int64_t)pcm_acc[i] * pcm_acc[i];
            }
            atomic_store(&s_afe_peak, pk);
            atomic_store(&s_afe_rms, (int)(acc / PCM_FRAME_SAMPLES) >> 8);   // scaled
          }
          esp_audio_enc_in_frame_t in = {};
          in.buffer = (uint8_t *)pcm_acc;
          in.len = (uint32_t)s_enc_in_bytes;
          esp_audio_enc_out_frame_t out = {};
          out.buffer = opus_out;
          out.len = sizeof opus_out;
          if (esp_opus_enc_process(s_enc, &in, &out) == 0 && out.encoded_bytes) {
            chat_send_audio(opus_out, (int)out.encoded_bytes);
            atomic_fetch_add(&s_frames, 1);
          } else {
            atomic_fetch_add(&s_enc_fail, 1);
          }
        }
        pcm_have = 0;
      }
    }
  }
  vTaskDelete(nullptr);
}

// Downlink: opus frames from the chat -> decode -> stereo -> codec
static void out_task_fn(void *) {
  uint8_t hdr[2];
  static uint8_t opus[1024];
  static int16_t pcm[PCM_FRAME_SAMPLES * 2];   // decoded mono -> duplicated stereo
  while (s_up) {
    if (xStreamBufferReceive(s_opus_ring, hdr, 2, pdMS_TO_TICKS(100)) != 2) continue;
    const uint16_t len = (uint16_t)(hdr[0] | hdr[1] << 8);
    if (len == 0 || len > sizeof opus || xStreamBufferReceive(s_opus_ring, opus, len, pdMS_TO_TICKS(50)) != len)
      continue;
    esp_audio_dec_in_raw_t raw = {};
    raw.buffer = opus; raw.len = len;
    static int16_t mono[PCM_FRAME_SAMPLES];
    esp_audio_dec_out_frame_t frame = {};
    frame.buffer = (uint8_t *)mono; frame.len = sizeof mono;
    esp_audio_dec_info_t info = {};
    if (esp_opus_dec_decode(s_dec, &raw, &frame, &info) != 0) continue;
    const int n = (int)(frame.decoded_size / sizeof(int16_t));
    for (int i = 0; i < n; ++i) { pcm[2 * i] = mono[i]; pcm[2 * i + 1] = mono[i]; }
    esp_codec_dev_write(s_play, pcm, (int)(n * 2 * sizeof(int16_t)));
  }
  vTaskDelete(nullptr);
}

// ---- public (to the session) ---------------------------------------------------------

bool audio_start(void) {
  if (s_up) return true;
  if (codecs_init() != ESP_OK) return false;
  if (!opus_init()) return false;
  if (!afe_init()) return false;

  s_opus_ring = xStreamBufferCreate(16 * 1024, sizeof(uint16_t) + 1024);
  ESP_RETURN_ON_FALSE(s_opus_ring, false, TAG, "opus ring");
  s_raw_ring = xStreamBufferCreate(8 * 1024, 1);   // ~256 ms of slot-0 PCM
  ESP_RETURN_ON_FALSE(s_raw_ring, false, TAG, "raw ring");

  // The capture buffer is sized by the AFE's real feed chunksize (1024 frames
  // on this build -- a static 512*3 array overflowed and crashed core 0).
  const int feed_frames = s_afe_iface->get_feed_chunksize(s_afe);
  if (feed_frames <= 0 || feed_frames > 4096) return false;
  s_mmr = (int16_t*)heap_caps_malloc((size_t)feed_frames * 2 * sizeof(int16_t),
                                     MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!s_mmr) return false;

  s_up = true;
  xTaskCreate(in_task_fn, "xz_in", 4 * 1024, nullptr, 5, &s_in_task);
  // xz_afe does more than fetch AFE results: it runs the opus encoder
  // (silk_encode_frame_FIX needs ~14 KB of stack alone -- it blew an 8 KB
  // task and rebooted the board on the first PTT press) and forwards the
  // wake word (cJSON + TLS write). 24 KB, decoded from the crash dump.
  xTaskCreate(afe_task_fn, "xz_afe", 24 * 1024, nullptr, 4, &s_afe_task);
  // xz_out runs the opus decoder; SILK decode also leans on the stack.
  xTaskCreate(out_task_fn, "xz_out", 12 * 1024, nullptr, 5, &s_out_task);

  // volume from NVS (or default)
  nvs_handle_t h;
  if (nvs_open("xz_audio", NVS_READONLY, &h) == ESP_OK) {
    uint8_t v = s_volume;
    nvs_get_u8(h, "vol", &v);
    nvs_close(h);
    s_volume = v;
  }
  esp_codec_dev_set_out_vol(s_play, s_volume);
  return true;
}

void audio_stop(void) {
  if (!s_up) return;
  s_up = false;
  // tasks self-delete on s_up == false
  for (int i = 0; i < 100 && (s_in_task || s_afe_task || s_out_task); ++i) vTaskDelay(pdMS_TO_TICKS(10));
  s_in_task = s_afe_task = s_out_task = nullptr;
  if (s_mmr) { heap_caps_free(s_mmr); s_mmr = nullptr; }
  if (s_afe_iface && s_afe) { s_afe_iface->destroy(s_afe); s_afe = nullptr; s_afe_iface = nullptr; }
  if (s_models) { esp_srmodel_deinit(s_models); s_models = nullptr; }
  if (s_enc) { esp_opus_enc_close(s_enc); s_enc = nullptr; }
  if (s_dec) { esp_opus_dec_close(s_dec); s_dec = nullptr; }
  if (s_play) { esp_codec_dev_close(s_play); esp_codec_dev_delete(s_play); s_play = nullptr; }
  if (s_rec) { esp_codec_dev_close(s_rec); esp_codec_dev_delete(s_rec); s_rec = nullptr; }
  if (s_opus_ring) { vStreamBufferDelete(s_opus_ring); s_opus_ring = nullptr; }
  if (s_raw_ring) { vStreamBufferDelete(s_raw_ring); s_raw_ring = nullptr; }
}

void audio_set_wake(bool enable) {
  if (!s_afe_iface || !s_afe) return;
  if (enable) s_afe_iface->enable_wakenet(s_afe);
  else s_afe_iface->disable_wakenet(s_afe);
}

void audio_set_wake_strict(bool on) {
  if (!s_afe_iface || !s_afe) return;
  if (on) {
    if (s_afe_iface->set_wakenet_threshold)
      s_afe_iface->set_wakenet_threshold(s_afe, 1, WAKE_STRICT_THRESHOLD);
  } else {
    if (s_afe_iface->reset_wakenet_threshold)
      s_afe_iface->reset_wakenet_threshold(s_afe, 1);
  }
}

void audio_set_voice(bool enable) { atomic_store(&g_voice_on, enable); }

void audio_play_opus(const uint8_t *data, int len) {
  if (!s_opus_ring || len <= 0 || len > 1024) return;
  uint8_t hdr[2] = { (uint8_t)(len & 0xFF), (uint8_t)(len >> 8) };
  xStreamBufferSend(s_opus_ring, hdr, 2, 0);
  xStreamBufferSend(s_opus_ring, data, (size_t)len, 0);
}

int audio_out_frames_ms(void) {
  // opus ring fill is a rough proxy; the UI only wants a "is audio flowing" feel
  return s_opus_ring ? (int)(xStreamBufferBytesAvailable(s_opus_ring) * 60 / 1024) : 0;
}

void xz_audio_set_volume(int vol) {
  s_volume = vol;
  if (s_play) esp_codec_dev_set_out_vol(s_play, vol);
  nvs_handle_t h;
  if (nvs_open("xz_audio", NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_u8(h, "vol", (uint8_t)vol);
    nvs_commit(h);
    nvs_close(h);
  }
}

}  // namespace xz

bool xz_audio_ready(void) { return xz::s_up; }

namespace xz {
int xz_audio_get_volume(void) { return s_volume; }

void xz_audio_set_uplink_raw(bool raw) { atomic_store(&s_raw_uplink, raw); }
bool xz_audio_get_uplink_raw(void) { return atomic_load(&s_raw_uplink); }
}  // namespace xz

void xz_set_uplink_raw(bool raw) { xz::xz_audio_set_uplink_raw(raw); }
bool xz_uplink_raw(void) { return xz::xz_audio_get_uplink_raw(); }

// ---- serial "esreg" diagnostics: live ES7210 register access --------------
int xz_es7210_read(int reg) {
  if (!xz::s_es7210_ctrl) return -1;
  uint8_t v = 0;
  if (xz::s_es7210_ctrl->read_reg(xz::s_es7210_ctrl, reg, 1, &v, 1) != 0) return -1;
  return v;
}
int xz_es7210_write(int reg, int val) {
  if (!xz::s_es7210_ctrl) return -1;
  uint8_t v = (uint8_t)val;
  return xz::s_es7210_ctrl->write_reg(xz::s_es7210_ctrl, reg, 1, &v, 1) == 0 ? 0 : -1;
}
int xz_audio_set_mic_gain(float db) {
  if (!xz::s_rec) return -1;
  return esp_codec_dev_set_in_channel_gain(xz::s_rec, xz::PHYS_FRONT_MIC_MASK, db) == ESP_OK ? 0 : -1;
}
