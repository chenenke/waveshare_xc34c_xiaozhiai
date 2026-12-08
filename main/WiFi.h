/* WiFi.h -- network shim for the Nano port (route B): the REAL ESP32-C6.
 *
 * The NANO carries an ESP32-C6-MINI-1 on SDMMC slot 1 (CLK=18, CMD=19,
 * D0-D3=14-17, reset=GPIO54 -- esp_hosted's P4 EV-board defaults, matching
 * this schematic), driven by IDF 6.1's esp_wifi_remote + espressif/esp_hosted
 * (the same lanes the Waveshare factory firmware uses). This shim maps the
 * Arduino WiFi API surface used by net.h / settings_ui.h / web.h onto the
 * real esp_wifi_* API:
 *
 *   WiFi.mode(WIFI_STA)  -> netif + esp_wifi_init/start (once; Arduino's lazy init)
 *   WiFi.begin(s, p)     -> esp_wifi_set_config + esp_wifi_connect
 *   WiFi.status()        -> event-driven (GOT_IP / DISCONNECTED reasons / ...)
 *   WiFi.scanNetworks(true)/scanComplete()/SSID(i)/RSSI(i) -> esp_wifi async scan
 * Ethernet is gone: its RMII REF_CLK (GPIO50) is taken by the USB Host (keybd/mice).
 */
#pragma once
#include <Arduino.h>
#include <IPAddress.h>
#include <esp_wifi.h>
#include <esp_wifi_default.h>
#include <esp_event.h>
#include <esp_netif.h>
#include "lwip/dns.h"
#include "lwip/ip_addr.h"

enum wl_status_t {
  WL_NO_SHIELD = 255, WL_IDLE_STATUS = 0, WL_NO_SSID_AVAIL = 1,
  WL_SCAN_COMPLETED = 2, WL_CONNECTED = 3, WL_CONNECT_FAILED = 4,
  WL_CONNECTION_LOST = 5, WL_DISCONNECTED = 6, WL_CONNECTING = 7,
};
#define WIFI_SCAN_RUNNING (-1)
#define WIFI_SCAN_FAILED  (-2)
#ifndef WIFI_STA
#define WIFI_STA WIFI_MODE_STA
#endif

// ---- the state the WiFi events keep --------------------------------------------------------------------------
static volatile wl_status_t g_nw_state = WL_DISCONNECTED;
static esp_ip4_addr_t g_nw_ip = {};
static bool g_nw_auto_reconnect = true;
static volatile bool g_nw_connecting = false;   // a begin() was issued (not manually disconnected)
static volatile bool g_nw_scan_running = false, g_nw_scan_failed = false;
static wifi_ap_record_t* g_nw_aps = nullptr;
static uint16_t g_nw_apn = 0;

static void nw_event(void*, esp_event_base_t base, int32_t id, void* data) {
  if (base == WIFI_EVENT) {
    switch (id) {
      case WIFI_EVENT_STA_START:
        g_nw_state = WL_DISCONNECTED;
        break;
      case WIFI_EVENT_STA_CONNECTED:
        g_nw_state = WL_IDLE_STATUS;   // waiting for its IP
        break;
      case WIFI_EVENT_STA_DISCONNECTED: {
        const wifi_event_sta_disconnected_t* d = (const wifi_event_sta_disconnected_t*)data;
        if (d->reason == WIFI_REASON_NO_AP_FOUND) g_nw_state = WL_NO_SSID_AVAIL;
        else if (d->reason == WIFI_REASON_AUTH_FAIL || d->reason == WIFI_REASON_ASSOC_FAIL ||
                 d->reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT || d->reason == WIFI_REASON_HANDSHAKE_TIMEOUT)
          g_nw_state = WL_CONNECT_FAILED;
        else g_nw_state = WL_CONNECTION_LOST;
        if (g_nw_connecting && g_nw_auto_reconnect) esp_wifi_connect();   // the driver reconnects
        break;
      }
      case WIFI_EVENT_SCAN_DONE:
        g_nw_scan_running = false;   // records fetched by scanComplete()
        break;
      default:
        break;
    }
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    const ip_event_got_ip_t* e = (const ip_event_got_ip_t*)data;
    g_nw_ip = e->ip_info.ip;
    g_nw_state = WL_CONNECTED;
  }
}

