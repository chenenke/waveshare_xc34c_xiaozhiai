/* M5Unified.h -- Nano compatibility shim for tab5-pc (Route A).
 *
 * This file shadows the Arduino-library M5Unified.h on purpose: Arduino's
 * sketch-local includes win over library includes. It exposes the exact subset
 * of the M5Unified API that tab5-pc uses, backed by Waveshare ESP32-P4-NANO
 * hardware. Nothing in the tiny386 core, LVGL UI, web server or installer is
 * changed: those only ever talk to M5.*, so they keep working verbatim.
 *
 * Real M5GFX/lgfx is used for the display (fonts, sprites, lvgl glue all stay
 * identical). Only the panel is swapped from Tab5's ST7123 to our JD9366.
 *
 * Implemented:  Display, Touch, In_I2C, Ex_I2C, Power, Rtc, Speaker, update()
 * Stubbed/no-op: IMU, Mic, battery measurement (Nano has no fuel gauge)
 */
#pragma once

#define M5UNIFIED_SHIM 1
#include "board.h"
#include <M5GFX.h>              // real lgfx: LGFX_Device, fonts::Font4, TFT_*, lvgl glue
#include "Panel_JD9366.h"      // JD9366 DSI panel subclass (needs lgfx from M5GFX.h above)
#ifdef ESP386_TARGET_XC34C
#include "Panel_JD9365.h"      // the XC 3.4C's round 800x800 panel (factory init table)
#endif
#include <Wire.h>
#include <Preferences.h>
#include <esp_lcd_panel_ops.h>
#include <driver/i2s_std.h>
#ifdef BOARD_BACKLIGHT_GPIO
#include <driver/ledc.h>
#endif
#include <sys/time.h>
#include <time.h>

// ===========================================================================
// m5:: namespace types that tab5-pc references by name
// ===========================================================================
namespace m5 {
  struct rtc_date_t { uint16_t year; uint8_t month, date; };
  struct rtc_time_t { uint8_t hours, minutes, seconds; };
  struct __attribute__((packed)) rtc_datetime_t {
    rtc_date_t date; rtc_time_t time;
    rtc_datetime_t() = default;
    rtc_datetime_t(const rtc_date_t& d, const rtc_time_t& t) : date{d}, time{t} {}
    rtc_datetime_t(const tm& t)
      : date{(uint16_t)(t.tm_year + 1900), (uint8_t)(t.tm_mon + 1), (uint8_t)t.tm_mday},
        time{(uint8_t)t.tm_hour, (uint8_t)t.tm_min, (uint8_t)t.tm_sec} {}
    void set_tm(tm& t) const {
      t.tm_year = date.year - 1900; t.tm_mon = date.month - 1; t.tm_mday = date.date;
      t.tm_hour = time.hours; t.tm_min = time.minutes; t.tm_sec = time.seconds;
    }
    tm get_tm(void) const { tm t{}; set_tm(t); return t; }
  };
  enum ext_port_mask_t : uint32_t {
    ext_none = 0, ext_PA = 1, ext_PB1 = 2, ext_PB2 = 4, ext_PC1 = 8,
    ext_USB = 16, ext_EXT = 32, ext_MAIN = 64,
  };
}

// ===========================================================================
// I2C helper: bit/register access compatible with M5.In_I2C / M5.Ex_I2C
// ===========================================================================
class NanoI2C {
  uint8_t _sda = BOARD_I2C_SDA, _scl = BOARD_I2C_SCL;
  uint32_t _freq = BOARD_I2C_FREQ;
public:
  void begin(int sda = -1, int scl = -1) {
    if (sda >= 0 && (sda != _sda || scl != _scl)) {
      Wire.end(); _sda = sda; _scl = scl;
    }
    Wire.begin(_sda, _scl, _freq);
  }
  // M5Unified's Ex_I2C.begin(i2c_port_t, sda, scl) overload used by keyboard.h
  void begin(int /*i2c_port_t*/ port, int sda, int scl) { begin(sda, scl); }
  bool writeRegister8(uint8_t addr, uint8_t reg, uint8_t val, uint32_t freq = 0) {
    if (freq) Wire.setClock(freq);
    Wire.beginTransmission(addr); Wire.write(reg); Wire.write(val);
    bool ok = Wire.endTransmission() == 0;
    if (freq) Wire.setClock(_freq);
    return ok;
  }
  uint8_t readRegister8(uint8_t addr, uint8_t reg, uint32_t freq = 0) {
    uint8_t v = 0; readRegister(addr, reg, &v, 1, freq); return v;
  }
  bool readRegister(uint8_t addr, uint8_t reg, uint8_t* buf, size_t len, uint32_t freq = 0) {
    if (freq) Wire.setClock(freq);
    Wire.beginTransmission(addr); Wire.write(reg);
    bool ok = Wire.endTransmission(false) == 0;
    size_t got = 0;
    if (ok) {
      got = Wire.requestFrom((int)addr, (int)len, (int)true);
      ok = got == len;   // a short read is no answer: don't report zeros as a register's value
      for (size_t i = 0; i < len; ++i) buf[i] = got > i ? Wire.read() : 0;
    } else if (len) memset(buf, 0, len);
    if (freq) Wire.setClock(_freq);
    return ok;
  }
  bool bitOn(uint8_t addr, uint8_t reg, uint8_t bits, uint32_t freq = 0) {
    uint8_t v = readRegister8(addr, reg, freq); return writeRegister8(addr, reg, v | bits, freq);
  }
  bool bitOff(uint8_t addr, uint8_t reg, uint8_t bits, uint32_t freq = 0) {
    uint8_t v = readRegister8(addr, reg, freq); return writeRegister8(addr, reg, v & ~bits, freq);
  }
  bool scanID(uint8_t addr, uint32_t /*freq*/ = 0) {
    Wire.beginTransmission(addr); return Wire.endTransmission() == 0;
  }
  // GT911-class devices take 16-bit register addresses, high byte first.
  bool readRegister16(uint8_t addr, uint16_t reg, uint8_t* buf, size_t len, uint32_t freq = 0) {
    if (freq) Wire.setClock(freq);
    Wire.beginTransmission(addr); Wire.write((uint8_t)(reg >> 8)); Wire.write((uint8_t)reg);
    bool ok = Wire.endTransmission(false) == 0;
    size_t got = 0;
    if (ok) {
      got = Wire.requestFrom((int)addr, (int)len, (int)true);
      ok = got == len;
      for (size_t i = 0; i < len; ++i) buf[i] = got > i ? Wire.read() : 0;
    } else if (len) memset(buf, 0, len);
    if (freq) Wire.setClock(_freq);
    return ok;
  }
  bool writeRegister16(uint8_t addr, uint16_t reg, uint8_t val, uint32_t freq = 0) {
    if (freq) Wire.setClock(freq);
    Wire.beginTransmission(addr); Wire.write((uint8_t)(reg >> 8)); Wire.write((uint8_t)reg); Wire.write(val);
    bool ok = Wire.endTransmission() == 0;
    if (freq) Wire.setClock(_freq);
    return ok;
  }
};

