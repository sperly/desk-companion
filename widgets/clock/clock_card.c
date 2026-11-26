/*
 * Clock widget: flip-clock digits, the date and the ISO week. Follows the system time.
 *
 * Topics: "time" (const struct tm *) pins a fixed time (screenshots); NULL follows the clock again.
 */

#include <stdio.h>
#include <string.h>

#include "ui_widget.h"

static lv_obj_t *s_digit[4];
static lv_obj_t *s_date, *s_week;
#define FLAP_W 130
#define FLAP_H 236

static lv_obj_t *make_flap(lv_obj_t *parent, lv_obj_t **digit)
{
    lv_obj_t *f = ui_box(parent);
    lv_obj_set_size(f, FLAP_W, FLAP_H);
    lv_obj_add_style(f, &g_st.flap, 0);

    lv_obj_t *top = ui_box(f);
    lv_obj_set_size(top, FLAP_W, FLAP_H / 2);
    lv_obj_set_pos(top, 0, 0);
    lv_obj_add_style(top, &g_st.flap_top, 0);

    lv_obj_t *bot = ui_box(f);
    lv_obj_set_size(bot, FLAP_W, FLAP_H / 2);
    lv_obj_set_pos(bot, 0, FLAP_H / 2);
    lv_obj_add_style(bot, &g_st.flap_bottom, 0);

    *digit = ui_label(f, &g_st.flap_digit, "0");
    lv_obj_center(*digit);

    /* Split line with the hinge pins at both ends. */
    lv_obj_t *split = ui_box(f);
    lv_obj_align(split, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_add_style(split, &g_st.flap_split, 0);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *pin = ui_box(f);
        lv_obj_set_size(pin, 14, 38);
        lv_obj_align(pin, i ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_add_style(pin, &g_st.flap_pin, 0);
    }
    return f;
}

static lv_obj_t *clock_create(lv_obj_t *parent)
{
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(card, 14, 0);

    lv_obj_t *row = ui_row(card);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(row, 8, 0);
    make_flap(row, &s_digit[0]);
    make_flap(row, &s_digit[1]);
    lv_obj_t *colon = ui_box(row);                 /* two dots between hours and minutes */
    lv_obj_set_size(colon, 18, FLAP_H);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *d = ui_box(colon);
        lv_obj_set_size(d, 14, 14);
        lv_obj_align(d, LV_ALIGN_CENTER, 0, i ? 40 : -40);
        lv_obj_add_style(d, &g_st.colon, 0);
    }
    make_flap(row, &s_digit[2]);
    make_flap(row, &s_digit[3]);

    s_date = ui_label(card, &g_st.clock_date, "");
    s_week = ui_label(card, &g_st.heading, "");
    return card;
}

static void clock_show(const struct tm *tm)
{
    static const char *const days[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    static const char *const months[] = { "January", "February", "March", "April", "May", "June", "July",
                                          "August", "September", "October", "November", "December" };
    if (!s_digit[0] || !tm) {
        return;
    }
    char d[2] = { 0, 0 };
    const int v[4] = { tm->tm_hour / 10, tm->tm_hour % 10, tm->tm_min / 10, tm->tm_min % 10 };
    for (int i = 0; i < 4; i++) {
        d[0] = (char)('0' + v[i]);
        if (strcmp(lv_label_get_text(s_digit[i]), d) != 0) {
            lv_label_set_text(s_digit[i], d);
        }
    }
    char line[64];
    snprintf(line, sizeof(line), "%s %d %s", days[tm->tm_wday % 7], tm->tm_mday, months[tm->tm_mon % 12]);
    lv_label_set_text(s_date, line);

    /* ISO 8601 week number */
    const int wd = (tm->tm_wday + 6) % 7;                       /* Monday = 0 */
    int week = (tm->tm_yday - wd + 10) / 7;
    if (week < 1) {
        week = 52;                                              /* rare edge: good enough for a glance display */
    } else if (week > 52 && (tm->tm_yday - wd + 10) / 7 == 53 && tm->tm_mon == 11 && tm->tm_mday < 29) {
        week = 52;
    }
    snprintf(line, sizeof(line), "WEEK %d  \xC2\xB7  %d", week, tm->tm_year + 1900);
    lv_label_set_text(s_week, line);
}

static bool s_pinned;
static struct tm s_pin;

static void clock_tick(void)
{
    struct tm tm = s_pin;
    if (!s_pinned) {
        const time_t now = time(NULL);
        localtime_r(&now, &tm);
    }
    clock_show(&tm);
}

/* Topic "time" (const struct tm *): show this time from now on; NULL: the system time again. */
static void clock_update(const char *topic, const void *data)
{
    if (strcmp(topic, "time") == 0) {
        s_pinned = data != NULL;
        if (data) {
            s_pin = *(const struct tm *)data;
        }
        clock_tick();
    }
}

static const ui_widget_t s_widget = {
    .name = "clock",
    .title = "Clock",
    .description = "Flip clock with the date and week",
    .order = 10,
    .weight = 36,
    .min_w = 620,
    .create = clock_create,
    .update = clock_update,
    .tick = clock_tick,
};
UI_WIDGET_REGISTER(s_widget)
