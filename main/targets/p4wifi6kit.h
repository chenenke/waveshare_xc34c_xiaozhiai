/* targets/p4wifi6kit.h -- Waveshare ESP32-P4-WIFI6-DEV-KIT board profile.
 *
 * Pin map extracted from the board's official example source
 * (github.com/waveshareteam/ESP32-P4-Platform, factory example -> BSP
 * `waveshare/esp32_p4_platform` 2.0.1 on IDF 6.1.1), cross-checked against
 * our working nano386 values: the DEV-KIT follows the same Waveshare P4
 * reference wiring as the NANO -- every pin we need matches it exactly
 * (I2C 7/8, I2S 13/12/10/9/11, PA 53, SD slot0 39-44, backlight LDO
 * 0x45/0x96, C6 over esp_hosted default SDIO 14-19 + reset 54).
 *
 * STATUS: pins from the authoritative source, NOT yet hardware verified.
 * First bring-up: flash like the NANO (native USB CDC, normal esptool),
 * then walk the docs/PORTING.md checklist. Ethernet pins below are copied
 * from the NANO and still unverified (the BSP defines no ETH pins; the
 * onboard 100M port is optional web transport only).
 *
 * The board has no panel of its own: it takes the same 800x1280 JD9366
 * DSI module family as the other targets. If a different panel is mounted,
 * fix the timing section first.
 */
#pragma once

#include <Arduino.h>
#include <soc/soc_caps.h>

// ---- MIPI DSI panel (JD9366 family, 800 x 1280, 2-lane) ----------------------
#define BOARD_PANEL_W        800
#define BOARD_PANEL_H        1280
#define BOARD_PANEL_LANES    2
#define BOARD_DPI_FREQ_MHZ   76
// DPI timing from JD9366_800_1280_PANEL_60HZ_DPI_CONFIG (verified factory values)
#define BOARD_HSYNC_BACK     28
#define BOARD_HSYNC_PULSE    8
#define BOARD_HSYNC_FRONT    40
#define BOARD_VSYNC_BACK     20
#define BOARD_VSYNC_PULSE    8
#define BOARD_VSYNC_FRONT    140

// Software backlight: on-chip LDO, I2C address 0x45, register 0x96 -- the
// BSP's bsp_display_brightness_set() does exactly this (100 kHz, 0-255).
// (the LDO only answers at 100 kHz -- see M5Unified.h setBrightness).
#define BOARD_BACKLIGHT_ADDR 0x45
#define BOARD_BACKLIGHT_REG  0x96
#define BOARD_I2C_SDA        7
#define BOARD_I2C_SCL        8
#define BOARD_I2C_FREQ       400000

// Touch: the panel paired with this kit is the LK WX101CH021I-40Z (10.1"
// 800x1280 JD9366TC TDDI -- docs in D:\hardware\触摸v3). Its TP speaks the
// same direct protocol as the OSPTek panel (I2C 0x68, chip ID 0x9032 at
// reg 0x40008076, soft-reset 0x40008004=0xA5 + por-init 0x40008081=0x00,
// report packet at reg 0x20021120), so the vendor-verified TDDI_DIRECT path
// in M5Unified.h is enabled here.
#define BOARD_TOUCH_TDDI_ADDR 0x68
#define BOARD_TOUCH_TDDI_DIRECT 1
#define BOARD_TOUCH_GT911_ADDR 0x5D
#define BOARD_TOUCH_GT911_ALT  0x14

// ---- SDMMC (Slot 0, 4-bit, high speed) ------------------------------------
#define BOARD_SD_CLK         43
#define BOARD_SD_CMD         44
#define BOARD_SD_D0          39
#define BOARD_SD_D1          40
#define BOARD_SD_D2          41
#define BOARD_SD_D3          42
// P4 IO_MUX defaults for slot 0 are these pins -> no re-init needed.
// (Slot 1 is the C6's SDIO -- do NOT put the card there.)

// ---- Audio: ES8311 codec + amp (BSP: BSP_I2S_* / BSP_POWER_AMP_IO) ---------
#define BOARD_I2S_MCLK       13
#define BOARD_I2S_SCLK       12
#define BOARD_I2S_LRCK       10
#define BOARD_I2S_DOUT       9
#define BOARD_I2S_DIN        11
#define BOARD_AMP_EN         53
#define BOARD_ES8311_ADDR    0x18
#define BOARD_AUDIO_RATE     44100

// ---- WiFi: the on-board ESP32-C6, over SDIO (esp_hosted) -------------------
// esp_hosted's P4 defaults (CLK=18, CMD=19, D0-D3=14-17, reset=54) -- the
// DEV-KIT wires its C6 the same way; no sdkconfig overrides needed.

// ---- RJ45 (onboard 100M, optional web transport) -- TODO verify vs schematic
#define BOARD_ETH_MDC        31
#define BOARD_ETH_MDIO       52
#define BOARD_ETH_RST        51

// m5stack's HardwareSerial adds setTxTimeoutMs(); the generic esp32 core does
// not. Map it to setTimeout() (used only by the serial screen-dump command).
#ifndef setTxTimeoutMs
#define setTxTimeoutMs(ms) setTimeout(ms)
#endif