// ===========================================================================
// Display. Two board flavors:
//  - xc34c: the Waveshare BSP's own IDF path, verbatim (esp_lcd_new_dsi_bus +
//    esp_lcd_new_panel_io_dbi + esp_lcd_new_panel_jd9365 with the factory
//    394-command table). The lgfx Bus_DSI/Panel_DSI route left the panel black:
//    its writeParams command transport evidently never wakes this JD9365.
//    Text cards draw through an LGFX_Sprite wrapped over the DPI framebuffer.
//  - other boards: real lgfx device with a JD9366 DSI panel; the PPA writes
//    the panel framebuffer directly (config_detail().buffer).
// ===========================================================================
#ifdef ESP386_TARGET_XC34C
#include <esp_lcd_mipi_dsi.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_jd9365.h>
#include <esp_ldo_regulator.h>
#include "Panel_JD9365_cmds.h"

class NanoDisplay {
  esp_lcd_panel_handle_t _panel = nullptr;
  esp_lcd_panel_io_handle_t _io = nullptr;
  uint16_t* _fb = nullptr;
public:
  esp_lcd_panel_io_handle_t panelIO(void) const { return _io; }   // serial "dsi" diagnostics
  bool init(void) {
    // DSI PHY power (BSP: bsp_enable_dsi_phy_power, LDO ch3 @ 2.5V)
    esp_ldo_channel_handle_t ldo = nullptr;
    esp_ldo_channel_config_t ldo_cfg = {};
    ldo_cfg.chan_id = 3;
    ldo_cfg.voltage_mv = 2500;
    esp_ldo_acquire_channel(&ldo_cfg, &ldo);

    esp_lcd_dsi_bus_handle_t bus = nullptr;
    esp_lcd_dsi_bus_config_t bus_cfg = {};
    bus_cfg.bus_id = 0;
    bus_cfg.num_data_lanes = BOARD_PANEL_LANES;
    bus_cfg.phy_clk_src = MIPI_DSI_PHY_PLLREF_CLK_SRC_DEFAULT;   // XTAL: valid on chip v3
    bus_cfg.lane_bit_rate_mbps = 1500;  // factory value (BSP_LCD_MIPI_DSI_LANE_BITRATE_MBPS)
    if (esp_lcd_new_dsi_bus(&bus_cfg, &bus) != ESP_OK) return false;

    // Commands travel over a DBI IO on the DSI bus (the BSP's proven route).
    esp_lcd_dbi_io_config_t dbi_cfg = {};
    dbi_cfg.virtual_channel = 0;
    dbi_cfg.lcd_cmd_bits = 8;
    dbi_cfg.lcd_param_bits = 8;
    if (esp_lcd_new_panel_io_dbi(bus, &dbi_cfg, &_io) != ESP_OK) return false;

    esp_lcd_dpi_panel_config_t dpi_cfg = {};   // BSP display timing, verbatim
    dpi_cfg.dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT;
    dpi_cfg.dpi_clock_freq_mhz = BOARD_DPI_FREQ_MHZ;
    dpi_cfg.virtual_channel = 0;
    dpi_cfg.in_color_format = LCD_COLOR_FMT_RGB565;
    dpi_cfg.out_color_format = LCD_COLOR_FMT_RGB565;
    dpi_cfg.num_fbs = 3;   // factory: CONFIG_BSP_LCD_DPI_BUFFER_NUMS default
    dpi_cfg.video_timing.h_size = BOARD_PANEL_W;
    dpi_cfg.video_timing.v_size = BOARD_PANEL_H;
    dpi_cfg.video_timing.hsync_back_porch = BOARD_HSYNC_BACK;
    dpi_cfg.video_timing.hsync_pulse_width = BOARD_HSYNC_PULSE;
    dpi_cfg.video_timing.hsync_front_porch = BOARD_HSYNC_FRONT;
    dpi_cfg.video_timing.vsync_back_porch = BOARD_VSYNC_BACK;
    dpi_cfg.video_timing.vsync_pulse_width = BOARD_VSYNC_PULSE;
    dpi_cfg.video_timing.vsync_front_porch = BOARD_VSYNC_FRONT;

    jd9365_vendor_config_t vendor = {};
    vendor.init_cmds = jd9365_round_init_cmds;
    vendor.init_cmds_size = JD9365_ROUND_INIT_CMDS_SIZE;
    vendor.mipi_config.dsi_bus = bus;
    vendor.mipi_config.dpi_config = &dpi_cfg;
    vendor.mipi_config.lane_num = BOARD_PANEL_LANES;

    esp_lcd_panel_dev_config_t dev = {};
    dev.bits_per_pixel = 16;
    dev.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
    dev.reset_gpio_num = (gpio_num_t)BOARD_LCD_RST_GPIO;
    dev.vendor_config = &vendor;
    if (esp_lcd_new_panel_jd9365(_io, &dev, &_panel) != ESP_OK) return false;
    if (esp_lcd_panel_reset(_panel) != ESP_OK) return false;
    if (esp_lcd_panel_init(_panel) != ESP_OK) return false;

    void* fb0 = nullptr;
    if (esp_lcd_dpi_panel_get_frame_buffer(_panel, 1, &fb0) != ESP_OK || !fb0) return false;
    _fb = (uint16_t*)fb0;
    memset(fb0, 0, (size_t)BOARD_PANEL_W * BOARD_PANEL_H * 2);
    Serial.printf("[xc] panel: BSP path up, fb=%p\n", fb0);
    return true;
  }
  int width(void) const { return BOARD_PANEL_W; }
  int height(void) const { return BOARD_PANEL_H; }
  uint16_t* fb(void) const { return _fb; }
  void setRotation(int) {}                  // square glass: identity either way
  void display(void) {}                     // DSI scans continuously
  void fillScreen(uint16_t c) {
    if (!_fb) return;
    for (int i = 0; i < BOARD_PANEL_W * BOARD_PANEL_H; ++i) _fb[i] = c;
  }
  // The boot/off text cards, drawn through a sprite over the raw framebuffer.
  void drawCard(const char* line1, const char* line2) {
    if (!_fb) return;
    static lgfx::LGFX_Sprite spr;
    spr.setBuffer(_fb, BOARD_PANEL_W, BOARD_PANEL_H, 16);
    spr.fillSprite(0);
    spr.setTextDatum(lgfx::middle_center);
    spr.setFont(&lgfx::fonts::AsciiFont24x48);
    spr.setTextColor(TFT_WHITE, TFT_BLACK);
    spr.drawString(line1, BOARD_PANEL_W / 2, BOARD_PANEL_H / 2 - 30);
    spr.drawString(line2, BOARD_PANEL_W / 2, BOARD_PANEL_H / 2 + 25);
    spr.deleteSprite();
  }
#else
class NanoDisplay : public lgfx::LGFX_Device {
  lgfx::Bus_DSI _bus;
  lgfx::Panel_JD9366 _panel;
public:
  NanoDisplay(void) {
    auto bcfg = _bus.config();
    bcfg.lane_num = BOARD_PANEL_LANES;   // 2
    bcfg.lane_mbps = BOARD_PANEL_LANE_MBPS;
    bcfg.ldo_chan_id = 3;               // MIPI-DSI PHY LDO (SD card uses on-chip LDO ch4)
    bcfg.ldo_voltage_mv = 2500;
    _bus.config(bcfg);

    auto pcfg = _panel.config();
    pcfg.pin_rst = -1;            // Nano board: LCD reset is not connected
    pcfg.pin_cs = -1;             // DSI panels have no DC pin
    pcfg.panel_width  = BOARD_PANEL_W;
    pcfg.panel_height = BOARD_PANEL_H;
    pcfg.offset_x = 0; pcfg.offset_y = 0;
    pcfg.readable = false;
    pcfg.rgb_order = false;       // BGR, matches the IDF driver's madctl_val=0
    _panel.config(pcfg);

    auto dcfg = _panel.config_detail();
    dcfg.buffer = nullptr;        // lgfx allocates the single DPI framebuffer
    dcfg.dpi_freq_mhz = BOARD_DPI_FREQ_MHZ;
    dcfg.hsync_back_porch = BOARD_HSYNC_BACK;
    dcfg.hsync_pulse_width = BOARD_HSYNC_PULSE;
    dcfg.hsync_front_porch = BOARD_HSYNC_FRONT;
    dcfg.vsync_back_porch = BOARD_VSYNC_BACK;
    dcfg.vsync_pulse_width = BOARD_VSYNC_PULSE;
    dcfg.vsync_front_porch = BOARD_VSYNC_FRONT;
    _panel.config_detail(dcfg);

    _panel.setBus(&_bus);         // Panel_Device::setBus() (not LGFX_Device)
    setPanel(&_panel);
  }
  void drawCard(const char* line1, const char* line2) {
    auto& d = *this;
    d.setTextDatum(lgfx::middle_center);
    d.setTextColor(TFT_WHITE, TFT_BLACK);
    d.drawString(line1, BOARD_PANEL_W / 2, BOARD_PANEL_H / 2 - 30);
    d.drawString(line2, BOARD_PANEL_W / 2, BOARD_PANEL_H / 2 + 25);
  }
#endif

