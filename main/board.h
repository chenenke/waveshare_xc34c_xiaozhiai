/* board.h -- target board selection.
 *
 * The whole firmware builds for several ESP32-P4 boards. Every board keeps
 * its pin map and hardware facts in main/targets/<board>.h; this header just
 * picks one at build time via the ESP386_TARGET_* macro, set from the
 * top-level CMakeLists.txt:
 *
 *     idf.py build                    # the default (nano386)
 *     idf.py -DESP386_TARGET=p4wifi6kit build
 *
 * Every target header must define the full BOARD_* macro set (see
 * targets/nano386.h for the reference list and docs/PORTING.md for a
 * step-by-step guide). The required macros below are checked so a half-written
 * target fails to compile instead of frying a backlight.
 */
#pragma once

#if defined(ESP386_TARGET_XC34C)
  #include "targets/xc34c.h"
#elif defined(ESP386_TARGET_NANO386)
  #include "targets/nano386.h"
#elif defined(ESP386_TARGET_P4WIFI6KIT)
  #include "targets/p4wifi6kit.h"
#elif defined(ESP386_TARGET_OSPTEK_C5)
  #include "targets/osptek_c5.h"
#else
  #error "No ESP386_TARGET_* board macro defined. Build with -DESP386_TARGET=<board> (top-level CMakeLists.txt, ESP386_TARGET)."
#endif

// ---- the contract every target header must fulfil --------------------------
#ifndef BOARD_PANEL_W
  #error "target header: BOARD_PANEL_W missing"
#elif !defined(BOARD_PANEL_H)
  #error "target header: BOARD_PANEL_H missing"
#elif !defined(BOARD_I2C_SDA) || !defined(BOARD_I2C_SCL)
  #error "target header: BOARD_I2C_* missing"
#elif !defined(BOARD_ES8311_ADDR) || !defined(BOARD_AMP_EN)
  #error "target header: audio pins missing (BOARD_ES8311_ADDR / BOARD_AMP_EN)"
#elif !defined(BOARD_SD_CLK)
  #error "target header: BOARD_SD_* missing"
#elif !defined(BOARD_BACKLIGHT_ADDR) && !defined(BOARD_BACKLIGHT_GPIO)
  #error "target header: backlight missing (BOARD_BACKLIGHT_ADDR+REG for an I2C LDO, or BOARD_BACKLIGHT_GPIO for a PWM boost)"
#endif
#ifndef BOARD_PANEL_LANE_MBPS
  #define BOARD_PANEL_LANE_MBPS 1050   // JD9366 BSP default; targets may override (xc34c: 1500)
#endif
