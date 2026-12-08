#include "SD_MMC.h"
#include "esp_vfs_fat.h"
#include "driver/sdmmc_host.h"
#include "driver/gpio.h"
#include "esp_ldo_regulator.h"
#include "esp_rom_sys.h"
#include "esp_log.h"

fs::SDMMCFS SD_MMC;
static const char *TAG = "SD_MMC";
static esp_ldo_channel_handle_t s_ldo = nullptr;

namespace fs {

bool SDMMCFS::begin(const char *mountpoint, bool mode1bit, bool mode4bit, uint32_t freq)
{
    if (_card) return true;
    (void)mode4bit;

    /* Waveshare NANO: VO4 / LDO channel 4 supplies the SD rail at 3.3 V and
     * GPIO45 (active low) gates the load switch. The Arduino core did both
     * inside SD_MMC.begin(); here we reproduce that once, before the mount. */
    if (!s_ldo) {
        esp_ldo_channel_config_t lcfg = {};
        lcfg.chan_id = 4;
        lcfg.voltage_mv = 3300;
        lcfg.voltage_stable_delay_us = 1000;
        esp_err_t le = esp_ldo_acquire_channel(&lcfg, &s_ldo);
        ESP_LOGI(TAG, "LDO ch4: %s", esp_err_to_name(le));
    }
    gpio_config_t g = {};
    g.pin_bit_mask = 1ULL << 45;
    g.mode = GPIO_MODE_OUTPUT;
    g.pull_up_en = GPIO_PULLUP_DISABLE;
    g.pull_down_en = GPIO_PULLDOWN_DISABLE;
    g.intr_type = GPIO_INTR_DISABLE;
    gpio_config(&g);
    gpio_set_level(GPIO_NUM_45, 0);      /* low = SD power on */
    esp_rom_delay_us(10000);

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;      /* the NANO's card is on slot 0 (GPIO43/44/39-42);
                                           * slot 1 is the C6's (esp_hosted, GPIO18/19/14-17) */
    host.max_freq_khz = freq ? freq : SDMMC_FREQ_HIGHSPEED;
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = mode1bit ? 1 : 4;       /* GPIO39-44 = Slot0 on the NANO */

    esp_vfs_fat_sdmmc_mount_config_t mc = {};
    mc.format_if_mount_failed = false;
    mc.max_files = 8;
    mc.allocation_unit_size = 64 * 1024;

    /* Single attempt: a failed re-mount leaves the card in a bad state
     * (sdmmc_init_sd_scr 0x107) and used to reboot-loop with a 16G card. */
    esp_err_t e = esp_vfs_fat_sdmmc_mount(mountpoint, &host, &slot, &mc, &_card);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "mount failed: %s", esp_err_to_name(e));
        _card = nullptr;
        return false;
    }
    _pdrv = 0;          /* first and only FatFs drive registered by the mount */
    _mounted = true;
    return true;
}

uint64_t SDMMCFS::cardSize(void)
{
    if (!_card) return 0;
    return (uint64_t)_card->csd.capacity * _card->csd.sector_size;
}

void SDMMCFS::end(void)
{
    if (_mounted) { esp_vfs_fat_sdcard_unmount("/sdcard", _card); _mounted = false; }
    _card = nullptr;
}

}
