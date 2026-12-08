// Sound: the PC's speaker, Sound Blaster 16 and AdLib, mixed by tiny386 (mixer_callback, 44.1 kHz 16-bit stereo)
// and played through the Nano's speaker (the shim's NanoSpeaker: ES8311 codec, NS4150 amplifier on GPIO53).
//
// A task on core 0 pulls the mix a block at a time. The mixer has to run at the sound's real pace even when nothing
// is heard: it is what drains the Sound Blaster's buffer, and programs wait for the interrupt that follows. So while
// the speaker plays, the speaker's queue sets the pace; while it is off, a timer does.
// The speaker (amplifier) is switched on when a block isn't silent and off again AUDIO_OFF_MS after the last sound:
// the amplifier alone (audio_amp). The I2S channel and the codec start once, at boot (audio_setup: the codec then set
// up a second time with its clocks running, audio_spk_restart), before Wi-Fi:
// started with each sound, they took their DMA descriptors from DMA-capable internal RAM each time, of which Wi-Fi
// leaves a few hundred bytes now and then, and then failed ("i2s_alloc_dma_desc ... failed", "speaker: begin failed"
// every block): noise, at what sounded like the wrong pitch, instead of the sound.
// Only this task touches M5.Speaker after setup. Its begin/end/setVolume talk to the codec on M5Unified's internal
// I2C bus, which the touch screen (touch.h) shares: both hold g_i2c_lock. (The keyboard is on the other bus.)
#pragma once
#include <Preferences.h>

static constexpr int AUDIO_RATE = 44100;
static constexpr int AUDIO_CHUNK = 256;              // frames per mixer call (its buffer: MIXER_BUF_LEN samples)
static constexpr int AUDIO_BLOCK = 1024;             // frames per block handed to the speaker (23 ms)
static constexpr int AUDIO_BUFS = 3;                 // blocks in flight: playRaw() doesn't copy
static constexpr int AUDIO_CH = 0;
static constexpr int64_t AUDIO_OFF_MS = 5000;
static constexpr int AUDIO_QUIET = 64;               // |sample| at or below this counts as silence

static uint8_t g_volume = 160;                       // speaker volume 0-255 (Sym + Alt + Up/Down, serial vol <n>)
static Preferences g_prefs;                          // remembered: the volume
static SemaphoreHandle_t g_i2c_lock;                 // M5Unified's internal I2C bus: speaker codec, touch
struct AudioStats { uint32_t blocks, played, underruns, mix_max_us, peak; bool on; };   // mix_max_us, peak: since the last S
static AudioStats g_astats = {};
static int16_t* g_abuf[AUDIO_BUFS];
static bool g_spk_started = false;   // M5.Speaker began at boot (its I2S channel kept)
static int8_t g_codec_start = 0;     // the codec set up again at boot (audio_setup): 1 done, -1 no answer on I2C
static bool audio_spk_restart();

// The Nano's amplifier is the NS4150 on GPIO53 (NanoSpeaker::amp, under g_i2c_lock here); on the Tab5 it
// was a bit of an IO expander, which the PC port carried over for a while
static void audio_amp(bool on) {
  M5.Speaker.amp(on);
}
static volatile bool g_audio_quiet = false;   // the PC paused or off (side_ui.h): no sound, not even held notes

static void audio_task(void*) {
  bool on = false;
  int next = 0;
  uint8_t vol = 0;
  int64_t last_sound = 0, due = esp_timer_get_time();
  const int64_t block_us = (int64_t)AUDIO_BLOCK * 1000000 / AUDIO_RATE;
  for (;;) {
    if (on) {   // paced by the speaker: keep two blocks queued
      while (M5.Speaker.isPlaying(AUDIO_CH) >= 2) vTaskDelay(1);
      if (!M5.Speaker.isPlaying(AUDIO_CH)) ++g_astats.underruns;
    } else {    // paced by the clock
      const int64_t wait = due - esp_timer_get_time();
      if (wait > 1000) vTaskDelay(pdMS_TO_TICKS(wait / 1000));
      due += block_us;
      if (esp_timer_get_time() - due > 4 * block_us) due = esp_timer_get_time();   // fell far behind: don't race
    }
    const int64_t m0 = esp_timer_get_time();
    int16_t* buf = g_abuf[next];
    memset(buf, 0, AUDIO_BLOCK * 4);
    if (!g_audio_quiet)
      for (int i = 0; i < AUDIO_BLOCK; i += AUDIO_CHUNK) mixer_callback(g_pc, (uint8_t*)(buf + 2 * i), AUDIO_CHUNK * 4);
    ++g_astats.blocks;
    g_astats.mix_max_us = max(g_astats.mix_max_us, (uint32_t)(esp_timer_get_time() - m0));
    bool loud = false;
    uint32_t peak = 0;   // (the loudest sample: serial S)
    for (int i = 0; i < AUDIO_BLOCK * 2; ++i) peak = max(peak, (uint32_t)abs(buf[i]));
    loud = peak > AUDIO_QUIET;
    g_astats.peak = max(g_astats.peak, peak);
    const int64_t now = esp_timer_get_time() / 1000;
    if (loud) last_sound = now;
    xSemaphoreTake(g_i2c_lock, portMAX_DELAY);
    if (loud && !on && g_volume) {
      if (!g_spk_started) g_spk_started = M5.Speaker.begin();   // (at boot it failed: now)
      on = g_spk_started;
      vol = 0;
      if (on) audio_amp(true);
      else Serial.println("speaker: begin failed");
    }
    if (on && vol != g_volume) M5.Speaker.setVolume(vol = g_volume);
    if (on && (now - last_sound > AUDIO_OFF_MS || !g_volume)) {
      audio_amp(false);   // (the channel goes on, with nothing to play: silence)
      on = false;
      due = esp_timer_get_time();
    }
    xSemaphoreGive(g_i2c_lock);
    if (on) {
      M5.Speaker.playRaw(buf, AUDIO_BLOCK * 2, AUDIO_RATE, true, 1, AUDIO_CH);
      ++g_astats.played;
      next = (next + 1) % AUDIO_BUFS;
    }
    g_astats.on = on;
  }
}

