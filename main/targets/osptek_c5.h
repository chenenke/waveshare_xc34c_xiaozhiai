/* targets/osptek_c5.h -- OSPTEK ESP32-P4C5-Module dev board profile.
 *
 * Verified against the vendor's schematic (V1.5) + the official
 * 10.1" JD9366 example (osptek/display-tft-10.1inch-800x1280):
 *   - panel: the SAME JD9366 800x1280 2-lane DSI timing as the Nano
 *     (76 MHz DPI, HBP28/HPW8/HFP40, VBP20/VPW8/VFP140), DSI PHY on the
 *     on-chip LDO3 (2.5 V) -- values from the vendor's own example
 *   - I2C: SDA=GPIO7, SCL=GPIO8 (schematic + example agree)
 *   - touch: JD9366 TDDI at 0x68, chip ID 0x9032, RST/INT not wired
 *     (the vendor's driver reads its 32-bit register space directly)
 *   - audio: ES8311 (0x18) + NS4150B, amp pin GPIO53 -- same chain as the
 *     Nano; I2S on GPIO9-13 (mapping below, to be confirmed on hardware
 *     by serial "spk tone")
 *   - SD: TF slot on the P4's fixed SDMMC slot-0 IO_MUX pins (GPIO39-44,
 *     same as the Nano -- the schematic pulls all six up)
 *   - WiFi: the onboard ESP32-C5, pre-flashed by the vendor with
 *     ESP-Hosted v2.12.9 slave firmware; the core board does NOT break
 *     GPIO14-19 out -- they are the C5's SDIO (the esp_hosted P4 defaults)
 *   - backlight: SY7200 constant-current boost on GPIO20 (LEDC PWM) --
 *     floating EN made the panel flicker before this was wired up
 *
 * Build: idf.py -DESP386_TARGET=osptek_c5 build
 */
#pragma once

#include <Arduino.h>
#include <soc/soc_caps.h>

// ---- MIPI DSI panel (JD9366, 10.1", 800 x 1280 -- same as nano386) ----------
#define BOARD_PANEL_W        800
#define BOARD_PANEL_H        1280
#define BOARD_PANEL_LANES    2
#define BOARD_DPI_FREQ_MHZ   76
#define BOARD_HSYNC_BACK     28
#define BOARD_HSYNC_PULSE    8
#define BOARD_HSYNC_FRONT    40
#define BOARD_VSYNC_BACK     20
#define BOARD_VSYNC_PULSE    8
#define BOARD_VSYNC_FRONT    140

// Backlight: SY7200 constant-current boost, EN/PWM pin on GPIO20 (schematic
// "U2 SY7200 ... GPIO20"). Driven by LEDC (M5Unified.h): leaving the pin
// floating makes the whole panel FLICKER -- that was this board's first bug.
#define BOARD_BACKLIGHT_GPIO 20
#define BOARD_I2C_SDA        7
#define BOARD_I2C_SCL        8
#define BOARD_I2C_FREQ      400000

// Touch: the JD9366 TDDI at 0x68 (chip ID 0x9032), no RST/INT wired. On this
// vendor's panel the touch registers are reached with PLAIN 32-bit I2C reads
// after a one-time backdoor unlock (the vendor's esp_lcd_touch_jd9366.c),
// unlike the Nano's panel which wedges the whole bus on a bare read.
// BOARD_TOUCH_TDDI_DIRECT switches NanoTouch to that vendor protocol.
#define BOARD_TOUCH_TDDI_ADDR 0x68
#define BOARD_TOUCH_TDDI_DIRECT 1

// ---- SDMMC (slot 0 = the P4's fixed IO_MUX pins, same as nano386) ----------
#define BOARD_SD_CLK         43
#define BOARD_SD_CMD         44
#define BOARD_SD_D0          39
#define BOARD_SD_D1          40
#define BOARD_SD_D2          41
#define BOARD_SD_D3          42

// ---- Audio: ES8311 + NS4150B (same chain as nano386) -----------------------
// I2S on GPIO9-13 as the schematic groups them; the exact order is the
// schematic's text flow (MCLK SCLK LRCK ASDOUT DSDIN -> 9 13 12 10 11) and
// is to be confirmed by ear via serial "spk tone".
#define BOARD_I2S_MCLK       9
#define BOARD_I2S_SCLK       13
#define BOARD_I2S_LRCK       12
#define BOARD_I2S_DOUT       11    // P4 -> codec (the codec's DSDIN)
#define BOARD_I2S_DIN        10    // codec -> P4 (the codec's ASDOUT)
#define BOARD_AMP_EN         53
#define BOARD_ES8311_ADDR    0x18
#define BOARD_AUDIO_RATE     44100

// ---- WiFi: the onboard ESP32-C5 over SDIO (esp_hosted, default pins) -------
// The vendor ships the C5 with ESP-Hosted v2.12.9 (matches our 2.12.x host);
// the P4 side uses the esp_hosted defaults, which the core board wires
// internally (GPIO14-19 are not brought out on purpose).

// ---- Ethernet: the optional PoE adapter board (IP101GRI, RMII) -------------
#define BOARD_ETH_MDC        53    // PoE adapter's RMII table (only when mounted)
#define BOARD_ETH_MDIO       49
#define BOARD_ETH_RST        36

#ifndef setTxTimeoutMs
#define setTxTimeoutMs(ms) setTimeout(ms)
#endif