  // M5GFX's setBrightness() goes through M5Unified's power callbacks. Two kinds of backlight:
  //  - I2C LDO (Nano): an on-chip LDO at 0x45/0x96 that answers only at 100 kHz (the BSP adds
  //    its device with that clock); at 400 kHz it NACKs -- brightness never worked before this.
  //  - PWM boost (OSPTek etc., BOARD_BACKLIGHT_GPIO): a SY7200 constant-current boost whose
  //    EN pin is a plain GPIO driven by LEDC; leaving it floating makes the whole panel flicker.
  void setBrightness(uint8_t brightness) {
#ifdef BOARD_BACKLIGHT_GPIO
    static bool _pwm = false;
    if (!_pwm) {   // once: the channel up, SY7200's EN kept from floating
      const ledc_channel_config_t ch = {
        .gpio_num = BOARD_BACKLIGHT_GPIO,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
        .hpoint = 0,
        .flags = { .output_invert = 0 },
      };
      ledc_timer_config_t tim = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .freq_hz = 20000,
        .clk_cfg = LEDC_AUTO_CLK,
      };
      ledc_timer_config(&tim);
      ledc_channel_config(&ch);
      _pwm = true;
    }
    uint32_t d = (uint32_t)brightness * 255u / 255u;   // 0..255 duty in 8-bit resolution
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, d ? (d < 8 ? 8 : d) : 0);  // never deep-dim into flicker
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
#else
    uint8_t v = (uint8_t)(255u * (unsigned)brightness / 255u);
    Wire.setClock(100000);
    Wire.beginTransmission(BOARD_BACKLIGHT_ADDR);
    Wire.write(BOARD_BACKLIGHT_REG); Wire.write(v);
    Wire.endTransmission();
    Wire.setClock(BOARD_I2C_FREQ);
#endif
  }
  void brightness(uint8_t b) { setBrightness(b); }
};

