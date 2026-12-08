#include "ui.h"
#include "usb_input.h"
#include "plc.h"

#include <dirent.h>
#include <strings.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "lvgl.h"
#include "esp_log.h"

static const char *TAG = "ui";

#define PHOTO_DIR "/sdcard/photos"
#define MAX_PHOTOS 64
#define NAME_LEN  128

static lv_obj_t *s_album_list;

/* forward declarations (definitions live below) */
static void load_screen(lv_obj_t *scr);
static lv_obj_t *make_button(lv_obj_t *parent, const char *text, lv_event_cb_t cb, void *user_data);
static void viewer_back_cb(lv_event_t *e);
static lv_group_t *s_group;

/* ---------------- PLC screen ---------------- */

static lv_obj_t *s_plc_screen;
static lv_obj_t *s_plc_status;
static lv_obj_t *s_plc_leds_i[8];
static lv_obj_t *s_plc_leds_q[8];
static lv_obj_t *s_plc_vw0, *s_plc_vw2, *s_plc_sp, *s_plc_cycles;
static lv_obj_t *s_plc_hb;

static void plc_open_cb(lv_event_t *e)
{
    (void)e;
    ESP_LOGI("ui", "PLC open pressed");
    load_screen(s_plc_screen);
}

static void plc_start_cb(lv_event_t *e) { (void)e; ESP_LOGI("ui", "START pressed"); plc_cmd_start(); }
static void plc_stop_cb(lv_event_t *e)  { (void)e; ESP_LOGI("ui", "STOP pressed"); plc_cmd_stop(); }
static void plc_sp_m10_cb(lv_event_t *e){ (void)e; ESP_LOGI("ui", "-10 pressed"); plc_cmd_setpoint_delta(-10); }
static void plc_sp_m1_cb(lv_event_t *e) { (void)e; ESP_LOGI("ui", "-1 pressed"); plc_cmd_setpoint_delta(-1); }
static void plc_sp_p1_cb(lv_event_t *e) { (void)e; ESP_LOGI("ui", "+1 pressed"); plc_cmd_setpoint_delta(1); }
static void plc_sp_p10_cb(lv_event_t *e){ (void)e; ESP_LOGI("ui", "+10 pressed"); plc_cmd_setpoint_delta(10); }

