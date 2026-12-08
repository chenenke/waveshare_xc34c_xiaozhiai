#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Build the UI (home screen + photo album) and register mouse/keyboard
 * LVGL input devices fed by usb_input. Must be called with the LVGL
 * display already started (bsp_display_start_with_config) — the LVGL
 * calls inside run on the caller's context, so wrap with
 * bsp_display_lock/unlock.
 */
void ui_init(void);

#ifdef __cplusplus
}
#endif