// ===========================================================================
// Touch: poll only (Nano's touch INT is NC). Supports JD9366 TDDI @0x68 and
// GT911 @0x5D/0x14. Exposes M5.Touch's getCount()/getDetail() subset.
// Coordinates are converted into the 1280x720 logical landscape desktop:
//   panel portrait (px,py)  ->  logical (py, BOARD_PANEL_W - px)
// with the same 40-pixel centring pad the PPA output uses.
// ===========================================================================
class NanoTouch {
public:
  struct Point { int16_t x, y; };
private:
  enum Chip { NONE, TDDI, GT911, TDDI_DIRECT } _chip = NONE;
  NanoI2C* _i2c;
  Point _points[5]; size_t _n = 0;
  uint8_t _gt_addr = 0x5D;
  // The GT911's own report range (its config registers, read at probe) and the
  // manual remaps for a mis-mounted glass: persisted in NVS "nano_touch".
  int _gt_xmax = BOARD_PANEL_W, _gt_ymax = BOARD_PANEL_H;
  bool _gt_swap = false, _gt_mx = false, _gt_my = false, _gt_dbg = false;
  int _gt_err = 0;                       // consecutive I2C failures (a glitch is not a finger-up)
  uint32_t _poll_ms = 0, _gap_log_ms = 0;   // poll-gap diagnostics (starving loop?)
  Preferences _p;
  // Must match PANEL_PAD in nano_386.ino.cpp: (FB_W - SCR_H)/2 = (800-720)/2 = 40.
  // Using BOARD_PANEL_H here gave 280 and shifted logical Y by 240px.
  static constexpr int PAD = (BOARD_PANEL_W - 720) / 2;   // 40

#ifdef BOARD_TOUCH_TDDI_DIRECT
  // The OSPTek-style JD9366 TDDI (0x68): the vendor's esp_lcd_touch_jd9366 talks to
  // it with plain 32-bit register reads after a two-write "backdoor" unlock -- no
  // magic preamble per read (the Nano's panel is the one that wedges the bus).
  bool tddiReg32Read(uint32_t reg, uint8_t* buf, size_t len) {
    Wire.beginTransmission(BOARD_TOUCH_TDDI_ADDR);
    Wire.write((uint8_t)(reg >> 24)); Wire.write((uint8_t)(reg >> 16));
    Wire.write((uint8_t)(reg >> 8));  Wire.write((uint8_t)reg);
    if (Wire.endTransmission(false) != 0) return false;
    if ((size_t)Wire.requestFrom((int)BOARD_TOUCH_TDDI_ADDR, (int)len, (int)true) != len) return false;
    for (size_t i = 0; i < len; ++i) buf[i] = Wire.read();
    return true;
  }
  bool tddiReg32Write(uint32_t reg, uint8_t val) {
    Wire.beginTransmission(BOARD_TOUCH_TDDI_ADDR);
    Wire.write((uint8_t)(reg >> 24)); Wire.write((uint8_t)(reg >> 16));
    Wire.write((uint8_t)(reg >> 8));  Wire.write((uint8_t)reg);
    Wire.write(val);
    return Wire.endTransmission() == 0;
  }
  bool probeTDDIDirect() {
    uint8_t id[2] = {0};
    if (!tddiReg32Read(0x40008076, id, 2)) {                      // the chip's ID register
      // Boot may inherit a wedged bus from the previous session (SDA held low
      // mid-byte): clock it out once, then retry before giving up.
      Wire.recover();
      if (!tddiReg32Read(0x40008076, id, 2)) return false;
    }
    if (((id[1] << 8) | id[0]) != 0x9032) return false;           // JD9366T_ID
    // NOTE: do NOT write the vendor por-init pair here
    // (0x40008004=0xA5 + 0x40008081=0x00). On this panel it reflashes the TP
    // firmware and the controller stops ACKing until a full power cycle
    // (verified 2026-12-01: probe then returns "no controller found").
    Serial.printf("[nano] touch: JD9366 TDDI direct (id %04x)\n", (id[1] << 8) | id[0]);
    return true;
  }
  void tddiRevive() {
    // A wedged bus (address NACK everywhere) is usually a slave stuck
    // mid-byte: clock it out with the classic 9-pulse recovery.
    Wire.recover();
  }
  void readTDDIDirect() {
    // Vendor driver v2.5's real path: the report packet is a PLAIN 32-bit
    // register read of 0x20021120 (same transaction as the chip-ID read), no
    // backdoor F2/F3 frame. Verified on hardware 2026-12-01: the framed reads
    // from the panel txt ACK but return all-zero; only this naked read yields
    // report bytes (b0=count, then 5 bytes/point {x_area,x,y_area,y,fix}).
    // NOTE the panel txt's 0x20011120 is wrong -- vendor uses 0x20021120.
    uint8_t b[80] = {0};
    static uint32_t dbg_ticks = 0, dbg_acks = 0, dbg_reports = 0;
    if (!tddiReg32Read(0x20021120, b, 80)) {
      if (dbg_ticks++ % 50 == 0) {
        Wire.recover();                                          // 9-SCL unstick + STOP
        Wire.begin(BOARD_I2C_SDA, BOARD_I2C_SCL, BOARD_I2C_FREQ);
        uint8_t idck[2] = {0};
        const bool id_ok = tddiReg32Read(0x40008076, idck, 2);   // is the TP alive?
        Serial.printf("[nano] touch dbg: report-read NACK (ticks=%u id=%s)\n", dbg_ticks, id_ok ? "alive" : "DEAD");
        // Never send the por-init pair here -- it bricks the TP until power cycle.
      }
      _n = 0; return;
    }
    dbg_ticks++; dbg_acks++;
    if (b[0] == 0x00) { _n = 0; return; }   // no touch
    if (++dbg_reports <= 5 || dbg_reports % 100 == 0)
      Serial.printf("[nano] touch dbg: REPORT b0=%02x p0xa=%02x p0x=%02x p0ya=%02x p0y=%02x (acks=%u)\n",
                    b[0], b[3], b[4], b[5], b[6], dbg_acks);
    _n = 0;
    for (int i = 0; i < 5; ++i) {
      const uint8_t xa = b[3 + i * 5], xo = b[4 + i * 5];
      const uint8_t ya = b[5 + i * 5], yo = b[6 + i * 5];
      if (xa > 100 || ya > 100) continue;   // the vendor's dirty-data filter
      // Raw coords are region-encoded (vendor esp_lcd_touch_jd9366 v2.5): X
      // spans 3 regions of 255, Y spans 5 -- scale to panel space instead of
      // using the raw sum (which skews X ~5%: 3*255=765 vs 800).
      const int px = (int)(((int64_t)(xa * 255 + xo)) * BOARD_PANEL_W / 765);
      const int py = (int)(((int64_t)(ya * 255 + yo)) * BOARD_PANEL_H / 1275);
      if (px >= BOARD_PANEL_W || py >= BOARD_PANEL_H) continue;
      const int lx = py, ly = BOARD_PANEL_W - px - 1 - PAD;
      if (i == 0 && (dbg_reports <= 5 || dbg_reports % 100 == 0))
        Serial.printf("[nano] touch dbg: XY panel=(%d,%d) PAD=%d logical=(%d,%d)\n",
                      px, py, PAD, lx, ly);
      _points[_n++] = {(int16_t)(lx), (int16_t)(ly)};
      if (_n >= 5) break;
    }
  }
#endif

#ifdef BOARD_TOUCH_GT911_PROBE
  // The XC 3.4C's GT911 is a plain I2C device (no TDDI games on its bus):
  // address-scan both strap addresses, then read the product id at 0x8140.
  bool probeGT911() {
    if (_i2c->scanID(BOARD_TOUCH_GT911_ADDR)) _gt_addr = BOARD_TOUCH_GT911_ADDR;
    else if (_i2c->scanID(BOARD_TOUCH_GT911_ALT)) _gt_addr = BOARD_TOUCH_GT911_ALT;
    else return false;
    uint8_t id[4] = {0};
    if (!_i2c->readRegister16(_gt_addr, 0x8140, id, 4)) return false;
    Serial.printf("[xc] touch: GT911 @0x%02X id %c%c%c%c\n", _gt_addr,
                  id[0] >= 32 ? id[0] : '?', id[1] >= 32 ? id[1] : '?',
                  id[2] >= 32 ? id[2] : '?', id[3] >= 32 ? id[3] : '?');
    // The controller's own config: 0x8047..0x804E = {version, X max LE, Y max LE,
    // touch number, module switch1, module switch2}. X/Y max is the coordinate
    // range the reports come in -- if it isn't the panel size the touch map is
    // scaled wrong (a "responds but misaligned" touch). Read it, log it, and
    // scale the reports to the panel in readGT911().
    uint8_t cfg[8] = {0};
    if (_i2c->readRegister16(_gt_addr, 0x8047, cfg, 8)) {
      const int xmax = cfg[1] | (cfg[2] << 8), ymax = cfg[3] | (cfg[4] << 8);
      if (xmax > 0 && xmax < 8192) _gt_xmax = xmax;
      if (ymax > 0 && ymax < 8192) _gt_ymax = ymax;
      Serial.printf("[xc] touch: GT911 cfg v%u X %d Y %d pts %u sw1 %02x sw2 %02x "
                    "(panel %dx%d; serial \"touch\" to map/scale)\n",
                    cfg[0], _gt_xmax, _gt_ymax, cfg[5], cfg[6], cfg[7],
                    BOARD_PANEL_W, BOARD_PANEL_H);
    }
    return true;
  }
#endif

