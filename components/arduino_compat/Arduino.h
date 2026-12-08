/* Minimal Arduino API surface needed by the tab5-pc sketch on ESP-IDF 6.1.1.
 * Only classes actually referenced by the application are provided; the
 * hardware-specific ones (Wire / Preferences / SD_MMC) are backed by IDF APIs.
 */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <math.h>
#include <type_traits>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "driver/gpio.h"

#include "WString.h"
#include "Printable.h"
#include "IPAddress.h"
#include "Print.h"
#include "Stream.h"
#include "HardwareSerial.h"
#include "Wire.h"
#include "Preferences.h"
#include "SD_MMC.h"

typedef uint8_t byte;
typedef bool boolean;
#ifndef PROGMEM
#define PROGMEM
#endif
#ifndef pgm_read_byte
#define pgm_read_byte(p) (*(const uint8_t *)(p))
#define pgm_read_word(p) (*(const uint16_t *)(p))
#define pgm_read_dword(p) (*(const uint32_t *)(p))
#endif
#ifndef _BV
#define _BV(b) (1UL << (b))
#endif
#ifndef F
#define F(s) (s)
#endif
#define LOW 0
#define HIGH 1
#define INPUT 0
#define OUTPUT 1
#define INPUT_PULLUP 2
#define OUTPUT_OPEN_DRAIN 3
#define PI 3.1415926535897932384626433832795

#include "esp_system.h"
// Minimal Arduino EspClass. The Nano port only needs ESP.restart()
// (M5Unified.h powerOff) and the usual heap query.
class EspClass {
public:
  void restart(void) { esp_restart(); }
  uint32_t getFreeHeap(void) { return esp_get_free_heap_size(); }
};
extern EspClass ESP;

// Arduino-ESP32 3.3.11 exposed these; IDF 6.1.1 renamed / dropped them.
#include "esp_sleep.h"                 // esp_deep_sleep_start(), esp_sleep_get_wakeup_cause()
#include "soc/soc.h"                   // SOC_NON_CACHEABLE_OFFSET_SRAM
#ifndef constrain
#define constrain(amt, low, high) ((amt) < (low) ? (low) : ((amt) > (high) ? (high) : (amt)))
#endif
#ifndef SOC_NON_CACHEABLE_OFFSET
#define SOC_NON_CACHEABLE_OFFSET SOC_NON_CACHEABLE_OFFSET_SRAM
#endif

template <class T, class U>
constexpr typename std::common_type<T, U>::type min(T a, U b) { return (a < b) ? a : b; }
template <class T, class U>
constexpr typename std::common_type<T, U>::type max(T a, U b) { return (a > b) ? a : b; }

inline unsigned long millis(void) { return (unsigned long)(esp_timer_get_time() / 1000); }
inline unsigned long micros(void) { return (unsigned long)esp_timer_get_time(); }
inline void delay(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }
inline void delayMicroseconds(uint32_t us) { esp_rom_delay_us(us); }
inline void yield(void) { vTaskDelay(0); }

void pinMode(uint8_t pin, uint8_t mode);
void digitalWrite(uint8_t pin, uint8_t val);
int digitalRead(uint8_t pin);
