/*
 * Stopwatch widget: start, stop, lap and reset on the card, hundredths while running,
 * and the latest laps with their split times. Runs on LVGL's millisecond tick, so it
 * keeps counting while another page is shown.
 */

#include <stdio.h>
#include <string.h>

#include "ui_widget.h"

#define LAPS_SHOWN 3
#define LAPS_MAX   99
#define FRAME_MS   40

typedef struct {
    bool     running;
    uint32_t base_ms;           /* time accumulated before the current run */
    uint32_t started;           /* lv_tick_get() when the current run began */
    uint32_t lap_end[LAPS_MAX]; /* elapsed time at each lap */
    int      laps;
} watch_t;

static watch_t s_w;
static lv_obj_t *s_time, *s_trail, *s_lap_rows[LAPS_SHOWN], *s_lap_no[LAPS_SHOWN], *s_lap_split[LAPS_SHOWN],
    *s_lap_total[LAPS_SHOWN];
static lv_obj_t *s_left, *s_left_label, *s_right, *s_right_label;
static lv_timer_t *s_timer;
static lv_style_t s_time_style;
static bool s_style_init;

static uint32_t elapsed(void)
{
    return s_w.base_ms + (s_w.running ? lv_tick_elaps(s_w.started) : 0);
}

/* "1:02.34", "12:03:04" past an hour. */
static void fmt(uint32_t ms, char *out, size_t n, bool hundredths)
{
    const uint32_t s = ms / 1000;
    if (s >= 3600) {
        snprintf(out, n, "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
    } else if (hundredths) {
        snprintf(out, n, "%u:%02u.%02u", (unsigned)(s / 60), (unsigned)(s % 60), (unsigned)(ms / 10 % 100));
    } else {
        snprintf(out, n, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
    }
}

static void style_update(void)
{
    const ui_theme_t *t = ui_theme_current();
    if (!s_style_init) {
        lv_style_init(&s_time_style);
        s_style_init = true;
    }
    /* The text fonts have tabular digits, so the number does not jitter while it runs. */
    lv_style_set_text_font(&s_time_style, ui_font(t->family, t->family == UI_SANS ? UI_LIGHT : UI_REGULAR, 84));
    lv_style_set_text_color(&s_time_style, lv_color_hex(t->text));
    lv_obj_report_style_change(&s_time_style);
}

static void show_time(void)
{
    char text[24];
    fmt(elapsed(), text, sizeof(text), true);
    lv_label_set_text(s_time, text);
}

static void show(void)
{
    if (!s_time) {
        return;
    }
    show_time();
    char text[48];
    for (int i = 0; i < LAPS_SHOWN; i++) {
        const int lap = s_w.laps - 1 - i;           /* newest first */
        ui_show(s_lap_rows[i], lap >= 0);
        if (lap < 0) {
            continue;
        }
        const uint32_t prev = lap > 0 ? s_w.lap_end[lap - 1] : 0;
        snprintf(text, sizeof(text), "Lap %d", lap + 1);
        lv_label_set_text(s_lap_no[i], text);
        fmt(s_w.lap_end[lap] - prev, text, sizeof(text), true);
        lv_label_set_text(s_lap_split[i], text);
        fmt(s_w.lap_end[lap], text, sizeof(text), true);
        lv_label_set_text(s_lap_total[i], text);
    }
    if (s_w.laps > LAPS_SHOWN) {
        snprintf(text, sizeof(text), "%d LAPS", s_w.laps);
    } else {
        text[0] = '\0';
    }
    lv_label_set_text(s_trail, text);

    /* Left: Lap while running, Reset when stopped with a time, dimmed at zero. */
    const bool zero = elapsed() == 0;
    lv_label_set_text(s_left_label, s_w.running ? "Lap" : "Reset");
    lv_obj_set_style_opa(s_left, !s_w.running && zero ? LV_OPA_40 : LV_OPA_COVER, 0);
    lv_label_set_text(s_right_label, s_w.running ? "Stop" : zero ? "Start" : "Resume");
}

static void frame_cb(lv_timer_t *t)
{
    (void)t;
    show_time();
}

static void set_running(bool on)
{
    if (on == s_w.running) {
        return;
    }
    if (on) {
        s_w.started = lv_tick_get();
        s_w.running = true;
        lv_timer_resume(s_timer);
    } else {
        s_w.base_ms = elapsed();
        s_w.running = false;
        lv_timer_pause(s_timer);
    }
}

static void right_cb(lv_event_t *e)
{
    (void)e;
    set_running(!s_w.running);
    show();
}

static void left_cb(lv_event_t *e)
{
    (void)e;
    if (s_w.running) {
        if (s_w.laps < LAPS_MAX) {
            s_w.lap_end[s_w.laps++] = elapsed();
        }
    } else {
        memset(&s_w, 0, sizeof(s_w));
    }
    show();
}

static lv_obj_t *stopwatch_create(lv_obj_t *parent)
{
    style_update();
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_style_pad_gap(card, 6, 0);
    s_trail = ui_card_header(card, IC_SCHEDULE, "STOPWATCH", NULL);

    s_time = ui_label(card, &s_time_style, "0:00.00");
    lv_obj_set_width(s_time, lv_pct(100));
    lv_obj_set_style_text_align(s_time, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *laps = ui_col(card);
    lv_obj_set_width(laps, lv_pct(100));
    lv_obj_set_flex_grow(laps, 1);
    lv_obj_set_style_pad_gap(laps, 2, 0);
    for (int i = 0; i < LAPS_SHOWN; i++) {
        lv_obj_t *r = ui_row(laps);
        s_lap_rows[i] = r;
        s_lap_no[i] = ui_label_fill(r, i ? &g_st.text_muted : &g_st.text, "");
        s_lap_split[i] = ui_label(r, i ? &g_st.text_muted : &g_st.text_strong, "");
        lv_obj_set_width(s_lap_split[i], 150);
        lv_obj_set_style_text_align(s_lap_split[i], LV_TEXT_ALIGN_RIGHT, 0);
        s_lap_total[i] = ui_label(r, &g_st.small_muted, "");
        lv_obj_set_width(s_lap_total[i], 150);
        lv_obj_set_style_text_align(s_lap_total[i], LV_TEXT_ALIGN_RIGHT, 0);
    }

    lv_obj_t *btns = ui_row(card);
    lv_obj_set_style_pad_gap(btns, 16, 0);
    s_left = ui_button(btns, 0, 64, &g_st.btn);
    lv_obj_set_flex_grow(s_left, 1);
    s_left_label = ui_label(s_left, &g_st.text_strong, "Reset");
    lv_obj_add_event_cb(s_left, left_cb, LV_EVENT_CLICKED, NULL);
    s_right = ui_button(btns, 0, 64, &g_st.btn_primary);
    lv_obj_set_flex_grow(s_right, 1);
    s_right_label = ui_label(s_right, &g_st.badge_text, "Start");
    lv_obj_add_event_cb(s_right, right_cb, LV_EVENT_CLICKED, NULL);

    if (!s_timer) {
        s_timer = lv_timer_create(frame_cb, FRAME_MS, NULL);
    }
    if (!s_w.running) {
        lv_timer_pause(s_timer);
    }
    show();
    return card;
}

static void stopwatch_update(const char *topic, const void *data)
{
    if (strcmp(topic, "theme") == 0) {
        style_update();
    }
}

/* For the simulator's screenshots: a stopped watch with laps. */
void stopwatch_preview(uint32_t elapsed_ms, const uint32_t *lap_end, int laps)
{
    memset(&s_w, 0, sizeof(s_w));
    s_w.base_ms = elapsed_ms;
    for (int i = 0; i < laps && i < LAPS_MAX; i++) {
        s_w.lap_end[s_w.laps++] = lap_end[i];
    }
    show();
}

static const ui_widget_t s_widget = {
    .name = "stopwatch",
    .title = "Stopwatch",
    .description = "Start, stop and lap times",
    .order = 80,
    .weight = 28,
    .min_w = 460,
    .default_off = true,
    .create = stopwatch_create,
    .update = stopwatch_update,
    .settings = NULL,
};
UI_WIDGET_REGISTER(s_widget)