  bool probe() {
    // NOTHING is probed on the NANO. Its panel is a TDDI (the JD9366's own touch at 0x68, and it
    // ACKs 0x5D/0x14 as well): its registers are reached only through the vendor's backdoor
    // command (F2 AA 55 0F F0 68 first -- the touch notes), and any plain register read or address
    // probe of it leaves the bus wedged: EVERYTHING on it (the ES8311 codec, the backlight LDO)
    // then stopped answering -- the codec's "no answer on I2C", runtime brightness, and touch
    // itself, all dead since ever, were this. Until the backdoor protocol is implemented, the
    // panel's touch stays off (the USB mouse works the panel) and the bus stays healthy.
#ifdef BOARD_TOUCH_GT911_PROBE
    if (probeGT911()) { _chip = GT911; return true; }
#endif
#ifdef BOARD_TOUCH_TDDI_DIRECT
    if (probeTDDIDirect()) { _chip = TDDI_DIRECT; return true; }
#endif
    (void)_i2c;
    return false;
  }
  void readTDDI() {
#ifdef BOARD_TOUCH_TDDI_ADDR
    // JD9366 TDDI: report in a 6-byte packet, touch count at reg 0x02.
    uint8_t b[32] = {0};
    if (!_i2c->readRegister(BOARD_TOUCH_TDDI_ADDR, 0x00, b, 6)) { _n = 0; return; }
    int n = b[2] & 0x0F; if (n > 5) n = 5; _n = 0;
    for (int i = 0; i < n; ++i) {
      uint8_t p[4] = {0};
      _i2c->readRegister(BOARD_TOUCH_TDDI_ADDR, (uint8_t)(0x03 + i * 4), p, 4);
      int px = ((p[0] & 0x0F) << 8) | p[1];
      int py = ((p[2] & 0x0F) << 8) | p[3];
      if (px >= BOARD_PANEL_W || py >= BOARD_PANEL_H) continue;
      _points[_n++] = {(int16_t)(py), (int16_t)(BOARD_PANEL_W - px - 1 - PAD)};
    }
#endif
  }
  void readGT911() {
#ifdef BOARD_TOUCH_GT911_ADDR
    // Real GT911 protocol (16-bit registers): 0x814E bit7 = coordinates ready,
    // low nibble = point count, points packed 6 bytes each from 0x8150
    // {track,XH,XL,YH,YL,area}; the status register must be written 0 after a
    // read or reports stop coming (same semantics as esp_lcd_touch_gt911).
    uint8_t st = 0;
    if (!_i2c->readRegister16(_gt_addr, 0x814E, &st, 1)) {
      // A glitched read is NOT a finger-up: hold the last point state and only
      // give up after a run of failures (ghost taps from single NAKs).
      if (++_gt_err >= 5) {
        _n = 0;
        if (_gt_err == 5 || (_gt_err % 200) == 0)
          Serial.printf("[xc] touch: i2c failing (%d reads in a row)\n", _gt_err);
      }
      return;
    }
    if (st & 0x80) {   // coordinates ready
      int n = st & 0x0F; if (n > 5) n = 5;
      if (n == 0) {
        _n = 0;
      } else {
        uint8_t b[30] = {0};
        if (_i2c->readRegister16(_gt_addr, 0x8150, b, (size_t)(n * 6))) {
          _n = 0;
          for (int i = 0; i < n; ++i) {
            int px = ((b[0 + i * 6 + 1] & 0x0F) << 8) | b[0 + i * 6 + 2];
            int py = ((b[0 + i * 6 + 3] & 0x0F) << 8) | b[0 + i * 6 + 4];
            // Reports come in the GT911's own X/Y range (its config, logged at
            // probe): scale to panel space. With equal ranges this is 1:1.
            px = (int)((int64_t)px * BOARD_PANEL_W / _gt_xmax);
            py = (int)((int64_t)py * BOARD_PANEL_H / _gt_ymax);
            // Manual remaps (serial "touch swap|mx|my 0|1"), for a glass mounted
            // mirrored or transposed relative to the panel's scan.
            if (_gt_swap) { const int t = px; px = py; py = t; }
            if (_gt_mx) px = BOARD_PANEL_W - 1 - px;
            if (_gt_my) py = BOARD_PANEL_H - 1 - py;
            if (px < 0 || px >= BOARD_PANEL_W || py < 0 || py >= BOARD_PANEL_H) continue;
            if (_gt_dbg && i == 0)   // raw -> panel, for aligning by hand
              Serial.printf("[xc] touch dbg: raw(%d,%d) xmax %d ymax %d -> (%d,%d)\n",
                            ((b[0 + i * 6 + 1] & 0x0F) << 8) | b[0 + i * 6 + 2],
                            ((b[0 + i * 6 + 3] & 0x0F) << 8) | b[0 + i * 6 + 4],
                            _gt_xmax, _gt_ymax, px, py);
#ifdef BOARD_TOUCH_MAP_IDENTITY
            const int lx = px, ly = py;                       // square panel, no rotation
#else
            const int lx = py, ly = BOARD_PANEL_W - px - 1 - PAD;
#endif
            _points[_n++] = {(int16_t)(lx), (int16_t)(ly)};
          }
        }
        // Point read failed: keep the previous points (the finger is still down).
      }
    } else {
      _n = 0;   // no report pending: finger up
    }
    // Clear the buffer-ready flag; if this write is lost the controller stops
    // updating coordinates (frozen touch), so give it one retry.
    if (!_i2c->writeRegister16(_gt_addr, 0x814E, 0x00))
      _i2c->writeRegister16(_gt_addr, 0x814E, 0x00);
    _gt_err = 0;
#endif
  }
public:
  NanoTouch(NanoI2C* i2c) : _i2c(i2c) {}
  void begin() {
    _p.begin("nano_touch", false);   // manual remaps, if a past "touch" command set any
    _gt_swap = _p.getBool("swap", false);
    _gt_mx = _p.getBool("mx", false);
    _gt_my = _p.getBool("my", false);
    _gt_dbg = _p.getBool("dbg", false);
    if (!probe()) Serial.println("[nano] touch: no controller found");
  }
  // The serial "touch" console: state, and persistable remaps.
  void cfgPrint() const {
    Serial.printf("touch: GT911 %s X %d Y %d -> panel %dx%d, swap %d mx %d my %d dbg %d, i2c err %d\n",
                  _chip == GT911 ? "up" : "down", _gt_xmax, _gt_ymax,
                  BOARD_PANEL_W, BOARD_PANEL_H, _gt_swap, _gt_mx, _gt_my, _gt_dbg, _gt_err);
    Serial.println("touch dbg|swap|mx|my 0|1  (toggle a remap, persisted)");
  }
  bool cfgSet(const char* what, int v) {
    bool* f = !strcmp(what, "dbg") ? &_gt_dbg : !strcmp(what, "swap") ? &_gt_swap :
              !strcmp(what, "mx") ? &_gt_mx : !strcmp(what, "my") ? &_gt_my : nullptr;
    if (!f) return false;
    *f = v != 0;
    _p.putBool(what, *f);
    return true;
  }
  void update() {
    // Poll-gap heartbeat: if the main loop starves touch sampling (a long
    // render frame, a blocked poll), this surfaces it on the serial log.
    const uint32_t ms = millis();
    if (_poll_ms && ms - _poll_ms > 100 && ms - _gap_log_ms > 2000) {
      _gap_log_ms = ms;
      Serial.printf("[xc] touch: poll gap %lums (loop busy?)\n", (unsigned long)(ms - _poll_ms));
    }
    _poll_ms = ms;
    if (_chip == NONE) { if (!probe()) { _n = 0; return; } }
#ifdef BOARD_TOUCH_TDDI_DIRECT
    if (_chip == TDDI_DIRECT) { readTDDIDirect(); return; }
#endif
    if (_chip == TDDI) readTDDI();
#ifdef BOARD_TOUCH_GT911_ADDR   // boards whose panel is TDDI-only skip the GT911 path entirely
    else readGT911();
#endif
  }
  size_t getCount() const { return _n; }
  const Point& getDetail(size_t i) const { static const Point zero{0,0}; return i < _n ? _points[i] : zero; }
};

