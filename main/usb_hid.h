// USB keyboards and mice on the Nano's Type-A port (ESP32-P4 HS + FS USB Host).
//
// Ported from the verified Waveshare IDF project:
//   D:\hardware\esp32\esp32p4\esp32p4nano\main\usb_input.c
//   managed_components/espressif__usb_host_hid/{hid_host.c, include/usb/*.h}
// (copied into this sketch as hid_host.c + hid_host/*.h, component v1.2.1).
//
// The Type-A connector sits BEHIND AN ON-BOARD USB HUB. Arduino-ESP32 3.3.11's
// libusb.a already contains the external-hub driver (EXT_HUB / hub_driver /
// usbh_* symbols), but a hand-rolled bare client never receives NEW_DEV for
// devices behind that hub. The HID class driver (hid_host_install) registers
// its own client and enumerates hub downstream interfaces itself -- this is
// exactly the path used by the verified BSP.
//
// IMPORTANT: do NOT send SET_PROTOCOL / SET_IDLE class requests. The verified
// BSP notes that this receiver wedges its keyboard interface on them (needs a
// replug to recover). hid_host_device_open() does not send them; we only open
// and start the interface.
//
// A mouse report goes straight to the PC's PS/2 mouse (input_put's queue). A
// keyboard report goes through a queue to the display task (usb_kbd_poll),
// which turns its differences from the last one into key presses/releases.
#pragma once
#include <usb/usb_host.h>
#include "esp_log.h"
#include "hid_host/hid_host.h"

static constexpr int USB_KBD_MAX = 4;   // keyboards and mice at once
static constexpr uint8_t HID_SCROLL_LOCK = 0x47;

struct UsbReport { int8_t slot; uint8_t r[8]; };   // r all 0 with slot: the keyboard went away (release its keys)
static QueueHandle_t g_usb_q;

struct UsbStats { uint32_t keyboards, mice, reports, mouse_reports; };
static UsbStats g_ustats = {};

// Virtual absolute pointer for the settings panel (the NANO screen has NO touch):
// USB mouse deltas accumulate into LVGL's 1280x720 landscape coordinates. While the
// panel is open, ui_touch() (settings_ui.h) reports them to the panel's pointer indev,
// drawing a cursor -- that is how the panel is operated without touch. While it is
// closed the pointer stays alive too: over the side panels (side_owns) its reports
// click the side buttons (side_ui.h's vmouse_side_poll) instead of the PC's mouse, so
// the PC's pointer rests at its own screen edge while ours is on a side button.
static volatile int32_t g_vm_x = 640, g_vm_y = 360;
static volatile uint8_t g_vm_btn = 0, g_vm_on = 0;
static bool vmouse_side_here();   // (side_ui.h): the pointer over the side panels: its reports are theirs
static void vmouse_move(int8_t dx, int8_t dy, uint8_t btn) {
  if (btn & 7) {   // a held button freezes the pointer: hand jitter can not turn
    g_vm_btn = (uint8_t)(btn & 7);   // the click into a drag, so clicks are solid
    return;
  }
  g_vm_btn = 0;
  int32_t x = g_vm_x + dx, y = g_vm_y + dy;
  if (x < 0) x = 0; else if (x >= SCR_W) x = SCR_W - 1;
  if (y < 0) y = 0; else if (y >= SCR_H) y = SCR_H - 1;
  g_vm_x = x; g_vm_y = y;
  g_vm_on = 1;
}

// One slot per HID interface, so usb_kbd_poll() can diff consecutive reports.
static hid_host_device_handle_t g_hid_dev[USB_KBD_MAX] = {};
static uint8_t g_hid_proto[USB_KBD_MAX] = {};

static int hid_slot(hid_host_device_handle_t h, uint8_t proto) {
  for (int i = 0; i < USB_KBD_MAX; ++i)
    if (g_hid_dev[i] == h) return i;
  for (int i = 0; i < USB_KBD_MAX; ++i)
    if (!g_hid_dev[i]) { g_hid_dev[i] = h; g_hid_proto[i] = proto; return i; }
  return -1;
}

static void hid_release(int slot) {
  const uint8_t proto = g_hid_proto[slot];
  g_hid_dev[slot] = nullptr;
  g_hid_proto[slot] = 0;
  if (proto == HID_PROTOCOL_KEYBOARD) {
    UsbReport rep{(int8_t)slot, {}};   // all keys up
    if (g_usb_q) xQueueSend(g_usb_q, &rep, pdMS_TO_TICKS(10));
    if (g_ustats.keyboards) --g_ustats.keyboards;
    Serial.printf("usb: keyboard unplugged\n");
  } else if (proto == HID_PROTOCOL_MOUSE) {
    if (g_pc && !g_panel_open) input_put({1, 0, 0, 0});   // its buttons up
    g_vm_on = 0;   // its cursor leaves the panel with it
    if (g_ustats.mice) --g_ustats.mice;
    Serial.printf("usb: mouse unplugged\n");
  }
}

