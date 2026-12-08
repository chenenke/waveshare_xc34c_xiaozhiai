/* p4frame entry point: ESP-IDF 6.1.1 + the shell application (app.cpp).
 *
 * USB Host is NOT initialised here: usb_kbd_setup() (usb_hid.h, called from
 * setup()) installs the host library with peripheral_map=BIT0|BIT1 and then
 * hid_host_install(). Under IDF 6.1.1 that exact sequence enumerates the
 * keyboard/mouse on the NANO Type-A port (verified with a minimal probe).
 */
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "nvs_flash.h"
#include "driver/uart.h"
#include "Arduino.h"

extern void setup(void);
extern void loop(void);

extern "C" void app_main(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    /* RX ring buffer for the sketch's serial console (S/F/P commands etc.).
     * Console output still goes through the ROM UART, so this does not clash. */
    uart_driver_install(UART_NUM_0, 512, 0, 0, nullptr, 0);

    printf("\n[p4frame] ESP-IDF 6.1.1 build, starting application\n");
    setup();
    loop();          /* loop() never returns (it has its own for(;;)) */
}
