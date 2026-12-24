/*
 * Settings > Time: the time and when NTP last set it, the timezone picked as a city on a
 * wheel (time.city and its rule in time.tz), and the NTP server (time.ntp). The clock
 * itself is set by net.c over NTP once Wi-Fi is connected.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "net.h"
#include "settings.h"
#include "ui_widget.h"

#define LEFT_W       776
#define RIGHT_X      820
#define RIGHT_W      (1920 - RIGHT_X - UI_SHEET_MARGIN)
#define ROLL_W       600
#define MSG_SHOW_MS  6000
#define CLOCK_SET    1704067200     /* 2024-01-01: before that the clock was never set */

static void sheet_open(void);

/* ================================================================ Status == */

/* The city of the current timezone, NULL if time.tz is a rule from the console. */
static int zone_index(const net_cfg_t *c)
{
    int first = -1;
    for (int i = 0; i < net_zone_count; i++) {
        if (strcmp(net_zones[i].tz, c->timezone) == 0) {
            if (strcmp(net_zones[i].name, c->tz_city) == 0) {
                return i;
            }
            if (first < 0) {
                first = i;
            }
        }
    }
    return first;
}

static void sync_text(char *out, size_t n)
{
    net_status_t st;
    net_get_status(&st);
    net_cfg_t cfg;
    net_settings(&cfg);
    if (st.synced_at) {
        char when[24];
        ui_format_time(st.synced_at, when, sizeof(when));
        snprintf(out, n, "Set from %s at %s.", cfg.ntp_server, when);
    } else if (!st.connected) {
        snprintf(out, n, "Not set yet: the time comes from the internet once Wi-Fi is connected.");
    } else {
        snprintf(out, n, "Not set yet: asking %s...", cfg.ntp_server);
    }
}

/* ========================================================= Settings card == */

static bool page_summary(char *value, size_t n)
{
    net_cfg_t cfg;
    net_settings(&cfg);
    const int z = zone_index(&cfg);
    snprintf(value, n, "%s", z >= 0 ? net_zones[z].name : cfg.timezone);
    return true;
}

static void page_status(char *out, size_t n)
{
    net_status_t st;
    net_get_status(&st);
    if (!st.synced_at) {
        snprintf(out, n, "Clock not set yet");
        return;
    }
    const time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    snprintf(out, n, "%02d:%02d, synced", tm.tm_hour, tm.tm_min);
}

static const ui_settings_page_t s_page = {
    .group = "net",
    .title = "TIME",
    .summary = page_summary,
    .status = page_status,
    .button = "Change",
    .open = sheet_open,
    .order = 20,
};
UI_SETTINGS_PAGE_REGISTER("time", s_page)

/* ================================================================= Sheet == */

static lv_obj_t *s_sheet, *s_time, *s_date, *s_sync, *s_ta, *s_msg;
static lv_obj_t *s_zone_head, *s_roller, *s_note, *s_kb;
static int s_offset;                /* 1 when the wheel starts with the console's own rule */
static uint32_t s_msg_until;

static void msg(const char *text)
{
    lv_label_set_text(s_msg, text);
    s_msg_until = lv_tick_get() + MSG_SHOW_MS;
}

static void clock_refresh(void)
{
    static const char *const days[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday",
                                        "Saturday" };
    static const char *const months[] = { "January", "February", "March", "April", "May", "June", "July",
                                          "August", "September", "October", "November", "December" };
    const time_t now = time(NULL);
    if (now < CLOCK_SET) {
        lv_label_set_text(s_time, "--:--");
        lv_label_set_text(s_date, "");
    } else {
        struct tm tm;
        localtime_r(&now, &tm);
        char t[48];
        snprintf(t, sizeof(t), "%02d:%02d", tm.tm_hour, tm.tm_min);
        lv_label_set_text(s_time, t);
        snprintf(t, sizeof(t), "%s %d %s %d", days[tm.tm_wday % 7], tm.tm_mday, months[tm.tm_mon % 12],
                 tm.tm_year + 1900);
        lv_label_set_text(s_date, t);
    }
    lv_obj_align_to(s_date, s_time, LV_ALIGN_OUT_RIGHT_BOTTOM, 24, -4);   /* the time's width changes */
    char s[128];
    sync_text(s, sizeof(s));
    lv_label_set_text(s_sync, s);
    if (s_msg_until && (int32_t)(lv_tick_get() - s_msg_until) >= 0) {
        lv_label_set_text(s_msg, "");
        s_msg_until = 0;
    }
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    if (s_sheet && !lv_obj_is_hidden(s_sheet)) {
        clock_refresh();
    }
}

