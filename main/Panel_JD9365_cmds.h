/* Panel_JD9365_cmds.h -- the factory init table for the XC 3.4C round panel,
 * extracted verbatim from the Waveshare BSP (esp32_p4_wifi6_touch_lcd_xc 3.0.1,
 * lcd_init_cmds[] CONFIG_BSP_LCD_TYPE_800_800_3_4_INCH branch) into the
 * espressif/esp_lcd_jd9365 driver's command format. DO NOT EDIT BY HAND.
 */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "esp_lcd_jd9365.h"

#ifdef __cplusplus
extern "C" {
#endif

#define JD9365_ROUND_INIT_CMDS_SIZE 197
extern const jd9365_lcd_init_cmd_t jd9365_round_init_cmds[JD9365_ROUND_INIT_CMDS_SIZE];

#ifdef __cplusplus
}
#endif
