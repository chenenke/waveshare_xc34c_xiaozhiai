#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Install the HID host driver on top of the already-running USB host stack
 * (bsp_usb_host_start() must have been called first).
 * Keyboard and mouse behind the on-board USB hub are both supported.
 */
esp_err_t usb_input_start(void);

/** Latest mouse state (logical display coordinates, clamped). */
void usb_input_mouse_get(int32_t *x, int32_t *y, bool *left_button);

/**
 * Pop one key event from the queue.
 * Returns false when empty. *key is either:
 *   - a printable ASCII char (including '\n' and '\b'), or
 *   - LV_KEY_* values (0x100 range) for arrows / enter / esc
 */
bool usb_input_key_get(uint32_t *key);

/** True after at least one keyboard has been enumerated. */
bool usb_input_keyboard_connected(void);

/** True after at least one mouse has been enumerated. */
bool usb_input_mouse_connected(void);

#ifdef __cplusplus
}
#endif