/* The right side shows the timezone wheel, or the keyboard while the server is typed. */
static void typing(bool on)
{
    lv_obj_set_hidden(s_kb, !on);
    lv_obj_set_hidden(s_zone_head, on);
    lv_obj_set_hidden(s_roller, on);
    lv_obj_set_hidden(s_note, on);
    if (on) {
        lv_obj_set_style_border_color(s_ta, lv_color_hex(ui_theme_current()->accent), 0);
        lv_obj_set_style_border_width(s_ta, 3, 0);
        lv_obj_remove_local_style_prop(s_ta, LV_STYLE_OPA, LV_PART_CURSOR);
        lv_obj_add_state(s_ta, LV_STATE_FOCUSED);
        ui_keyboard_set_target(s_kb, s_ta);
    } else {
        lv_obj_remove_local_style_prop(s_ta, LV_STYLE_BORDER_COLOR, 0);
        lv_obj_remove_local_style_prop(s_ta, LV_STYLE_BORDER_WIDTH, 0);
        lv_obj_set_style_opa(s_ta, LV_OPA_TRANSP, LV_PART_CURSOR);   /* LVGL draws it even unfocused */
        lv_obj_remove_state(s_ta, LV_STATE_FOCUSED);
    }
}

static void field_cb(lv_event_t *e)
{
    (void)e;
    typing(true);
}

static void ntp_load(void)
{
    net_cfg_t cfg;
    net_settings(&cfg);
    lv_textarea_set_text(s_ta, cfg.ntp_server);
}

static void ntp_save(void *ctx)
{
    (void)ctx;
    char v[NET_HOST_MAX];
    const char *s = lv_textarea_get_text(s_ta);
    while (*s == ' ') s++;
    snprintf(v, sizeof(v), "%s", s);
    size_t l = strlen(v);
    while (l > 0 && v[l - 1] == ' ') v[--l] = '\0';
    if (!v[0] || strchr(v, ' ')) {
        msg("Type a server name, for example pool.ntp.org.");
        return;
    }
    if (settings_set_value("time.ntp", v) != ESP_OK) {
        msg("That server name is not accepted.");
        return;
    }
    char t[NET_HOST_MAX + 32];
    snprintf(t, sizeof(t), "Saved. The clock is set from %s.", v);
    msg(t);
    ntp_load();
    typing(false);
}

static void save_cb(lv_event_t *e)
{
    (void)e;
    ntp_save(NULL);
}

static void roller_cb(lv_event_t *e)
{
    const int i = (int)lv_roller_get_selected(lv_event_get_target(e)) - s_offset;
    if (i < 0 || i >= net_zone_count) {
        return;
    }
    settings_set_value("time.tz", net_zones[i].tz);
    settings_set_value("time.city", net_zones[i].name);
    clock_refresh();
}

/* The wheel's cities, with the console's own rule first if it is not one of them. */
static void roller_load(void)
{
    net_cfg_t cfg;
    net_settings(&cfg);
    const int z = zone_index(&cfg);
    s_offset = z < 0 ? 1 : 0;

    size_t len = 16 + strlen(cfg.timezone);
    for (int i = 0; i < net_zone_count; i++) {
        len += strlen(net_zones[i].name) + 1;
    }
    char *opts = malloc(len);
    if (!opts) {
        return;
    }
    size_t k = 0;
    if (s_offset) {
        k += (size_t)snprintf(opts, len, "%s\n", cfg.timezone);
    }
    for (int i = 0; i < net_zone_count; i++) {
        k += (size_t)snprintf(opts + k, len - k, "%s%s", net_zones[i].name, i + 1 < net_zone_count ? "\n" : "");
    }
    lv_roller_set_options(s_roller, opts, LV_ROLLER_MODE_NORMAL);   /* copies the text */
    free(opts);
    lv_roller_set_selected(s_roller, (uint32_t)(z < 0 ? 0 : z + s_offset), LV_ANIM_OFF);
}