static lv_obj_t *led_row(lv_obj_t *parent, const char *title, lv_obj_t *leds[8])
{
    lv_obj_t *cont = lv_obj_create(parent);
    lv_obj_set_size(cont, 720, 130);
    lv_obj_set_flex_flow(cont, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(cont, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_SPACE_BETWEEN);

    lv_obj_t *lbl = lv_label_create(cont);
    lv_label_set_text(lbl, title);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_24, 0);

    for (int i = 0; i < 8; i++) {
        lv_obj_t *col = lv_obj_create(cont);
        lv_obj_set_size(col, 60, 90);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t *led = lv_obj_create(col);
        lv_obj_set_size(led, 34, 34);
        lv_obj_set_style_radius(led, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(led, lv_color_hex(0x303030), 0);
        lv_obj_set_style_border_width(led, 2, 0);
        leds[i] = led;
        lv_obj_t *num = lv_label_create(col);
        lv_label_set_text_fmt(num, "%d", i);
    }
    return cont;
}

static void build_plc(void)
{
    s_plc_screen = lv_obj_create(NULL);

    s_plc_status = lv_label_create(s_plc_screen);
    lv_obj_set_style_text_font(s_plc_status, &lv_font_montserrat_24, 0);
    lv_label_set_text(s_plc_status, "S7: connecting...");
    lv_obj_align(s_plc_status, LV_ALIGN_TOP_MID, 0, 15);

    lv_obj_t *back = make_button(s_plc_screen, "Back", viewer_back_cb, NULL);
    lv_obj_align(back, LV_ALIGN_TOP_RIGHT, -20, 5);
    lv_group_add_obj(s_group, back);

    lv_obj_t *row_i = led_row(s_plc_screen, "I0", s_plc_leds_i);
    lv_obj_align(row_i, LV_ALIGN_TOP_LEFT, 20, 70);

    lv_obj_t *row_q = led_row(s_plc_screen, "Q0", s_plc_leds_q);
    lv_obj_align(row_q, LV_ALIGN_TOP_LEFT, 20, 215);

    /* values */
    s_plc_vw0 = lv_label_create(s_plc_screen);
    lv_obj_set_style_text_font(s_plc_vw0, &lv_font_montserrat_32, 0);
    lv_label_set_text(s_plc_vw0, "VW0: -");
    lv_obj_align(s_plc_vw0, LV_ALIGN_TOP_LEFT, 30, 380);

    s_plc_vw2 = lv_label_create(s_plc_screen);
    lv_obj_set_style_text_font(s_plc_vw2, &lv_font_montserrat_32, 0);
    lv_label_set_text(s_plc_vw2, "VW2: -");
    lv_obj_align(s_plc_vw2, LV_ALIGN_TOP_RIGHT, -30, 380);

    /* setpoint */
    s_plc_sp = lv_label_create(s_plc_screen);
    lv_obj_set_style_text_font(s_plc_sp, &lv_font_montserrat_32, 0);
    lv_label_set_text(s_plc_sp, "SP VW10: -");
    lv_obj_align(s_plc_sp, LV_ALIGN_TOP_MID, 0, 470);

    lv_obj_t *sp_m10 = make_button(s_plc_screen, "-10", plc_sp_m10_cb, NULL);
    lv_obj_set_size(sp_m10, 170, 110);
    lv_obj_align(sp_m10, LV_ALIGN_TOP_LEFT, 20, 540);
    lv_group_add_obj(s_group, sp_m10);
    lv_obj_t *sp_m1 = make_button(s_plc_screen, "-1", plc_sp_m1_cb, NULL);
    lv_obj_set_size(sp_m1, 170, 110);
    lv_obj_align(sp_m1, LV_ALIGN_TOP_LEFT, 210, 540);
    lv_group_add_obj(s_group, sp_m1);
    lv_obj_t *sp_p1 = make_button(s_plc_screen, "+1", plc_sp_p1_cb, NULL);
    lv_obj_set_size(sp_p1, 170, 110);
    lv_obj_align(sp_p1, LV_ALIGN_TOP_LEFT, 420, 540);
    lv_group_add_obj(s_group, sp_p1);
    lv_obj_t *sp_p10 = make_button(s_plc_screen, "+10", plc_sp_p10_cb, NULL);
    lv_obj_set_size(sp_p10, 170, 110);
    lv_obj_align(sp_p10, LV_ALIGN_TOP_LEFT, 610, 540);
    lv_group_add_obj(s_group, sp_p10);

    /* start / stop */
    lv_obj_t *start_btn = make_button(s_plc_screen, "START", plc_start_cb, NULL);
    lv_obj_set_size(start_btn, 280, 110);
    lv_obj_set_style_bg_color(start_btn, lv_color_hex(0x1B8A3A), 0);
    lv_obj_align(start_btn, LV_ALIGN_BOTTOM_LEFT, 60, -60);
    lv_group_add_obj(s_group, start_btn);

    lv_obj_t *stop_btn = make_button(s_plc_screen, "STOP", plc_stop_cb, NULL);
    lv_obj_set_size(stop_btn, 280, 110);
    lv_obj_set_style_bg_color(stop_btn, lv_color_hex(0xB3261E), 0);
    lv_obj_align(stop_btn, LV_ALIGN_BOTTOM_RIGHT, -60, -60);
    lv_group_add_obj(s_group, stop_btn);

    /* heartbeat + cycles */
    s_plc_hb = lv_obj_create(s_plc_screen);
    lv_obj_set_size(s_plc_hb, 22, 22);
    lv_obj_set_style_radius(s_plc_hb, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_plc_hb, lv_color_hex(0x303030), 0);
    lv_obj_align(s_plc_hb, LV_ALIGN_BOTTOM_LEFT, 60, -190);

    s_plc_cycles = lv_label_create(s_plc_screen);
    lv_label_set_text(s_plc_cycles, "cycles: 0");
    lv_obj_align(s_plc_cycles, LV_ALIGN_BOTTOM_LEFT, 95, -186);
}

static void plc_refresh_cb(lv_timer_t *t)
{
    (void)t;
    plc_state_t st = plc_get_state();

    lv_label_set_text(s_plc_status, st.connected ? "S7: connected" : "S7: disconnected");
    lv_obj_set_style_text_color(s_plc_status,
                                st.connected ? lv_color_hex(0x1B8A3A) : lv_color_hex(0xB3261E), 0);

    if (!st.connected) {
        return;
    }

    for (int i = 0; i < 8; i++) {
        lv_obj_set_style_bg_color(s_plc_leds_i[i],
                                  (st.ib0 >> i) & 1 ? lv_color_hex(0x30C030) : lv_color_hex(0x303030), 0);
        lv_obj_set_style_bg_color(s_plc_leds_q[i],
                                  (st.qb0 >> i) & 1 ? lv_color_hex(0xF0A000) : lv_color_hex(0x303030), 0);
    }

    lv_label_set_text_fmt(s_plc_vw0, "VW0: %d", st.vw0);
    lv_label_set_text_fmt(s_plc_vw2, "VW2: %d", st.vw2);
    lv_label_set_text_fmt(s_plc_sp, "SP VW10: %d", st.vw10);
    lv_label_set_text_fmt(s_plc_cycles, "cycles: %u  hb:%d", (unsigned)st.cycles, st.hb_state);
    lv_obj_set_style_bg_color(s_plc_hb,
                              st.hb_state ? lv_color_hex(0x30A0F0) : lv_color_hex(0x303030), 0);
}


/* ---------------- input devices ---------------- */

#if 0 /* mouse/keyboard indevs disabled on NANO (touch build) */
static lv_indev_t *s_pointer_indev;
static lv_obj_t *s_cursor;

static void pointer_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    int32_t x, y;
    bool left;
    usb_input_mouse_get(&x, &y, &left);

    data->point.x = (lv_coord_t)x;
    data->point.y = (lv_coord_t)y;
    data->state = left ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;

    if (s_cursor) {
        lv_obj_set_pos(s_cursor, x - 9, y - 9);
    }
}

