/* app.h -- the p4frame application API.
 *
 * p4frame is the espos shell (panel UI, side bars, WiFi/web, USB keyboard and
 * mouse, SD storage, touch) with the x86 emulator removed: the central screen
 * area that used to be the emulated PC is now YOUR application's canvas.
 *
 * Fill in the five functions in app_user.cpp. Everything else -- board bring-up,
 * the settings panel (top slide), the side bars, the web file manager, the
 * serial console -- keeps running around it exactly as it did on the Tab5 PC.
 *
 *   app_init()                    once, after the shell is up (SD mounted,
 *                                 WiFi per its setting, web server ready)
 *   app_update(now_ms)            core 1, called in a tight loop (~1 kHz):
 *                                 your logic, input polling, anything slow
 *   app_render(fb, w, h, now_ms)  core 0, ~30 fps: draw RGB565 into fb
 *                                 (APP_W x APP_H); the PPA hardware rotates
 *                                 it onto the panel, so just write pixels
 *   app_event(e)                  input events: USB/touch-screen keys, the
 *                                 pointer (touch acts as a mouse), serial
 *                                 "type <text>" keystrokes
 *
 * Concurrency: app_update runs on core 1, app_render/app_event on core 0.
 * Guard shared state yourself (or keep it to plain volatiles / doubles).
 */
#pragma once
#include <stdint.h>

namespace frame {

// The logical desktop: 1280 x 720 landscape, side bars (side_ui.h) in the
// 160-px margins, the app canvas in the middle 960 x 720.
#ifdef ESP386_TARGET_XC34C
// The XC 3.4C: square 800x800 glass (round view area, corners are dead).
// Desktop, app canvas and panel all coincide -- no rotation, no margins.
constexpr int SCR_W = 800, SCR_H = 800;
constexpr int APP_W = 800, APP_H = 800;
#else
constexpr int SCR_W = 1280, SCR_H = 720;
constexpr int APP_W = 960, APP_H = 720;
#endif

struct Event {
  enum Kind { KEY_DOWN = 0, KEY_UP, POINTER_MOVE, POINTER_DOWN, POINTER_UP } kind;
  uint16_t x, y;            // pointer position in the app canvas (APP_W x APP_H)
  uint8_t key_or_button;    // key: USB HID usage; button: bit0 left, bit1 right
  uint8_t shift_flags;      // key events: bit0 ctrl, bit1 shift, bit2 alt
};

}  // namespace frame

// Implemented by the application (app_user.cpp).
void app_init();
void app_update(uint32_t now_ms);
void app_render(uint16_t* fb, int w, int h, uint32_t now_ms);
void app_event(const frame::Event& e);
