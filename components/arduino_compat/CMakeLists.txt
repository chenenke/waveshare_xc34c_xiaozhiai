idf_component_register(
  SRCS "Arduino.cpp"
       "Wire.cpp"
       "Preferences.cpp"
       "SD_MMC.cpp"
       "WString.cpp"
       "IPAddress.cpp"
       "Print.cpp"
       "Stream.cpp"
       "StreamString.cpp"
       "stdlib_noniso.c"
  INCLUDE_DIRS "."
  REQUIRES esp_timer
           esp_driver_gpio
           esp_driver_uart
           esp_driver_sdmmc
           sdmmc
           fatfs
           nvs_flash
           esp_hw_support
           esp_rom
           log
           lwip
           esp_netif
)

# Sources copied from Arduino-ESP32 core are compiled under IDF 6.1.1's
# strict -Wall -Werror -std=gnu++26. Keep their legacy warnings non-fatal
# (the F() macro in WString.h is the canonical definition).
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)
