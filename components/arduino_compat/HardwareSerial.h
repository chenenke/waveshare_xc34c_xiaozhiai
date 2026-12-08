#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include "WString.h"

class HardwareSerial {
public:
    void begin(uint32_t) {}
    void setTxTimeoutMs(uint32_t) {}
    void setTimeout(uint32_t) {}   // nano_board.h maps setTxTimeoutMs -> setTimeout
    void end(void) {}
    int available(void);
    int read(void);
    int peek(void) { return -1; }
    void flush(void) { fflush(stdout); }
    size_t write(uint8_t c);
    size_t write(const char *s) { return fputs(s, stdout); }
    size_t write(const uint8_t *b, size_t n) {
        size_t k = 0;
        for (; k < n; ++k) if (!write(b[k])) break;
        return k;
    }
    int printf(const char *fmt, ...) __attribute__((format(printf, 2, 3)));

    size_t print(const char *s) { return s ? fputs(s, stdout) : 0; }
    size_t print(char c) { return write((uint8_t)c); }
    size_t print(const String &s) { return print(s.c_str()); }
    size_t print(bool v) { return print(v ? "1" : "0"); }
    size_t print(int v) { return printf("%d", v); }
    size_t print(unsigned int v) { return printf("%u", v); }
    size_t print(long v) { return printf("%ld", v); }
    size_t print(unsigned long v) { return printf("%lu", v); }
    size_t print(long long v) { return printf("%lld", v); }
    size_t print(unsigned long long v) { return printf("%llu", v); }
    size_t print(double v) { return printf("%f", v); }

    size_t println(void) { return print("\r\n"); }
    template <class T> size_t println(T v) { return print(v) + print("\r\n"); }
};

extern HardwareSerial Serial;