static int g_hid_dump = 0;   // dump the first few reports so the wire format is visible on the console

static void hid_iface_cb(hid_host_device_handle_t h, hid_host_interface_event_t ev, void*) {
  if (ev == HID_HOST_INTERFACE_EVENT_DISCONNECTED) {
    for (int i = 0; i < USB_KBD_MAX; ++i)
      if (g_hid_dev[i] == h) hid_release(i);
    hid_host_device_close(h);
    return;
  }
  if (ev != HID_HOST_INTERFACE_EVENT_INPUT_REPORT) return;

  uint8_t data[64] = {};
  size_t len = 0;
  if (hid_host_device_get_raw_input_report_data(h, data, sizeof(data), &len) != ESP_OK) return;
  hid_host_dev_params_t p = {};
  if (hid_host_device_get_params(h, &p) != ESP_OK) return;
  const int slot = hid_slot(h, p.proto);
  if (slot < 0) return;

  if (g_hid_dump < 60) {
    ++g_hid_dump;
    Serial.printf("[nano] hid report: proto=%u sub=%u len=%u  %02x %02x %02x %02x %02x %02x %02x %02x\n",
                  p.proto, p.sub_class, (unsigned)len, data[0], data[1], data[2], data[3],
                  data[4], data[5], data[6], data[7]);
  }

  if (p.proto == HID_PROTOCOL_KEYBOARD) {
    if (len < 8) return;
    // Boot protocol: [modifier][reserved][6 keys] = 8 bytes. Some receivers
    // prepend a report ID -> take the LAST 8 bytes so both layouts work.
    const uint8_t* r = data + (len - 8);
    UsbReport rep{(int8_t)slot, {}};
    memcpy(rep.r, r, 8);
    ++g_ustats.reports;
    if (g_usb_q) xQueueSend(g_usb_q, &rep, 0);
  } else if (p.proto == HID_PROTOCOL_MOUSE) {
    if (len < 3) return;
    // Boot: [buttons][dx][dy]; many wireless receivers prepend report ID 1/2.
    const uint8_t* r = (len >= 4 && (data[0] == 1 || data[0] == 2)) ? data + 1 : data;
    vmouse_move((int8_t)r[1], (int8_t)r[2], r[0] & 7);   // the virtual pointer: the panel's, or the side buttons'
    if (g_pc && !g_panel_open && !vmouse_side_here())    // over the side panels: the pointer's, not the PC's
      input_put({1, (int8_t)(r[0] & 7), (int8_t)r[1], (int8_t)r[2]});
    ++g_ustats.mouse_reports;
  }
}

static void hid_driver_cb(hid_host_device_handle_t h, hid_host_driver_event_t ev, void*) {
  if (ev != HID_HOST_DRIVER_EVENT_CONNECTED) return;
  hid_host_dev_params_t p = {};
  if (hid_host_device_get_params(h, &p) != ESP_OK) return;
  Serial.printf("[nano] hid: device proto=%u sub=%u addr=%u iface=%u\n",
                p.proto, p.sub_class, p.addr, p.iface_num);
  if (p.proto != HID_PROTOCOL_KEYBOARD && p.proto != HID_PROTOCOL_MOUSE) return;
  hid_host_device_config_t dc = {};
  dc.callback = hid_iface_cb;
  dc.callback_arg = nullptr;
  esp_err_t e = hid_host_device_open(h, &dc);
  if (e != ESP_OK) { Serial.printf("[nano] hid open failed: %d\n", (int)e); return; }
  // No SET_PROTOCOL / SET_IDLE: the verified BSP forbids them (wedges keyboards).
  e = hid_host_device_start(h);
  if (e != ESP_OK) {
    Serial.printf("[nano] hid start failed: %d\n", (int)e);
    hid_host_device_close(h);
    return;
  }
  if (p.proto == HID_PROTOCOL_KEYBOARD) ++g_ustats.keyboards; else ++g_ustats.mice;
  Serial.printf("[nano] usb: HID %s addr=%u iface=%u connected\n",
                p.proto == HID_PROTOCOL_KEYBOARD ? "keyboard" : "mouse", p.addr, p.iface_num);
}