/* keypad indev: LVGL expects ONE key per read call; we buffer the rest
 * by draining into lv_indev_wait_release-free simple approach: keep a
 * small local FIFO refilled from usb_input. */
#define KEY_FIFO 32
static uint32_t s_key_fifo[KEY_FIFO];
static int s_key_head = 0, s_key_tail = 0;

static void keypad_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    /* pull newly arrived keys into the local fifo */
    uint32_t k;
    while (usb_input_key_get(&k)) {
        int next = (s_key_head + 1) % KEY_FIFO;
        if (next != s_key_tail) {
            s_key_fifo[s_key_head] = k;
            s_key_head = next;
        }
    }
    if (s_key_tail == s_key_head) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }
    uint32_t key = s_key_fifo[s_key_tail];
    s_key_tail = (s_key_tail + 1) % KEY_FIFO;

    if (key & 0x10000) {
        data->key = (uint32_t)(key & 0xFF);   /* LV_KEY_LEFT/RIGHT/UP/DOWN raw values */
    } else {
        data->key = key;                      /* ASCII, LVGL maps '\n'/'\b' itself */
    }
    data->state = LV_INDEV_STATE_PRESSED;
}

#endif

/* ---------------- screens ---------------- */

static lv_obj_t *s_home_screen;
static lv_obj_t *s_album_screen;
static lv_obj_t *s_viewer_screen;
static lv_group_t *s_group;

static char s_photo_files[MAX_PHOTOS][NAME_LEN];
static int s_photo_count;
static int s_photo_index;
static lv_obj_t *s_viewer_img;
static lv_obj_t *s_status_label;

static void load_screen(lv_obj_t *scr)
{
    lv_scr_load_anim(scr, LV_SCR_LOAD_ANIM_FADE_IN, 200, 0, false);
}

static int scan_photos(void)
{
    s_photo_count = 0;
    DIR *dir = opendir(PHOTO_DIR);
    if (!dir) {
        return -1;
    }
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL && s_photo_count < MAX_PHOTOS) {
        const char *ext = strrchr(ent->d_name, '.');
        if (ext && (strcasecmp(ext, ".png") == 0)) {
            snprintf(s_photo_files[s_photo_count], NAME_LEN, "%.120s", ent->d_name);
            s_photo_count++;
        }
    }
    closedir(dir);
    return s_photo_count;
}

static void show_photo(int index)
{
    if (s_photo_count == 0) {
        return;
    }
    if (index < 0) index = s_photo_count - 1;
    if (index >= s_photo_count) index = 0;
    s_photo_index = index;

    char path[256];
    snprintf(path, sizeof(path), "S:" PHOTO_DIR "/%.180s", s_photo_files[index]);
    ESP_LOGI(TAG, "show %s", path);
    lv_image_set_src(s_viewer_img, path);
}

static void photo_button_cb(lv_event_t *ev)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(ev);
    show_photo(idx);
    load_screen(s_viewer_screen);
}