// ===========================================================================
// Power: Nano has fixed USB power, no PMIC / fuel gauge. setExtOutput (the
// Tab5 USB-A 5V switch) becomes a no-op; powerOff() is a soft reset.
// ===========================================================================
class NanoPower {
public:
  bool setExtOutput(bool, m5::ext_port_mask_t = (m5::ext_port_mask_t)0xFF) { return true; }
  void setExtPower(bool e, m5::ext_port_mask_t m = (m5::ext_port_mask_t)0xFF) { setExtOutput(e, m); }
  void powerOff(void) { Serial.println("[nano] powerOff: soft restart"); ESP.restart(); }
  float getBatteryVoltage(void) { return 0; }   // no gauge on Nano
  float getBatteryCurrent(void) { return 0; }
  bool isCharging(void) { return false; }
};

// ===========================================================================
// RTC: Nano has an optional battery-backed RTC socket, usually unpopulated.
// Use the system clock (set by SNTP/web) and persist it in NVS across reboots.
// ===========================================================================
class NanoRtc {
  Preferences _p;
public:
  bool isEnabled(void) { return true; }   // system clock is always available
  void begin(void) { _p.begin("nano_rtc", false); }
  time_t stored(void) { return (time_t)_p.getULong("utc", 0); }
  void save(void) { _p.putULong("utc", (unsigned long)time(nullptr)); }
  void setSystemTimeFromRtc(void) {
    time_t t = stored();
    if (t >= 1704067200) { struct timeval tv{(time_t)t, 0}; settimeofday(&tv, nullptr); }
  }
  m5::rtc_datetime_t getDateTime(void) {
    time_t t = time(nullptr); struct tm u; gmtime_r(&t, &u); return m5::rtc_datetime_t(u);
  }
  void setDateTime(const m5::rtc_datetime_t& dt) {
    struct tm t = dt.get_tm(); time_t utc = mktime(&t);
    struct timeval tv{utc, 0}; settimeofday(&tv, nullptr); save();
  }
  void setDateTime(const tm* t) {
    if (!t) return; struct tm v = *t; time_t utc = mktime(&v);
    struct timeval tv{utc, 0}; settimeofday(&tv, nullptr); save();
  }
};

