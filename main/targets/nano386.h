/* targets/nano386.h -- Waveshare ESP32-P4-NANO board profile.
 *
 * The default target: a 10.1" 800x1280 JD9366 DSI panel (shown as a 1280x720
 * logical desktop), ES8311 codec + NS4150 amp, on-chip-LDO backlight at
 * I2C 0x45, ESP32-C6 WiFi over SDIO (esp_hosted, P4-EMU default pins),
 * SD card on SDMMC slot 0.
 *
 * All values were extracted from the verified Nano ESP-IDF project
 * (BSP 2.0.1 / IDF 6.1.1), not guessed.
 *
 * If you port a new board: copy this file, name it targets/<yourboard>.h,
 * register it in board.h, and pass -DESP386_TARGET_<YOURBOARD> (see the
 * top-level CMakeLists.txt ESP386_TARGET).
 */
#pragma once

#include <Arduino.h>
#include <soc/soc_caps.h>

// ---- MIPI DSI panel (JD9366, 10.1", 800 x 1280) -----------------------------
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

// Software backlight: on-chip LDO, I2C address 0x45, register 0x96
// (the LDO only answers at 100 kHz -- see M5Unified.h setBrightness).
#define BOARD_BACKLIGHT_ADDR 0x45
#define BOARD_BACKLIGHT_REG  0x96
#define BOARD_I2C_SDA        7
#define BOARD_I2C_SCL        8
#define BOARD_I2C_FREQ       400000

// Touch controller: JD9366 TDDI at 0x68 (chip ID 0x9032). Some panels ship a
// GT911 at 0x5D/0x14 instead: the shim probes both. NOTE: on the Nano the
// TDDI's registers need a backdoor command first; probing it plain stalls the
// whole I2C bus, so the panel touch is DISABLED there (the USB mouse works
// the panel). Coordinates are in the panel's 800x1280 portrait space.
#define BOARD_TOUCH_TDDI_ADDR 0x68
#define BOARD_TOUCH_GT911_ADDR 0x5D
#define BOARD_TOUCH_GT911_ALT  0x14

// ---- SDMMC (Slot 0, 4-bit, high speed) ------------------------------------
#define BOARD_SD_CLK         43
#define BOARD_SD_CMD         44
#define BOARD_SD_D0          39
#define BOARD_SD_D1          40
#define BOARD_SD_D2          41
#define BOARD_SD_D3          42
// Card power is the on-chip LDO channel 4; there is no GPIO power switch and
// no IO expander on the Nano. SD_MMC.begin() on esp32:esp32:esp32p4 uses the
// P4 IO_MUX defaults, which are exactly the pins above -> no re-init needed.
// (Slot 1 is the C6's SDIO -- do NOT put the card there.)

// ---- Audio: ES8311 codec + NS4150B amp ------------------------------------
#define BOARD_I2S_MCLK       13
#define BOARD_I2S_SCLK       12
#define BOARD_I2S_LRCK       10
#define BOARD_I2S_DOUT       9
#define BOARD_I2S_DIN        11
#define BOARD_AMP_EN         53
#define BOARD_ES8311_ADDR    0x18
#define BOARD_AUDIO_RATE     44100

// ---- WiFi: the on-board ESP32-C6, over SDIO (esp_hosted) -------------------
// Defaults of esp_hosted's P4 board (CLK=18, CMD=19, D0-D3=14-17, reset=54),
// which is exactly how the Nano wires its C6 -- no sdkconfig overrides needed.

// ---- RJ45 (Ethernet, optional web transport) ------------------------------
#define BOARD_ETH_MDC        31
#define BOARD_ETH_MDIO       52
#define BOARD_ETH_RST        51

// m5stack's HardwareSerial adds setTxTimeoutMs(); the generic esp32 core does
// not. Map it to setTimeout() (used only by the serial screen-dump command).
#ifndef setTxTimeoutMs
#define setTxTimeoutMs(ms) setTimeout(ms)
#endif