static void hid_install_task(void*) {
  // EXACT copy of the verified BSP (main.c): bsp_usb_host_start() creates the
  // library event task, then usb_input_start() installs hid_host right away.
  // NO extra delay, NO manual root-port power. usb_host_install() powers the
  // root ports itself (root_port_unpowered defaults to false) -- that is the
  // path proven working on this board by the IDF 6.1.1 BSP.
  hid_host_driver_config_t dc = {};
  dc.create_background_task = true;
  dc.task_priority = 5;
  dc.stack_size = 4096;
  dc.core_id = 0;
  dc.callback = hid_driver_cb;
  dc.callback_arg = nullptr;
  esp_err_t h = hid_host_install(&dc);
  Serial.printf("[nano] hid_host_install: %d\n", (int)h);
  vTaskDelete(nullptr);
}

// ---------------------------------------------------------------------------
// Diagnostic probe. Arduino-ESP32 3.3.11's PREBUILT libusb.a is compiled with
// CONFIG_LOG_MAXIMUM_LEVEL=1 (ERROR only), so every ESP_LOGI/D/V from
// USB HOST / HUB / HCD DWC / EXT_HUB is compiled out and esp_log_level_set()
// CANNOT bring it back. Without our own probe we are flying blind: no log line
// does NOT mean "no device". This bare client reports NEW_DEV events and polls
// usb_host_device_addr_list_fill() -- the definitive "is anything enumerated
// on the bus" evidence.
// ---------------------------------------------------------------------------
static void usb_probe_event(const usb_host_client_event_msg_t* m, void*) {
  if (m->event == USB_HOST_CLIENT_EVENT_NEW_DEV)
    Serial.printf("[nano] usb: PROBE NEW_DEV addr=%u\n", (unsigned)m->new_dev.address);
  else if (m->event == USB_HOST_CLIENT_EVENT_DEV_GONE)
    Serial.println("[nano] usb: PROBE DEV_GONE");
}

static void usb_probe_task(void*) {
  // Let usb_host_install(), the lib event task and hid_host_install() settle.
  vTaskDelay(pdMS_TO_TICKS(2000));
  usb_host_client_config_t cc = {};
  cc.is_synchronous = false;
  cc.max_num_event_msg = 8;
  cc.async.client_event_callback = usb_probe_event;
  usb_host_client_handle_t cli = nullptr;
  esp_err_t r = ESP_FAIL;
  for (int retry = 0; retry < 5 && r != ESP_OK; ++retry) {
    r = usb_host_client_register(&cc, &cli);
    if (r != ESP_OK) vTaskDelay(pdMS_TO_TICKS(500));
  }
  Serial.printf("[nano] usb: probe client_register=%d\n", (int)r);
  if (r != ESP_OK) { vTaskDelete(nullptr); return; }

  int last_n = -1;
  int stat_div = 0;
  for (;;) {
    usb_host_client_handle_events(cli, pdMS_TO_TICKS(200));
    uint8_t addrs[16] = {};
    int n = 0;
    esp_err_t a = usb_host_device_addr_list_fill(16, addrs, &n);
    if (n != last_n || a != ESP_OK) {
      Serial.printf("[nano] usb: bus devices=%d (err=%d) [", n, (int)a);
      for (int i = 0; i < n; ++i) Serial.printf("%u ", addrs[i]);
      Serial.println("]");
      last_n = n;
    }
    if (++stat_div >= 3) {   // every ~6s: is input data actually flowing?
      stat_div = 0;
      Serial.printf("[nano] usb: stats kbd=%u mouse=%u reports=%u mouse_reports=%u\n",
                    (unsigned)g_ustats.keyboards, (unsigned)g_ustats.mice,
                    (unsigned)g_ustats.reports, (unsigned)g_ustats.mouse_reports);
    }
    vTaskDelay(pdMS_TO_TICKS(2000));
  }
}

static void usb_lib_task(void*) {
  // EXACT copy of the verified BSP bsp_usb_host_start(): ONLY these three
  // fields. The BSP has NO root_port_unpowered, NO manual root-port power-on,
  // NO extra delay -- usb_host_install() powers the root ports itself.
  usb_host_config_t hc = {};
  hc.skip_phy_setup = false;
  hc.intr_flags = ESP_INTR_FLAG_LEVEL1;
  hc.peripheral_map = BIT(0) | BIT(1);   // P4 has HS + FS OTG; enable both
  esp_err_t e = usb_host_install(&hc);
  Serial.printf("[nano] usb_host_install: %d (peripheral_map=0x%x)\n", (int)e, hc.peripheral_map);
  if (e != ESP_OK) {
    Serial.println("usb: host library failed to start");
    vTaskDelete(nullptr);
    return;
  }

  // Verified BSP (main.c): bsp_usb_host_start() creates the lib event task,
  // then usb_input_start() installs the HID driver. Same order here.
  xTaskCreatePinnedToCore(hid_install_task, "hid_inst", 4096, nullptr, 5, nullptr, 0);
  xTaskCreatePinnedToCore(usb_probe_task, "usb_probe", 4096, nullptr, 4, nullptr, 0);
  for (;;) {
    uint32_t flags = 0;
    usb_host_lib_handle_events(portMAX_DELAY, &flags);
    if (flags) {
      Serial.printf("[nano] usb: lib event flags=0x%x\n", (unsigned)flags);
      // Required by the USB Host Library's startup sequence (verified BSP does
      // exactly this): with no clients yet, all devices must be freed.
      if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) usb_host_device_free_all();
    }
  }
}

