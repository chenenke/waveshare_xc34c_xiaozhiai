#pragma once
#include <stdint.h>
#include <stddef.h>

/* Bit-banged I2C master. The sketch only uses register pokes (GT911, RTC,
 * keyboard), so a GPIO bit-bang driver avoids depending on whichever I2C
 * driver generation this IDF ships. SDA/SCL are driven open-drain. */
class TwoWire {
    int _sda = -1, _scl = -1;
    uint32_t _freq = 100000;
    int _addr = 0;
    uint8_t _txbuf[128];
    size_t _txlen = 0;
    uint8_t _rxbuf[128];
    size_t _rxlen = 0, _rxpos = 0;

    void _d(void);
    void _set_sda(int v);
    void _set_scl(int v);
    bool _scl_high(void);   /* clock-stretch tolerant SCL release */
    void _start(void);
    void _stop(void);
    bool _send(uint8_t v);
    uint8_t _recv(bool ack);

public:
    bool begin(int sda, int scl, uint32_t freq = 100000);
    void setClock(uint32_t freq) { if (freq) _freq = freq; }
    void beginTransmission(uint8_t addr) { _addr = addr; _txlen = 0; }
    void beginTransmission(int addr) { beginTransmission((uint8_t)addr); }
    size_t write(uint8_t d) { if (_txlen < sizeof(_txbuf)) _txbuf[_txlen++] = d; return 1; }
    size_t write(const uint8_t *b, size_t n) { size_t k = 0; for (; k < n; ++k) write(b[k]); return k; }
    uint8_t endTransmission(bool stop = true);
    uint8_t requestFrom(int addr, int len, int sendStop = true);
    int available(void) { return (int)(_rxlen - _rxpos); }
    int read(void) { return _rxpos < _rxlen ? _rxbuf[_rxpos++] : -1; }
    void recover(void);     /* 9-SCL-pulse bus unstick + STOP */
    void end(void);
};

extern TwoWire Wire;