class NanoWiFi {
  esp_netif_t* _netif = nullptr;
  bool _inited = false;
public:
  // Arduino WiFi API surface used by tab5-pc ---------------------------------------------------------------
  void mode(uint8_t) {
    if (_inited) return;   // WiFi.mode(WIFI_STA) brings the stack up, once (net.h: wifi_enable)
    (void)esp_netif_init();
    (void)esp_event_loop_create_default();
    _netif = esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t e = esp_wifi_init(&cfg);
    if (e != ESP_OK) { Serial.printf("[nano] wifi: esp_wifi_init=%d\n", (int)e); return; }
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, nw_event, nullptr);
    esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, nw_event, nullptr);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start();   // the radio up, not joined; begin() joins
    _inited = true;
  }
  void setAutoReconnect(bool b) { g_nw_auto_reconnect = b; }
  bool begin(const char* ssid, const char* pass) {
    wifi_config_t c = {};
    strlcpy((char*)c.sta.ssid, ssid ? ssid : "", sizeof(c.sta.ssid));
    strlcpy((char*)c.sta.password, pass ? pass : "", sizeof(c.sta.password));
    c.sta.threshold.authmode = WIFI_AUTH_OPEN;   // accept anything, like Arduino (open networks included)
    if (esp_wifi_set_config(WIFI_IF_STA, &c) != ESP_OK) return false;
    g_nw_connecting = true;
    g_nw_state = WL_CONNECTING;
    return esp_wifi_connect() == ESP_OK;
  }
  wl_status_t status(void) { return g_nw_state; }
  IPAddress localIP(void) { return IPAddress(g_nw_ip.addr); }
  void setSleep(bool off) { esp_wifi_set_ps(off ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE); }   // arg = power save on
  void disconnect(bool = false, bool = false) {
    g_nw_connecting = false;   // off: stop joining (the stack stays up, like the Tab5)
    esp_wifi_disconnect();
    g_nw_state = WL_DISCONNECTED;
  }
  bool isStackUp(void) { return _inited; }

  // WiFi scan: an asynchronous scan, the results kept for the accessors below (settings_ui.h's list)
  int16_t scanNetworks(bool async = false) {
    if (!_inited) return WIFI_SCAN_FAILED;   // the panel blocks scanning with Wi-Fi off anyway
    free(g_nw_aps); g_nw_aps = nullptr; g_nw_apn = 0;
    g_nw_scan_failed = false; g_nw_scan_running = true;
    wifi_scan_config_t sc = {};
    esp_err_t e = esp_wifi_scan_start(&sc, false);   // always async: WIFI_EVENT_SCAN_DONE collects
    if (e != ESP_OK) { g_nw_scan_failed = true; g_nw_scan_running = false; return WIFI_SCAN_FAILED; }
    if (!async) {
      for (int i = 0; i < 150 && g_nw_scan_running; ++i) vTaskDelay(pdMS_TO_TICKS(20));
      return (int16_t)scanComplete();
    }
    return 0;   // started; poll scanComplete()
  }
  int scanComplete(void) {
    if (g_nw_scan_failed) return WIFI_SCAN_FAILED;
    if (g_nw_scan_running) return WIFI_SCAN_RUNNING;
    if (g_nw_aps) return g_nw_apn;   // the results already fetched, still readable
    uint16_t n = 0;
    if (esp_wifi_scan_get_ap_num(&n) != ESP_OK || n == 0) return 0;   // nothing pending: none found
    g_nw_aps = (wifi_ap_record_t*)malloc(n * sizeof(wifi_ap_record_t));
    esp_wifi_scan_get_ap_records(&n, g_nw_aps);   // consumes them; ours now
    g_nw_apn = n;
    return g_nw_apn;
  }
  void scanDelete(void) {
    free(g_nw_aps); g_nw_aps = nullptr; g_nw_apn = 0; g_nw_scan_failed = false;
  }
  String SSID(int i) { return (g_nw_aps && (uint16_t)i < g_nw_apn) ? String((char*)g_nw_aps[i].ssid) : String(); }
  int8_t RSSI(int i) { return (g_nw_aps && (uint16_t)i < g_nw_apn) ? g_nw_aps[i].rssi : -127; }
  int encryptionType(int i) { return (g_nw_aps && (uint16_t)i < g_nw_apn) ? (int)g_nw_aps[i].authmode : 0; }
  int8_t RSSI(void) {   // the joined network's (the panel's status line)
    wifi_ap_record_t ap = {};
    return esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : -127;
  }
  // DNS helpers used by the serial "dns <host>" debug command.
  int hostByName(const char* name, IPAddress& out) {
    if (!name || !*name) return 0;
    ip_addr_t addr{};
    if (dns_gethostbyname(name, &addr, nullptr, nullptr) == ERR_OK && addr.u_addr.ip4.addr) {
      out = IPAddress((uint32_t)addr.u_addr.ip4.addr);
      return 1;
    }
    return 0;
  }
  IPAddress dnsIP(uint8_t = 0) {
    esp_netif_t* def = esp_netif_get_default_netif();
    esp_netif_dns_info_t d{};
    if (def && esp_netif_get_dns_info(def, ESP_NETIF_DNS_MAIN, &d) == ESP_OK)
      return IPAddress((uint32_t)d.ip.u_addr.ip4.addr);
    return IPAddress((uint32_t)0);
  }
};

extern NanoWiFi WiFi;

// guest_net.h calls Network.begin() to make sure lwIP is up before the PC's NAT bridge starts.
// The real netif comes with WiFi.mode() (above); this only seeds lwIP early, idempotent.
class NanoNetwork {
public:
  bool begin(void) {
    (void)esp_netif_init();
    (void)esp_event_loop_create_default();
    return true;
  }
};
extern NanoNetwork Network;

// ---- SD card power: on-chip LDO channel 4 (VO4) --------------------------
// Handled inside SD_MMC.begin() of the arduino_compat shim (it releases/reacquires
// the periman-owned VO4 handle the same way Arduino-ESP32 3.3.11 does). No-op here.
inline bool nano_sd_power_on(void) { return true; }
