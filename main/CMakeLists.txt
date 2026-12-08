# The p4frame application component: the shell (app.cpp) + the user's app
# (app_user.cpp, the file you edit) + the UI/glue sources.
idf_component_register(
  SRCS "main.cpp"
       "app.cpp"
       "app_user.cpp"
       "m5_shim.cpp"
       "ui.c"
       "px_fonts.c"
       "Panel_JD9365_cmds.c"
  INCLUDE_DIRS "."
               "hid_host"
  REQUIRES arduino_compat
           M5GFX
           xiaozhi
           espressif__esp_lcd_jd9365
           espressif__usb
           espressif__usb_host_hid
           lvgl__lvgl
           esp_wifi
           espressif__esp_wifi_remote
           espressif__esp_hosted
           esp_driver_ppa
           esp_lcd
           esp_mm
           esp_mm
           esp_lcd
           esp_driver_i2s
           esp_driver_gpio
           esp_driver_sdmmc
           sdmmc
           fatfs
           esp_netif
           esp_eth
           esp_http_server
           esp_timer
           esp_psram
           nvs_flash
           esp_hw_support
           esp_rom
           esp_event
           lwip
           esp_http_client
           mbedtls
           heap
           soc
           vfs
           espressif__ip101
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error -Wno-unused-function -Wno-unused-variable)