static void build_sheet(void)
{
    const int32_t m = UI_SHEET_MARGIN;
    s_sheet = ui_sheet_create("TIME");

    /* The time with the date beside it, and the last sync below. */
    s_time = ui_label(s_sheet, &g_st.title_big, "");
    lv_obj_set_pos(s_time, m, 96);
    s_date = ui_label(s_sheet, &g_st.text_strong, "");
    lv_obj_align_to(s_date, s_time, LV_ALIGN_OUT_RIGHT_BOTTOM, 24, -4);
    s_sync = ui_label(s_sheet, &g_st.small_muted, "");
    lv_label_set_long_mode(s_sync, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(s_sync, m, 160);
    lv_obj_set_width(s_sync, LEFT_W);

    lv_obj_t *h = ui_label(s_sheet, &g_st.small_muted, "NTP server (time from the internet)");
    lv_obj_set_pos(h, m, 236);
    s_ta = ui_text_field(s_sheet);
    lv_obj_set_pos(s_ta, m, 268);
    lv_obj_set_size(s_ta, LEFT_W - 196, 64);
    lv_textarea_set_max_length(s_ta, NET_HOST_MAX - 1);
    lv_obj_add_event_cb(s_ta, field_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *save = ui_button(s_sheet, 176, 64, &g_st.btn_primary);
    lv_obj_set_pos(save, m + LEFT_W - 176, 268);
    ui_label(save, &g_st.badge_text, "Save");
    lv_obj_add_event_cb(save, save_cb, LV_EVENT_CLICKED, NULL);

    s_msg = ui_label(s_sheet, &g_st.small_muted, "");
    lv_label_set_long_mode(s_msg, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(s_msg, m, 348);
    lv_obj_set_width(s_msg, LEFT_W);

    s_zone_head = ui_label(s_sheet, &g_st.heading, "TIMEZONE");
    lv_obj_set_pos(s_zone_head, RIGHT_X, 40);

    /* The same wheel as the world clock's. */
    s_roller = lv_roller_create(s_sheet);
    lv_obj_remove_style_all(s_roller);
    lv_obj_set_pos(s_roller, RIGHT_X, 80);
    lv_obj_set_size(s_roller, ROLL_W, 480 - 80 - m);
    lv_obj_add_style(s_roller, &g_st.card, LV_PART_MAIN);
    lv_obj_add_style(s_roller, &g_st.text, LV_PART_MAIN);
    lv_obj_set_style_text_line_space(s_roller, 26, LV_PART_MAIN);
    lv_obj_set_style_text_align(s_roller, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(s_roller, 0, LV_PART_MAIN);
    lv_obj_set_style_anim_duration(s_roller, 200, LV_PART_MAIN);
    lv_obj_add_style(s_roller, &g_st.btn_primary, LV_PART_SELECTED);
    lv_obj_add_style(s_roller, &g_st.badge_text, LV_PART_SELECTED);
    lv_obj_add_event_cb(s_roller, roller_cb, LV_EVENT_VALUE_CHANGED, NULL);

    s_note = ui_label(s_sheet, &g_st.text_muted, "Turn the wheel to the nearest city in your time zone. "
                      "It is saved at once, and summer time follows that city's rules.");
    lv_label_set_long_mode(s_note, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(s_note, RIGHT_X + ROLL_W + m, 80);
    lv_obj_set_width(s_note, RIGHT_W - ROLL_W - m);

    s_kb = ui_keyboard_create(s_sheet, "Save", ntp_save, NULL);
    lv_obj_set_pos(s_kb, RIGHT_X, m);
    lv_obj_set_size(s_kb, RIGHT_W, 480 - 2 * m);

    lv_timer_create(timer_cb, 1000, NULL);
}

static void sheet_open(void)
{
    if (!s_sheet) {
        build_sheet();
    }
    s_msg_until = 0;
    lv_label_set_text(s_msg, "");
    ntp_load();
    roller_load();
    typing(false);
    clock_refresh();
    ui_sheet_open(s_sheet);
}
