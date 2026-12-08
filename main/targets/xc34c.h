/* targets/xc34c.h -- Waveshare ESP32-P4-WIFI6-Touch-LCD-3.4C board profile.
 *
 * Round 3.4" 800x800 IPS touch display (JD9365, 2-lane DSI) + GT911 touch +
 * ES8311 codec + NS4150 amp + ES7210 dual-mic (AEC) + ESP32-C6 WiFi.
 *
 * STATUS: complete for panel bring-up (2026-12-03). Every value cross-checked
 * against the official BSP `waveshare/esp32_p4_wifi6_touch_lcd_xc` 3.0.1
 * (managed_components/, include/bsp/esp32_p4_wifi6_touch_lcd_xc.h and
 * esp32_p4_wifi6_touch_lcd_xc.c) -- the same component the factory firmware
 * builds on. Audio capture (ES7210) is wired for the xiaozhi app; the speaker
 * path is the same ES8311+NS4150 the shim already drives.
 */
#pragma once

#include <Arduino.h>
#include <soc/soc_caps.h>

// ---- MIPI DSI panel: 3.4" round 800x800 (JD9365, 2-lane) ----------------------
// Round means square electrically: an 800x800 framebuffer whose corners are
// dead glass. The shell's logical desktop becomes 800x800 (no rotation, no pad).
// DPI timing + lane rate: BSP esp32_p4_wifi6_touch_lcd_xc.c dpi_config.
#define BOARD_PANEL_W        800
#define BOARD_PANEL_H        800
#define BOARD_PANEL_LANES    2
#define BOARD_PANEL_LANE_MBPS 1500   // BSP: BSP_LCD_MIPI_DSI_LANE_BITRATE_MBPS
#define BOARD_DPI_FREQ_MHZ   80
#define BOARD_HSYNC_BACK     20
#define BOARD_HSYNC_PULSE    20
#define BOARD_HSYNC_FRONT    40
#define BOARD_VSYNC_BACK     12
#define BOARD_VSYNC_PULSE    4
#define BOARD_VSYNC_FRONT    24

// ---- Backlight: PWM on GPIO26 (BSP: BSP_LCD_BACKLIGHT, LEDC) ------------------
#define BOARD_BACKLIGHT_GPIO 26
// The panel's hardware reset line (BSP: BSP_LCD_RST; esp_lcd_panel_reset toggles
// it before the init table). lgfx's DSI path ignores pin_rst, so the shim's
// begin() drives it manually.
#define BOARD_LCD_RST_GPIO   27

// ---- I2C: the shared bus (ES8311 codec + ES7210 + GT911) ----------------------
// BSP: BSP_I2C_SDA = GPIO7, BSP_I2C_SCL = GPIO8.
#define BOARD_I2C_SDA        7
#define BOARD_I2C_SCL        8
#define BOARD_I2C_FREQ       400000

// ---- Touch: GT911 on the shared I2C, INT/RST not wired (BSP: GPIO_NUM_NC) ------
// Address is set by the FPC strap: 0x5D or 0x14; the probe tries both. GT911
// registers are 16-bit addressed (0x814E status / 0x8150 points).
#define BOARD_TOUCH_GT911_ADDR 0x5D
#define BOARD_TOUCH_GT911_ALT  0x14
#define BOARD_TOUCH_GT911_PROBE 1   // a real GT911: plain address probing is safe here
#define BOARD_TOUCH_MAP_IDENTITY 1  // square panel: logical coords == panel coords

// ---- SDMMC (slot 0): same Waveshare pin set as the other P4 boards -----------
#define BOARD_SD_CLK         43
#define BOARD_SD_CMD         44
#define BOARD_SD_D0          39
#define BOARD_SD_D1          40
#define BOARD_SD_D2          41
#define BOARD_SD_D3          42

// ---- Audio: ES8311 codec + NS4150 PA + ES7210 dual-mic AEC -------------------
// BSP: BSP_I2S_SCLK=12, BSP_I2S_MCLK=13, BSP_I2S_LCLK=10, BSP_I2S_DOUT=9,
// BSP_I2S_DSIN=11, BSP_POWER_AMP_IO=53. ES7210 (mic ADC) shares these clocks.
#define BOARD_I2S_MCLK       13
#define BOARD_I2S_SCLK       12
#define BOARD_I2S_LRCK       10
#define BOARD_I2S_DOUT       9
#define BOARD_I2S_DIN        11
#define BOARD_AMP_EN         53   // NS4150 PA enable (BSP_POWER_AMP_IO)
#define BOARD_ES8311_ADDR    0x18
#define BOARD_AUDIO_RATE     16000   // xiaozhi's 16 kHz voice rate (not 44100)

// ---- WiFi: ESP32-C6-MINI-1 over SDIO (esp_hosted P4 defaults) ----------------

#ifndef setTxTimeoutMs
#define setTxTimeoutMs(ms) setTimeout(ms)
#endif
