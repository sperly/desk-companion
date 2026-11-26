/*
 * Screen assembly: pages of widget cards, page dots and the status strip.
 */

#include <stdio.h>
#include <string.h>

#include "ui_icons.h"
#include "ui_internal.h"

#define SCREEN_W   1920
#define SCREEN_H   480
#define MARGIN     20
#define GAP        20
#define STRIP_H    62
#define PAGE_W     (SCREEN_W - 2 * MARGIN)
#define PAGE_H     (SCREEN_H - MARGIN - STRIP_H)
#define MAX_PAGES  6

/* Which widgets sit on which page. Becomes a setting later (requirement U-2). */
static const int8_t PAGE_LAYOUT[][4] = {
    { 0, 1, 2, -1 },        /* clock, weather, mail */
    { 3, 4, -1, -1 },       /* spotify, news */
};
#define PAGE_COUNT ((int)(sizeof(PAGE_LAYOUT) / sizeof(PAGE_LAYOUT[0])))

static lv_obj_t *s_screen;
static lv_obj_t *s_page[MAX_PAGES];
static lv_obj_t *s_dots[MAX_PAGES];
static lv_obj_t *s_wifi_icon, *s_wifi_text;
static int s_current;

static void build_page(int idx)
{
    lv_obj_t *p = lv_obj_create(s_screen);
    lv_obj_remove_style_all(p);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(p, MARGIN, MARGIN);
    lv_obj_set_size(p, PAGE_W, PAGE_H);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(p, GAP, 0);
    for (int i = 0; i < 4 && PAGE_LAYOUT[idx][i] >= 0; i++) {
        const ui_widget_def_t *def = &UI_WIDGETS[PAGE_LAYOUT[idx][i]];
        lv_obj_t *card = def->create(p);
        lv_obj_set_width(card, 0);
        lv_obj_set_flex_grow(card, def->weight);
    }
    s_page[idx] = p;
}

static void build_strip(void)
{
    lv_obj_t *strip = lv_obj_create(s_screen);
    lv_obj_remove_style_all(strip);
    lv_obj_remove_flag(strip, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(strip, 0, SCREEN_H - STRIP_H);
    lv_obj_set_size(strip, SCREEN_W, STRIP_H);

    /* Wi-Fi state, left */
    lv_obj_t *wifi = lv_obj_create(strip);
    lv_obj_remove_style_all(wifi);
    lv_obj_remove_flag(wifi, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(wifi, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(wifi, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(wifi, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(wifi, 10, 0);
    lv_obj_align(wifi, LV_ALIGN_LEFT_MID, MARGIN + 8, -4);
    s_wifi_icon = ui_icon(wifi, &g_st.icon_muted_s, false, IC_WIFI_OFF);
    s_wifi_text = ui_label(wifi, &g_st.small_muted, "");

    /* Page dots, centre */
    lv_obj_t *dots = lv_obj_create(strip);
    lv_obj_remove_style_all(dots);
    lv_obj_remove_flag(dots, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(dots, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(dots, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dots, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(dots, 14, 0);
    lv_obj_align(dots, LV_ALIGN_CENTER, 0, -4);
    for (int i = 0; i < PAGE_COUNT; i++) {
        s_dots[i] = lv_obj_create(dots);
        lv_obj_remove_style_all(s_dots[i]);
        lv_obj_remove_flag(s_dots[i], LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(s_dots[i], 14, 14);
        lv_obj_add_style(s_dots[i], &g_st.dot, 0);
    }

    /* Settings, right */
    ui_settings_button_create(strip);
}

/* Swipe left/right changes the page. Not yet tested on the real touch panel (requirement U-3). */
static void gesture_cb(lv_event_t *e)
{
    (void)e;
    const lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_active());
    if (dir == LV_DIR_LEFT) {
        ui_show_page((s_current + 1) % PAGE_COUNT);
    } else if (dir == LV_DIR_RIGHT) {
        ui_show_page((s_current + PAGE_COUNT - 1) % PAGE_COUNT);
    }
}

static void clock_timer_cb(lv_timer_t *t)
{
    (void)t;
    ui_clock_tick();
    ui_spotify_tick();
}

void ui_init(int theme)
{
    ui_theme_init(theme);

    s_screen = lv_screen_active();
    lv_obj_remove_style_all(s_screen);
    lv_obj_remove_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_style(s_screen, &g_st.screen, 0);
    lv_obj_add_flag(s_screen, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_screen, gesture_cb, LV_EVENT_GESTURE, NULL);

    for (int i = 0; i < PAGE_COUNT; i++) {
        build_page(i);
    }
    build_strip();
    ui_settings_init(s_screen);     /* above the pages and the strip */

    ui_clock_tick();
    ui_update_weather(NULL);
    ui_update_news(NULL);
    mail_data_t none = { 0 };
    ui_update_mail(&none);
    ui_update_spotify(NULL);
    ui_update_status(false, NULL);

    ui_show_page(0);
    lv_timer_create(clock_timer_cb, 1000, NULL);
}

int ui_page_count(void) { return PAGE_COUNT; }
int ui_current_page(void) { return s_current; }

void ui_show_page(int idx)
{
    if (idx < 0 || idx >= PAGE_COUNT) {
        return;
    }
    s_current = idx;
    for (int i = 0; i < PAGE_COUNT; i++) {
        if (i == idx) {
            lv_obj_remove_flag(s_page[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_page[i], LV_OBJ_FLAG_HIDDEN);
        }
        lv_obj_remove_style(s_dots[i], NULL, 0);
        lv_obj_add_style(s_dots[i], i == idx ? &g_st.dot_on : &g_st.dot, 0);
        lv_obj_set_size(s_dots[i], i == idx ? 40 : 14, 14);
    }
}

void ui_set_theme(int idx)
{
    ui_theme_apply(idx);
    ui_show_page(s_current);            /* dots use style references that must be re-applied */
    ui_settings_refresh();
}

void ui_update_status(bool wifi_connected, const char *ssid)
{
    if (!s_wifi_icon) {
        return;
    }
    ui_icon_set(s_wifi_icon, wifi_connected ? IC_WIFI : IC_WIFI_OFF);
    lv_label_set_text(s_wifi_text, wifi_connected ? (ssid ? ssid : "") : "No network");
}
