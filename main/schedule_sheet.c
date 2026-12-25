/*
 * Settings > Schedule: when the screen stays lit, as two sliders in quarter hours
 * (display.on_from and display.on_until). The rest of the day it goes dark two minutes
 * after the last touch (backlight.c). A slider shows its time while it moves and saves it
 * when let go. Shared by the firmware and the PC simulator.
 */

#include <stdint.h>
#include <stdio.h>

#include "schedule_sheet.h"

#include <stdbool.h>

#include "core_settings.h"
#include "settings.h"
#include "ui_widget.h"

#define QUARTERS    (CORE_DAY_MIN / 15)     /* slider steps: 00:00 to 24:00 */
#define LEFT_W      1160
#define SLIDER_W    900
#define SLIDER_H    30
#define RIGHT_X     (UI_SHEET_MARGIN + LEFT_W + 80)
#define RIGHT_W     (1920 - RIGHT_X - UI_SHEET_MARGIN)

static void sheet_open(void);

static void hhmm(int minutes, char *out, size_t n)
{
    snprintf(out, n, "%02d:%02d", minutes / 60, minutes % 60);
}

/* "07:00 - 22:00", or "All day". */
static void hours_text(const core_cfg_t *c, char *out, size_t n)
{
    if (core_schedule_always(c)) {
        snprintf(out, n, "All day");
        return;
    }
    char a[8], b[8];
    hhmm(c->on_from, a, sizeof(a));
    hhmm(c->on_until, b, sizeof(b));
    snprintf(out, n, "%s - %s", a, b);
}

/* ========================================================= Settings card == */

static bool page_summary(char *value, size_t n)
{
    core_cfg_t c;
    core_settings(&c);
    hours_text(&c, value, n);
    return true;
}

static void page_status(char *out, size_t n)
{
    core_cfg_t c;
    core_settings(&c);
    snprintf(out, n, core_schedule_always(&c) ? "Screen always lit" : "Wakes on touch outside");
}

static const ui_settings_page_t s_page = {
    .title = "SCHEDULE",
    .summary = page_summary,
    .status = page_status,
    .button = "Change",
    .open = sheet_open,
    .order = 5,                         /* first, next to Brightness */
};

/* Not a constructor like the other cards': nothing else in main's library refers to this
 * file, so the firmware's linker would leave it out, and the card with it. */
void schedule_sheet_register(void)
{
    static bool done;
    if (!done) {
        done = true;
        ui_settings_page_add("schedule", &s_page);
    }
}

/* ================================================================= Sheet == */

static lv_obj_t *s_sheet, *s_hours, *s_slider[2], *s_value[2];
static const char *const KEYS[2] = { "display.on_from", "display.on_until" };

/* The sheet as the sliders stand (while one moves, before it is saved). */
static void show(void)
{
    core_cfg_t c;
    core_settings(&c);
    c.on_from = (uint16_t)(lv_slider_get_value(s_slider[0]) * 15);
    c.on_until = (uint16_t)(lv_slider_get_value(s_slider[1]) * 15);
    char t[24];
    hours_text(&c, t, sizeof(t));
    lv_label_set_text(s_hours, t);
    for (int i = 0; i < 2; i++) {
        hhmm((int)lv_slider_get_value(s_slider[i]) * 15, t, sizeof(t));
        lv_label_set_text(s_value[i], t);
    }
}

static void load(void)
{
    core_cfg_t c;
    core_settings(&c);
    lv_slider_set_value(s_slider[0], c.on_from / 15, LV_ANIM_OFF);
    lv_slider_set_value(s_slider[1], c.on_until / 15, LV_ANIM_OFF);
    show();
}

static void slider_cb(lv_event_t *e)
{
    const int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) {
        show();
        return;
    }
    char v[8];
    snprintf(v, sizeof(v), "%d", (int)lv_slider_get_value(s_slider[i]) * 15);
    settings_set_value(KEYS[i], v);
    load();
}

static void slider_row(int i, const char *caption, int32_t y)
{
    const int32_t m = UI_SHEET_MARGIN;
    lv_obj_t *h = ui_label(s_sheet, &g_st.heading, caption);
    lv_obj_set_pos(h, m, y);

    lv_obj_t *s = lv_slider_create(s_sheet);
    lv_obj_remove_style_all(s);
    lv_obj_set_pos(s, m + SLIDER_H / 2 + 12, y + 52);    /* the knob reaches past the ends */
    lv_obj_set_size(s, SLIDER_W, SLIDER_H);
    lv_slider_set_range(s, 0, QUARTERS);
    lv_obj_add_style(s, &g_st.bar_bg, LV_PART_MAIN);
    lv_obj_add_style(s, &g_st.bar_ind, LV_PART_INDICATOR);
    lv_obj_add_style(s, &g_st.btn_primary, LV_PART_KNOB);
    lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(s, 12, LV_PART_KNOB);
    lv_obj_set_ext_click_area(s, 20);
    lv_obj_add_event_cb(s, slider_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)i);
    lv_obj_add_event_cb(s, slider_cb, LV_EVENT_RELEASED, (void *)(intptr_t)i);
    s_slider[i] = s;

    s_value[i] = ui_label(s_sheet, &g_st.title_big, "");
    lv_obj_set_pos(s_value[i], m + SLIDER_W + 56, y + 30);
}

static void build_sheet(void)
{
    const int32_t m = UI_SHEET_MARGIN;
    s_sheet = ui_sheet_create("SCHEDULE");

    lv_obj_t *h = ui_label(s_sheet, &g_st.small_muted, "The screen stays lit");
    lv_obj_set_pos(h, RIGHT_X, 40);
    s_hours = ui_label(s_sheet, &g_st.title_big, "");
    lv_obj_set_pos(s_hours, RIGHT_X, 72);

    slider_row(0, "LIT FROM", 120);
    slider_row(1, "LIT UNTIL", 270);

    lv_obj_t *note = ui_label(s_sheet, &g_st.text_muted,
                              "The rest of the day the screen goes dark 2 minutes after the last touch. "
                              "Touch it to light it again; that touch does nothing else.\n\n"
                              "Set both to the same time to keep it lit all day. Until the clock is set "
                              "from the internet the screen stays lit.");
    lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(note, RIGHT_X, 168);
    lv_obj_set_width(note, RIGHT_W);
    (void)m;
}

static void sheet_open(void)
{
    if (!s_sheet) {
        build_sheet();
    }
    load();
    ui_sheet_open(s_sheet);
}
