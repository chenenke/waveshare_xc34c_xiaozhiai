#include "Arduino.h"
#include "driver/uart.h"

HardwareSerial Serial;
TwoWire Wire;
EspClass ESP;

int HardwareSerial::available(void)
{
    size_t n = 0;
    if (uart_get_buffered_data_len(UART_NUM_0, &n) != ESP_OK) return 0;
    return (int)n;
}

int HardwareSerial::read(void)
{
    uint8_t c = 0;
    if (uart_read_bytes(UART_NUM_0, &c, 1, 0) == 1) return (int)c;
    return -1;
}

size_t HardwareSerial::write(uint8_t c)
{
    return fputc((int)c, stdout) == EOF ? 0 : 1;
}

int HardwareSerial::printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vprintf(fmt, ap);
    va_end(ap);
    return n;
}

void pinMode(uint8_t pin, uint8_t mode)
{
    gpio_config_t cfg = {};
    cfg.pin_bit_mask = 1ULL << pin;
    cfg.mode = (mode == INPUT) ? GPIO_MODE_INPUT
             : (mode == OUTPUT_OPEN_DRAIN) ? GPIO_MODE_OUTPUT_OD
             : GPIO_MODE_OUTPUT;
    cfg.pull_up_en = (mode == INPUT_PULLUP) ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
    cfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
    cfg.intr_type = GPIO_INTR_DISABLE;
    gpio_config(&cfg);
}

void digitalWrite(uint8_t pin, uint8_t val)
{
    gpio_set_level((gpio_num_t)pin, val ? 1 : 0);
}

int digitalRead(uint8_t pin)
{
    return gpio_get_level((gpio_num_t)pin);
}
