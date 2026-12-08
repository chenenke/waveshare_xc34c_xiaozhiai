#pragma once
#include <stdint.h>
#include "sdmmc_cmd.h"

#ifndef SDMMC_FREQ_HIGHSPEED
#define SDMMC_FREQ_HIGHSPEED 40000
#endif

/* fs::SDMMCFS mirrors the Arduino class; disk_access.h reaches into _card
 * and _pdrv through a derived class, so those members must stay public. */
namespace fs {
class SDMMCFS {
public:
    sdmmc_card_t *_card = nullptr;
    uint8_t _pdrv = 0;
    bool _mounted = false;

    bool begin(const char *mountpoint = "/sdcard", bool mode1bit = false,
              bool mode4bit = false, uint32_t freq = SDMMC_FREQ_HIGHSPEED);
    uint64_t cardSize(void);
    void end(void);
};
}

extern fs::SDMMCFS SD_MMC;
