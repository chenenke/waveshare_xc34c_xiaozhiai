// The framework's disk_access: the web file manager's disk-session API, with
// the emulator's hard-disk images gone. The SD card (vol "sd" on the web page)
// is served straight from its VFS mount; the "hda".."hdd" volumes of the PC
// firmware report "no disk" here (web.h guards on disk_open() failing).
//
// What is kept from the PC firmware's disk_access.h: SDHandle -- the card
// handle reached through a derived class (SD_MMC's members are protected) --
// and DISK_IDLE_MS, which web.h's idle logic still references.
#pragma once
#include <ff.h>
#include <diskio_impl.h>
#include <esp_vfs_fat.h>

// The card behind SD_MMC (a protected member, reached through a derived class).
struct SDHandle : fs::SDMMCFS {
  static sdmmc_card_t* card() { return SD_MMC.*static_cast<sdmmc_card_t* fs::SDMMCFS::*>(&SDHandle::_card); }
  static uint8_t pdrv() { return SD_MMC.*static_cast<uint8_t fs::SDMMCFS::*>(&SDHandle::_pdrv); }
};

static constexpr int64_t DISK_IDLE_MS = 30000;

struct DiskSession {
  int drive = -1;           // always -1 in the framework: no image sessions
  bool changed = false;
  int64_t last_use = 0;
};
static DiskSession g_disk;
static SemaphoreHandle_t g_disk_lock;   // held by whoever uses the session (web handlers)

static FILE* disk_image(int) { return nullptr; }   // the emulator's images: none here
static const char* disk_open(int, String& err) { err = "no hard disk images in the framework"; return nullptr; }
static void disk_close() {}
static void disk_setup() { g_disk_lock = xSemaphoreCreateMutex(); }
static void disk_poll() {}
static void pc_cold_reset() {}