// ===========================================================================
// Speaker: I2S output via ES8311 on the Nano. The tiny386 mixer produces a
// 44.1 kHz 16-bit stereo stream; playRaw() queues blocks to an I2S task.
// The amp (GPIO53) is enabled while playing. Codec init is issued over I2C.
// ===========================================================================
class NanoSpeaker {
  i2s_chan_handle_t _tx = nullptr;
  Preferences _p;
  uint8_t _vol = 160;
  bool _begun = false;
  static constexpr int QUEUE = 8;

  bool codecWrite(uint8_t reg, uint8_t val) {
    Wire.beginTransmission(BOARD_ES8311_ADDR);
    Wire.write(reg); Wire.write(val);
    return Wire.endTransmission() == 0;   // checked: a NACK means the codec is off the bus
  }
  bool codecSetup() {
    // ES8311 for playback, slave mode, MCLK from the P4 (256 x fs at 44.1 kHz): the register
    // sequence of the BSP's es8311 driver (espressif/esp_codec_dev: es8311_open + es8311_start +
    // I2S 16-bit + volume + unmute), the one the Nano's factory firmware uses. Register 0x32 is
    // the DAC's volume, linear from -95.5 dB (0x00) to +32 dB (0xFF); the sequence this replaced
    // left it at 0x03 -- silence, as good as no speaker at all.
    bool ok = true;
    ok &= codecWrite(0x0D, 0xFA);   // system, power up
    ok &= codecWrite(0x44, 0x08);   // I2C noise immunity (the driver writes it twice on purpose)
    ok &= codecWrite(0x44, 0x08);
    ok &= codecWrite(0x01, 0x30);   // clock manager: clocks on, conservative first
    ok &= codecWrite(0x02, 0x00);
    ok &= codecWrite(0x03, 0x10);
    ok &= codecWrite(0x16, 0x24);
    ok &= codecWrite(0x04, 0x10);
    ok &= codecWrite(0x05, 0x00);
    ok &= codecWrite(0x0B, 0x00);
    ok &= codecWrite(0x0C, 0x00);
    ok &= codecWrite(0x10, 0x1F);
    ok &= codecWrite(0x11, 0x7F);
    ok &= codecWrite(0x00, 0x80);   // reset released, slave mode
    ok &= codecWrite(0x01, 0x3F);   // MCLK taken from outside the chip
    ok &= codecWrite(0x13, 0x10);
    ok &= codecWrite(0x1B, 0x0A);
    ok &= codecWrite(0x1C, 0x6A);
    ok &= codecWrite(0x44, 0x58);   // the internal reference (ADCL + DACR)
    // the DAC's path on (es8311_start, output mode):
    ok &= codecWrite(0x0E, 0x02);
    ok &= codecWrite(0x12, 0x00);   // the DAC enabled
    ok &= codecWrite(0x14, 0x1A);
    ok &= codecWrite(0x0D, 0x01);
    ok &= codecWrite(0x15, 0x40);
    ok &= codecWrite(0x37, 0x08);   // its ramp rate
    ok &= codecWrite(0x45, 0x00);
    ok &= codecWrite(0x09, 0x0C);   // the DAC's serial port: I2S format, 16-bit, on
    ok &= codecWrite(0x0A, 0x0C);   // the ADC's too (idle, but matches the I2S stream)
    ok &= codecWrite(0x31, 0x00);   // not muted
    ok &= codecVol(_vol);           // the volume, at the codec (reg 0x32)
    return ok;
  }
  bool codecVol(uint8_t v) {   // the DAC's volume register, linear -95.5 dB (0) .. +32 dB (0xFF)
    return codecWrite(0x32, v);
  }
public:
  struct config_t { uint32_t sample_rate = 44100; bool stereo = true; int task_pinned_core = 0; int task_priority = 5; };
  config_t config(void) { return _cfg; }
  void config(const config_t& c) { _cfg = c; }
private:
  config_t _cfg;
public:
  bool begin(void) {
#ifdef ESP386_TARGET_XC34C
    // The xiaozhi voice stack (components/xiaozhi) owns the I2S bus, both
    // codecs and the PA on this board; the shell's system sounds stay silent.
    _begun = true;
    return true;
#else
    if (_begun) return true;
    _p.begin("nano_spk", false); _vol = _p.getUChar("vol", 160);
    pinMode(BOARD_AMP_EN, OUTPUT); digitalWrite(BOARD_AMP_EN, LOW);
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.dma_desc_num = QUEUE; cc.dma_frame_num = 256;
    if (i2s_new_channel(&cc, &_tx, nullptr) != ESP_OK) return false;
    i2s_std_config_t sc = {0};
    sc.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(_cfg.sample_rate);
    sc.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                   _cfg.stereo ? I2S_SLOT_MODE_STEREO : I2S_SLOT_MODE_MONO);
    sc.gpio_cfg = { .mclk = (gpio_num_t)BOARD_I2S_MCLK, .bclk = (gpio_num_t)BOARD_I2S_SCLK,
                    .ws = (gpio_num_t)BOARD_I2S_LRCK, .dout = (gpio_num_t)BOARD_I2S_DOUT,
                    .din = (gpio_num_t)BOARD_I2S_DIN };
    if (i2s_channel_init_std_mode(_tx, &sc) != ESP_OK) { i2s_del_channel(_tx); _tx = nullptr; return false; }
    codecSetup();
    i2s_channel_enable(_tx);
    _begun = true; return true;
#endif
  }
  size_t playRaw(const void* data, size_t len, uint32_t rate, bool /*suspend*/, int /*gain*/, uint8_t /*ch*/) {
    // len counts 16-bit SAMPLES (M5Unified's playRaw semantics, as audio.h passes it: a stereo block
    // of 1024 frames is 2048 samples); the channel takes bytes -- len * 4 read past every block.
    if (!_begun || !_tx) return 0;
    digitalWrite(BOARD_AMP_EN, HIGH);
    size_t written = 0;
    i2s_channel_write(_tx, data, len * 2, &written, pdMS_TO_TICKS(200));
    return len;
  }
  int isPlaying(uint8_t) { return 0; }    // blocking writes: never more than one block queued
  void setVolume(uint8_t v) {
#ifdef ESP386_TARGET_XC34C
    (void)v;   // the xiaozhi stack owns the codec on this board
#else
    _vol = v; codecVol(v); _p.putUChar("vol", v);   // applied at the codec's DAC
#endif
  }
  uint8_t getVolume(void) { return _vol; }
  void amp(bool on) { digitalWrite(BOARD_AMP_EN, on ? HIGH : LOW); }   // the NS4150's enable (GPIO53)
  bool restart() {   // the register sequence again (the I2S clocks running), as serial "spk restart"
    if (!_begun) return false;
    return codecSetup();
  }
  void tone(uint32_t freq, uint32_t duration, uint8_t ch = 0) {   // a test tone, stereo as the stream is
#ifdef ESP386_TARGET_XC34C
    (void)freq; (void)duration; (void)ch;   // no shell beeps on the voice board
#else
    const int n = 512;   // frames per call
    int16_t buf[n * 2];
    for (int i = 0; i < n; ++i) {
      const int16_t s = (int16_t)(sinf(2.0f * PI * freq * i / _cfg.sample_rate) * 12000);
      buf[2 * i] = s; buf[2 * i + 1] = s;
    }
    const uint32_t ms = (uint32_t)((uint64_t)n * 1000 / _cfg.sample_rate);   // one call's worth
    for (uint32_t t = 0; t < (duration + ms - 1) / ms; ++t) playRaw(buf, n * 2, _cfg.sample_rate, true, 1, ch);
#endif
  }
};