static void set_volume(int v) {
  g_volume = (uint8_t)constrain(v, 0, 255);
  g_prefs.putUChar("vol", g_volume);
  Serial.printf("volume %u\n", g_volume);
}

static void audio_setup() {
  g_i2c_lock = xSemaphoreCreateMutex();
  g_prefs.begin("tab5_386", false);
  g_volume = g_prefs.getUChar("vol", 160);
  auto sc = M5.Speaker.config();
  sc.sample_rate = AUDIO_RATE;
  sc.stereo = true;
  sc.task_pinned_core = 0;   // core 1 is the PC's
  sc.task_priority = 5;
  M5.Speaker.config(sc);
  // (in PSRAM: the 12 KB are internal RAM Wi-Fi needs to start, and the speaker's task only copies them out)
  for (auto& b : g_abuf) b = (int16_t*)heap_caps_calloc(AUDIO_BLOCK * 2, sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  g_spk_started = M5.Speaker.begin();   // (its DMA descriptors now, before Wi-Fi takes that RAM)
  if (!g_spk_started) { Serial.println("speaker: begin failed"); return; }
  audio_amp(false);
  // The codec keeps its power over a restart of the Tab5 (a machine switch, a flash, a crash) with its clocks cut
  // while it ran, and begin() sets it up from whatever state that left: now and then all sound then had noise in
  // it, or none came, until the Tab5 was switched off. So at every start it is set up again the way serial "spk
  // restart" does it, which wants the clocks running: a block of silence starts them (M5Unified starts the I2S
  // channel at the first sound and leaves it on).
  if (g_abuf[0]) {
    M5.Speaker.playRaw(g_abuf[0], AUDIO_BLOCK * 2, AUDIO_RATE, true, 1, AUDIO_CH);
    for (int i = 0; i < 200 && M5.Speaker.isPlaying(AUDIO_CH); ++i) delay(1);
    delay(10);
  }
  g_codec_start = audio_spk_restart() ? 1 : -1;
}

static void audio_start() {   // once the PC exists
  xTaskCreatePinnedToCore(audio_task, "audio", 4096, nullptr, 4, nullptr, 0);
}

// At every start (audio_setup) and serial "spk restart": the speaker codec (the Nano's ES8311 at 0x18)
// set up again, its I2S stream running on -- a codec left running by a restart of the Tab5 or a flash
// starts the next time from where it was, and once in a while all sound then crackled until the Tab5 was
// switched off. (The Tab5's ES8388 is gone with its board: the shim's NanoSpeaker::restart does it.)
static bool audio_spk_restart() {
  xSemaphoreTake(g_i2c_lock, portMAX_DELAY);
  const bool amp = digitalRead(BOARD_AMP_EN);
  if (amp) audio_amp(false);
  const bool ok = M5.In_I2C.scanID(BOARD_ES8311_ADDR) && M5.Speaker.restart();
  if (amp) audio_amp(true);
  xSemaphoreGive(g_i2c_lock);
  Serial.printf("speaker: codec %s\n", ok ? "set up again" : "didn't answer on I2C");
  return ok;
}

// serial "codec": the ES8311's readable registers, and the amplifier's pin. Only the registers the
// official driver reads back are read: many of the chip's registers are write-only, and reading one
// of those NACKs -- which looked, whole debugging sessions long, like "the codec doesn't answer on
// I2C" while the bus was fine all along (reg 0x00 is write-only; the old loop started right there).
static void audio_codec_report() {
  static const uint8_t regs[] = {0x09, 0x0A, 0x0D, 0x31, 0x32, 0x44};
  uint8_t r[sizeof(regs)] = {};
  xSemaphoreTake(g_i2c_lock, portMAX_DELAY);
  bool ok = true;
  for (unsigned i = 0; i < sizeof(regs) && ok; ++i)
    ok = M5.In_I2C.readRegister(BOARD_ES8311_ADDR, regs[i], &r[i], 1, BOARD_I2C_FREQ);
  const bool amp_on = digitalRead(BOARD_AMP_EN);
  xSemaphoreGive(g_i2c_lock);
  if (!ok) { Serial.println("codec: no answer on I2C"); return; }
  Serial.printf("codec: 09=%02x 0a=%02x 0d=%02x 31=%02x 32=%02x 44=%02x\n", r[0], r[1], r[2], r[3], r[4], r[5]);
  Serial.printf("codec: amplifier %s, speaker %s (set up again at the start: %s), sound %s, volume %u\n",
                amp_on ? "on" : "off", g_spk_started ? "started" : "not started",
                g_codec_start > 0 ? "yes" : g_codec_start < 0 ? "no answer" : "no", g_astats.on ? "playing" : "idle",
                g_volume);
}