static void btn_album_event(lv_event_t *e)
{
    (void)e;
    int n = scan_photos();
    if (n <= 0) {
        lv_label_set_text(s_status_label,
            "No PNG photos in /sdcard/photos\n(put photos on the TF card, see README)");
        return;
    }
    /* rebuild album list */
    lv_obj_clean(s_album_list);
    for (int i = 0; i < n; i++) {
        lv_obj_t *btn = lv_button_create(s_album_list);
        lv_obj_set_size(btn, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_add_event_cb(btn, photo_button_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *label = lv_label_create(btn);
        lv_label_set_text(label, s_photo_files[i]);
        lv_group_add_obj(s_group, btn);
    }
    load_screen(s_album_screen);
}

static void viewer_prev_cb(lv_event_t *e) { (void)e; show_photo(s_photo_index - 1); }
static void viewer_next_cb(lv_event_t *e) { (void)e; show_photo(s_photo_index + 1); }
static void viewer_back_cb(lv_event_t *e) { (void)e; load_screen(s_home_screen); }

/* ---------------- build ---------------- */

static lv_obj_t *make_button(lv_obj_t *parent, const char *text, lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, 260, 90);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_PRESSED, user_data);
    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    return btn;
}

static void ta_focus_cb(lv_event_t *e)
{
    /* explicit focus: click-to-focus is unreliable on the textarea body */
    lv_group_focus_obj(lv_event_get_target(e));
}

static void build_home(void)
{
    s_home_screen = lv_obj_create(NULL);

    lv_obj_t *title = lv_label_create(s_home_screen);
    lv_label_set_text(title, "P4 Desktop");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_32, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 30);

    s_status_label = lv_label_create(s_home_screen);
    lv_label_set_text(s_status_label, "mouse / keyboard: waiting...");
    lv_obj_align(s_status_label, LV_ALIGN_TOP_MID, 0, 90);

    lv_obj_t *album_btn = make_button(s_home_screen, "Photos", btn_album_event, NULL);
    lv_obj_set_size(album_btn, 320, 140);
    lv_obj_align(album_btn, LV_ALIGN_CENTER, -190, 0);
    lv_group_add_obj(s_group, album_btn);

    lv_obj_t *plc_btn = make_button(s_home_screen, "PLC", plc_open_cb, NULL);
    lv_obj_set_size(plc_btn, 320, 140);
    lv_obj_align(plc_btn, LV_ALIGN_CENTER, 190, 0);
    lv_group_add_obj(s_group, plc_btn);

    /* keyboard live test box */
    lv_obj_t *ta = lv_textarea_create(s_home_screen);
    lv_obj_set_size(ta, 680, 90);
    lv_obj_align(ta, LV_ALIGN_BOTTOM_MID, 0, -40);
    lv_textarea_set_placeholder_text(ta, "Tap here and type on the USB keyboard");
    lv_obj_add_event_cb(ta, ta_focus_cb, LV_EVENT_PRESSED, NULL);
    lv_group_add_obj(s_group, ta);
}

static void build_album(void)
{
    s_album_screen = lv_obj_create(NULL);

    lv_obj_t *title = lv_label_create(s_album_screen);
    lv_label_set_text(title, "Photos");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 20, 15);

    lv_obj_t *back = make_button(s_album_screen, "Back", viewer_back_cb, NULL);
    lv_obj_align(back, LV_ALIGN_TOP_RIGHT, -20, 10);
    lv_group_add_obj(s_group, back);

    s_album_list = lv_obj_create(s_album_screen);
    lv_obj_set_size(s_album_list, 680, 900);
    lv_obj_align(s_album_list, LV_ALIGN_CENTER, 0, 20);
    lv_obj_set_flex_flow(s_album_list, LV_FLEX_FLOW_COLUMN);
}

static void build_viewer(void)
{
    s_viewer_screen = lv_obj_create(NULL);

    s_viewer_img = lv_image_create(s_viewer_screen);
    lv_obj_center(s_viewer_img);

    lv_obj_t *prev = make_button(s_viewer_screen, "< Prev", viewer_prev_cb, NULL);
    lv_obj_align(prev, LV_ALIGN_BOTTOM_LEFT, 30, -20);
    lv_group_add_obj(s_group, prev);

    lv_obj_t *next = make_button(s_viewer_screen, "Next >", viewer_next_cb, NULL);
    lv_obj_align(next, LV_ALIGN_BOTTOM_RIGHT, -30, -20);
    lv_group_add_obj(s_group, next);

    lv_obj_t *back = make_button(s_viewer_screen, "Back", viewer_back_cb, NULL);
    lv_obj_align(back, LV_ALIGN_TOP_RIGHT, -20, 10);
    lv_group_add_obj(s_group, back);
}

void ui_init(void)
{
    /* NANO build: the BSP registers the GT911 touch indev on its own;
     * USB mouse/keyboard indevs are disabled (no receiver on this board).
     * s_group stays for focus styling. */
    s_group = lv_group_create();
    lv_group_set_default(s_group);

    build_home();
    build_album();
    build_viewer();
    build_plc();
    lv_scr_load(s_home_screen);

    lv_timer_create(plc_refresh_cb, 200, NULL);
}
