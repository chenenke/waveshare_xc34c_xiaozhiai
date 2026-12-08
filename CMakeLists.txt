# p4frame -- the espos UI/operating shell as an application framework on
# ESP-IDF 6.1.1. Same board layer, same panel/side-bar/settings shell as the
# Tab5 PC firmware; the x86 emulator's screen area is the app's canvas (app.h).
cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# ---- target board selection --------------------------------------------------
# One framework, several ESP32-P4 boards. Pick yours at configure time:
#     idf.py build                          (default: xc34c)
#     idf.py -DESP386_TARGET=p4wifi6kit build
# Each board's pin map lives in main/targets/<board>.h.
set(ESP386_TARGET "xc34c" CACHE STRING "Target board: xc34c | nano386 | p4wifi6kit | osptek_c5")
string(TOUPPER "${ESP386_TARGET}" ESP386_TARGET_UPPER)
string(REPLACE "-" "_" ESP386_TARGET_UPPER "${ESP386_TARGET_UPPER}")
idf_build_set_property(COMPILE_OPTIONS "-DESP386_TARGET_${ESP386_TARGET_UPPER}" APPEND)
message(STATUS "ESP386 target board: ${ESP386_TARGET}")

# ---- WiFi co-processor selection (C5 vs C6) ---------------------------------
# The board decides which co-processor is soldered down:
#   nano386, p4wifi6kit -> ESP32-C6
#   osptek_c5          -> ESP32-C5
# Override for a new board with -DESP386_COPROC=c5|c6.
set(ESP386_COPROC "" CACHE STRING "WiFi co-processor: c5 | c6 (empty = derive from board)")
if(ESP386_COPROC STREQUAL "")
  if(ESP386_TARGET STREQUAL "osptek_c5")
    set(ESP386_COPROC "c5")
  else()
    set(ESP386_COPROC "c6")
  endif()
endif()
if(NOT ESP386_COPROC STREQUAL "c5" AND NOT ESP386_COPROC STREQUAL "c6")
  message(FATAL_ERROR "ESP386_COPROC must be c5 or c6, got '${ESP386_COPROC}'")
endif()
message(STATUS "ESP386 WiFi co-processor: ${ESP386_COPROC}")

# The generated sdkconfig is never edited by hand; changing board/coproc is a
# configure-time choice and Kconfig regenerates it. The common defaults first,
# then the coproc fragment (later files win on a Kconfig choice).
set(SDKCONFIG_DEFAULTS
  "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults"
  "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults.coproc_${ESP386_COPROC}")

# The shell ships its own lv_conf.h (a copy is placed in lvgl's src/ so the
# library and the app see identical struct layouts).
idf_build_set_property(COMPILE_OPTIONS "-DLV_CONF_INCLUDE_SIMPLE" APPEND)
idf_build_set_property(COMPILE_OPTIONS "-Wno-error=cpp" APPEND)
idf_build_set_property(COMPILE_OPTIONS "-Wno-deprecated-declarations" APPEND)
idf_build_set_property(COMPILE_OPTIONS "-Wno-error=unused-function" APPEND)
idf_build_set_property(COMPILE_OPTIONS "-Wno-error=unused-variable" APPEND)

project(p4frame)

# The shell ships its own lv_conf.h. LVGL is built with LV_CONF_INCLUDE_SIMPLE,
# whose quote-include only searches the includer's dir (include/lvgl/config/)
# and the component's -I dirs -- main/ is not among them, so the file must
# physically sit inside the component (the component manager wipes
# managed_components/ on every fresh solve; without this copy LVGL silently
# falls back to its builtin allocator and crashes on the side bars).
# NB: src/ is the old LVGL<9.3 trick and no longer visible to the include chain.
file(COPY ${CMAKE_CURRENT_LIST_DIR}/main/lv_conf.h
     DESTINATION ${CMAKE_CURRENT_LIST_DIR}/managed_components/lvgl__lvgl/include)
file(COPY ${CMAKE_CURRENT_LIST_DIR}/main/lv_conf.h
     DESTINATION ${CMAKE_CURRENT_LIST_DIR}/managed_components/lvgl__lvgl/src)
