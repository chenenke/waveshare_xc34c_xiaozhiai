/* wire_i2c_ctrl.cpp -- esp_codec_dev control interface over the shell's
 * bit-banged Wire (components/arduino_compat), instead of a second hardware
 * I2C controller.
 *
 * Why: the shell's Wire owns GPIO7/8 by bit-banging. Creating an i2c_master
 * bus there too (as the BSP does on a virgin board) makes two drivers fight
 * over the pins mid-transaction -- the ES8311 gets garbage, GPIO conflict
 * warnings rain, and the whole bus destabilises (the first bring-up crashed
 * exactly there). Codec control is a handful of register writes at init and
 * rare volume changes; bit-bang is plenty. The audio itself never touches
 * I2C (ES7210 samples arrive over the ES7210's own I2S/TDM link).
 *
 * Locking: Wire is also polled by the shell (GT911 touch, battery, clock) from
 * the Arduino loop task; volume changes can arrive from the UI task, so every
 * transaction takes the shell's bus mutex (p4frame_i2c_lock, from app.cpp).
 */
#include <Wire.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_codec_dev_defaults.h"

extern "C" void *p4frame_i2c_lock(void);   // app.cpp: the shared Wire bus mutex

static const char *TAG = "xz_wirei2c";

struct wire_ctrl_t {
  audio_codec_ctrl_if_t base;   // vtable (must be first)
  uint8_t addr7;               // 7-bit device address
  bool opened;
};

static SemaphoreHandle_t bus_lock(void) { return (SemaphoreHandle_t)p4frame_i2c_lock(); }

static int wire_open(const audio_codec_ctrl_if_t *ctrl, void *cfg, int cfg_size) {
  auto *w = (wire_ctrl_t *)ctrl;
  (void)cfg; (void)cfg_size;
  w->opened = true;
  return 0;
}
static bool wire_is_open(const audio_codec_ctrl_if_t *ctrl) { return ((wire_ctrl_t *)ctrl)->opened; }
static int wire_close(const audio_codec_ctrl_if_t *ctrl) {
  ((wire_ctrl_t *)ctrl)->opened = false;
  return 0;
}

static int wire_read(const audio_codec_ctrl_if_t *ctrl, int reg, int reg_len, void *data, int data_len) {
  auto *w = (wire_ctrl_t *)ctrl;
  if (!w->opened || reg_len != 1 || data_len <= 0) return -1;
  SemaphoreHandle_t lk = bus_lock();
  if (lk) xSemaphoreTake(lk, portMAX_DELAY);
  Wire.beginTransmission(w->addr7);
  Wire.write((uint8_t)reg);
  bool ok = Wire.endTransmission(false) == 0;   // repeated start
  if (ok) ok = (int)Wire.requestFrom((int)w->addr7, data_len, (int)true) == data_len;
  uint8_t *p = (uint8_t *)data;
  for (int i = 0; i < data_len; ++i) p[i] = ok ? (uint8_t)Wire.read() : 0xFF;
  if (lk) xSemaphoreGive(lk);
  if (!ok) ESP_LOGW(TAG, "read 0x%02X reg 0x%02x NACK", w->addr7, reg);
  return ok ? 0 : -1;
}

static int wire_write(const audio_codec_ctrl_if_t *ctrl, int reg, int reg_len, void *data, int data_len) {
  auto *w = (wire_ctrl_t *)ctrl;
  if (!w->opened || reg_len != 1 || data_len <= 0) return -1;
  SemaphoreHandle_t lk = bus_lock();
  if (lk) xSemaphoreTake(lk, portMAX_DELAY);
  Wire.beginTransmission(w->addr7);
  Wire.write((uint8_t)reg);
  const uint8_t *p = (const uint8_t *)data;
  for (int i = 0; i < data_len; ++i) Wire.write(p[i]);
  bool ok = Wire.endTransmission(true) == 0;
  if (lk) xSemaphoreGive(lk);
  if (!ok) ESP_LOGW(TAG, "write 0x%02X reg 0x%02x NACK", w->addr7, reg);
  return ok ? 0 : -1;
}

// One instance per codec. `addr8` takes the esp_codec_dev convention (8-bit,
// e.g. ES8311_CODEC_DEFAULT_ADDR 0x30) and shifts to Wire's 7-bit form.
extern "C" const audio_codec_ctrl_if_t *xz_wire_ctrl_new(uint8_t addr8) {
  static wire_ctrl_t s[2];
  static int n = 0;
  if (n >= 2) return nullptr;
  wire_ctrl_t &w = s[n++];
  w.base.open = wire_open;
  w.base.is_open = wire_is_open;
  w.base.read_reg = wire_read;
  w.base.write_reg = wire_write;
  w.base.close = wire_close;
  w.addr7 = (uint8_t)(addr8 >> 1);
  w.opened = true;   // esp_codec_dev expects a pre-opened ctrl (the i2c one opens at creation)
  return &w.base;
}
