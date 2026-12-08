# M5GFX as a plain ESP-IDF 6 component (the upstream file uses the removed
# register_component() API; this is the idf_component_register equivalent).
idf_component_register(
  SRCS "src/M5GFX.cpp"
       "src/lgfx/v1/lgfx_v1.cpp"
       "src/lgfx/v1/lgfx_v1_panel.cpp"
       "src/lgfx/v1/lgfx_v1_touch.cpp"
       "src/lgfx/v1/lgfx_v1_platforms.cpp"
       "src/lgfx/v1/LGFXBase.cpp"
       "src/lgfx/v1/lgfx_fonts.cpp"
       "src/lgfx/v1/panel/Panel_M5HDMI.cpp"
       "src/lgfx/Fonts/efont/lgfx_efont_cn.c"
       "src/lgfx/Fonts/efont/lgfx_efont_ja.c"
       "src/lgfx/Fonts/efont/lgfx_efont_kr.c"
       "src/lgfx/Fonts/efont/lgfx_efont_tw.c"
       "src/lgfx/Fonts/IPA/lgfx_font_japan.c"
       "src/lgfx/utility/lgfx_miniz.c"
       "src/lgfx/utility/lgfx_pngle.c"
       "src/lgfx/utility/lgfx_qoi.c"
       "src/lgfx/utility/lgfx_qrcode.c"
       "src/lgfx/utility/lgfx_tjpgd.c"
  INCLUDE_DIRS "src"
  REQUIRES nvs_flash
           efuse
           esp_lcd
           esp_driver_gpio
           esp_timer
           esp_mm
           esp_driver_ledc
           esp_driver_i2s
           esp_driver_ppa
           esp_psram
           hal
)

# M5GFX/lgfx is Arduino-era code; IDF 6.1.1 builds components with
# -Wall -Werror -std=gnu++26, so keep legacy warnings non-fatal.
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)