static void usb_kbd_setup() {
  g_usb_q = xQueueCreate(32, sizeof(UsbReport));
  // Nano has fixed USB-A 5 V (no IO expander); nothing to enable here.
  // Priority 10 matches the verified BSP's usb_lib task.
  xTaskCreatePinnedToCore(usb_lib_task, "usb_host", 4096, nullptr, 10, nullptr, 0);
}

// ---- the display task's side --------------------------------------------------------------------------------

// Linux key codes (ps2_put_keycode's) of the HID usage codes past keyboard.h's table: the keypad, the extra key of
// ISO keyboards and the menu key (0x53-0x65), and the modifier bits (0xE0-0xE7 as bits 0-7).
static const uint8_t USB_HID_TO_LINUX_HI[0x66 - 0x53] = {
  69, 98, 55, 74, 78, 96, 79, 80, 81, 75, 76, 77, 71, 72, 73, 82, 83, 86, 127,
};
static const uint8_t USB_MOD_TO_LINUX[8] = {29, 42, 56, 125, 97, 54, 100, 126};   // L Ctrl Shift Alt GUI, R ...

static int usb_linux_code(uint8_t hid) {
  if (hid < sizeof(HID_TO_LINUX)) return HID_TO_LINUX[hid];
  if (hid < 0x66) return USB_HID_TO_LINUX_HI[hid - 0x53];
  return 0;
}

static uint8_t g_usb_held[USB_KBD_MAX][8];   // the last report of each keyboard, as the PC knows it

static bool usb_has(const uint8_t* r, uint8_t code) {
  for (int i = 2; i < 8; ++i)
    if (r[i] == code) return true;
  return false;
}

// The PC lets go of everything held on USB keyboards (the settings panel opens).
static void usb_kbd_release_all() {
  for (auto& held : g_usb_held) {
    for (int b = 0; b < 8; ++b)
      if (held[0] & (1 << b)) pc_key(false, USB_MOD_TO_LINUX[b]);
    for (int i = 2; i < 8; ++i)
      if (held[i] > 3) pc_key(false, usb_linux_code(held[i]));
    memset(held, 0, 8);
  }
}

static void usb_kbd_poll() {
  if (!g_usb_q) return;
  UsbReport rep;
  while (xQueueReceive(g_usb_q, &rep, 0) == pdTRUE) {
    uint8_t* held = g_usb_held[rep.slot];
    const uint8_t* r = rep.r;
    if (r[2] == 1) continue;   // ErrorRollOver: too many keys at once, nothing to go by
    ++g_kbd.keys;
    // The panel's keys, for keyboards without a Scroll Lock (mini keyboards) and
    // screens without touch (the NANO): Scroll Lock, Esc (to close), or Ctrl+Alt+P.
    const bool tog = (usb_has(r, HID_SCROLL_LOCK) && !usb_has(held, HID_SCROLL_LOCK))
                  || (g_panel_open && usb_has(r, 0x29) && !usb_has(held, 0x29))
                  || ((r[0] & 0x11) && (r[0] & 0x44) && usb_has(r, 0x13) && !usb_has(held, 0x13));
    if (tog) {   // the settings panel
      usb_kbd_release_all();
      memcpy(held, r, 8);
      panel_toggle();
      continue;
    }
    if (g_panel_open) {   // typing into the panel: new keys only
      for (int i = 2; i < 8; ++i)
        if (r[i] > 3 && !usb_has(held, r[i])) kbd_type_in_panel({r[i], (uint8_t)(r[0] & 0x22 ? KMOD_SHIFT : 0)});
      memcpy(held, r, 8);
      continue;
    }
    for (int b = 0; b < 8; ++b)   // modifiers first: Shift goes down before the key it shifts
      if ((r[0] ^ held[0]) & (1 << b)) pc_key(r[0] & (1 << b), USB_MOD_TO_LINUX[b]);
    for (int i = 2; i < 8; ++i)
      if (held[i] > 3 && !usb_has(r, held[i])) pc_key(false, usb_linux_code(held[i]));
    for (int i = 2; i < 8; ++i)
      if (r[i] > 3 && r[i] != HID_SCROLL_LOCK && !usb_has(held, r[i])) pc_key(true, usb_linux_code(r[i]));
    memcpy(held, r, 8);
  }
}
