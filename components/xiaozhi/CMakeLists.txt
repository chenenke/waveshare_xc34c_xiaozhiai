# components/xiaozhi -- the Xiaozhi voice session for the p4xiao shell.
# Pure ESP-IDF (no Arduino); the shell's app layer talks to include/xiaozhi.h.
idf_component_register(
  SRCS "src/xiaozhi_session.cpp"
       "src/xiaozhi_audio.cpp"
       "src/wire_i2c_ctrl.cpp"
  INCLUDE_DIRS "include"
  REQUIRES arduino_compat
           esp_xiaozhi
           esp-sr
           esp_codec_dev
           esp_audio_codec
           esp_driver_i2s
           esp_driver_i2c
           esp_driver_gpio
           nvs_flash
           esp_event
           esp_netif
           esp_wifi
           esp_partition
  PRIV_REQUIRES esp_timer
)