// ===========================================================================
// The global M5 object: only the members tab5-pc actually touches.
// ===========================================================================
class M5UnifiedShim {
  NanoI2C _i2c;
public:
  NanoDisplay Display;
  NanoTouch Touch{&_i2c};
  NanoSpeaker Speaker;
  NanoPower Power;
  NanoRtc Rtc;
  NanoI2C& In_I2C = _i2c;
  NanoI2C& Ex_I2C = _i2c;

  struct config_t {
    bool output_power, internal_imu, internal_mic,
         internal_spk, internal_rtc, internal_led;
    uint8_t led_brightness;
    int serial_baud;
    config_t()
      : output_power(true), internal_imu(true), internal_mic(true),
        internal_spk(true), internal_rtc(true), internal_led(true),
        led_brightness(0), serial_baud(115200) {}
  };
  config_t config(void) { return _cfg; }
  void config(const config_t& c) { _cfg = c; }

  void begin(const config_t& cfg = config_t{}) {
    _cfg = cfg;
    Wire.begin(BOARD_I2C_SDA, BOARD_I2C_SCL, BOARD_I2C_FREQ);
    Display.init();
    Display.setRotation(1);           // logical landscape; PPA writes 800x1280 portrait fb
    Rtc.begin();
    Rtc.setSystemTimeFromRtc();
    Touch.begin();
    Speaker.begin();
    pinMode(BOARD_AMP_EN, OUTPUT); digitalWrite(BOARD_AMP_EN, LOW);
    Serial.printf("[nano] M5 shim ready: panel %dx%d, DSI %d-lane, I2C %d/%d\n",
                  BOARD_PANEL_W, BOARD_PANEL_H, BOARD_PANEL_LANES, BOARD_I2C_SDA, BOARD_I2C_SCL);
  }
  void update(void) { Touch.update(); }
private:
  config_t _cfg;
};

extern M5UnifiedShim M5;
