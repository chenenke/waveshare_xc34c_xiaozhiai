/* frame_config.h -- shared constants and the stand-ins for the emulator types
 * the UI modules (web.h, side_ui.h, settings_ui.h) were written against.
 *
 * The UI layer only ever touches PCConfig as plain configuration data and PC
 * through its shutdown_state handshake, so these POD stand-ins keep all three
 * UI modules compiling -- and behaving -- unchanged.
 */
#pragma once
#include <esp_cache.h>

// The panel's physical frame buffer: 800 x 1280 portrait (JD9366 family). The
// logical desktop is 1280 x 720 landscape; the extra 80 panel columns become a
// 40-px pad each side (PANEL_PAD) under the PPA's rotation, which keeps every
// LVGL side-bar coordinate identical to the Tab5's.
#ifdef ESP386_TARGET_XC34C
constexpr int FB_W = 800, FB_H = 800;   // square glass: desktop == panel, no pad
constexpr int PANEL_PAD = 0;
#else
constexpr int FB_W = 800, FB_H = 1280;
constexpr int PANEL_PAD = (FB_W - 720) / 2;   // 40
#endif

// tiny386's PCConfig, verbatim shape (vendor/tiny386/pc.h): the web page and
// the settings UI read the disk/floppy slots from it. In the framework the
// slots stay empty; the web file manager then shows the SD card alone.
struct PCConfig {
  const char* linuxstart; const char* kernel; const char* initrd; const char* cmdline;
  const char* bios; const char* vga_bios;
  long mem_size; long vga_mem_size;
  const char* disks[4]; int iscd[4];
  const char* fdd[2];
  int fill_cmos; int width; int height; int cpu_gen; int fpu; int enable_serial;
  int vga_force_8dm; const char* cpuid_vendor;
};

// The stand-in for tiny386's PC: the UI pokes shutdown_state (side_ui's power
// button watches the "OS turned it off" handshake). Framework semantics: the
// app is "on" from boot; the side-bar power button sleeps/revives the canvas.
struct PC { volatile int shutdown_state; volatile int reset_request; };

// Cache write-back for panel-FB pixels the CPU drew (M5GFX text, LVGL), so a
// later DMA write by the PPA cannot be overwritten by stale cache lines.
inline void fb_msync(void* p, size_t n, int flags) { esp_cache_msync(p, n, flags); }

// The emulator's translated-code hold guard (web.h, settings_ui.h scope one
// around their PSRAM writes): without translated code there is nothing to
// hold, so it is an empty type.
struct JitHold {};
