/*
 * Widget cards. Each create function builds the static structure once; the
 * ui_update_* functions only change text and visibility. Colours, fonts and
 * shapes all come from the shared styles (see ui_theme.c).
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ui_icons.h"
#include "ui_internal.h"

/* ============================================================== Helpers == */

static void plain(lv_obj_t *o)
{
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLL_CHAIN);
}

static lv_obj_t *box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    plain(o);
    return o;
}

lv_obj_t *ui_card_create(lv_obj_t *parent)
{
    lv_obj_t *c = box(parent);
    lv_obj_add_style(c, &g_st.card, 0);
    lv_obj_set_height(c, lv_pct(100));
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    return c;
}

lv_obj_t *ui_row(lv_obj_t *parent)
{
    lv_obj_t *r = box(parent);
    lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return r;
}

lv_obj_t *ui_col(lv_obj_t *parent)
{
    lv_obj_t *c = box(parent);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    return c;
}

lv_obj_t *ui_label(lv_obj_t *parent, const lv_style_t *style, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_add_style(l, style, 0);
    lv_label_set_text(l, text ? text : "");
    return l;
}

/* Keep a label on one line: fixed height of one text line, "..." when the text is too long. */
static void one_line(lv_obj_t *l)
{
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(l, lv_font_get_line_height(lv_obj_get_style_text_font(l, LV_PART_MAIN)));
}

/* A single-line label with its own width (percent or pixels). */
static lv_obj_t *label_line(lv_obj_t *parent, const lv_style_t *style, int32_t width)
{
    lv_obj_t *l = ui_label(parent, style, "");
    lv_obj_set_width(l, width);
    one_line(l);
    return l;
}

/* A single-line label that fills the remaining width of its row. */
static lv_obj_t *label_fill(lv_obj_t *parent, const lv_style_t *style, const char *text)
{
    lv_obj_t *l = ui_label(parent, style, text);
    one_line(l);
    lv_obj_set_flex_grow(l, 1);
    return l;
}

static size_t utf8_put(uint32_t cp, char *out)
{
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) { out[0] = (char)(0xC0 | (cp >> 6)); out[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    out[0] = (char)(0xE0 | (cp >> 12));
    out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
}

void ui_icon_set(lv_obj_t *icon, uint32_t cp)
{
    char s[8] = { 0 };
    utf8_put(cp, s);
    lv_label_set_text(icon, s);
}

lv_obj_t *ui_icon(lv_obj_t *parent, const lv_style_t *style, bool weather, uint32_t cp)
{
    (void)weather;      /* the font is part of the style */
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_add_style(l, style, 0);
    ui_icon_set(l, cp);
    return l;
}

static lv_obj_t *divider(lv_obj_t *parent)
{
    lv_obj_t *d = box(parent);
    lv_obj_set_size(d, lv_pct(100), 2);
    lv_obj_add_style(d, &g_st.divider, 0);
    return d;
}

static void show(lv_obj_t *o, bool on)
{
    if (on) {
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
}

/* "-3" with a real minus sign, rounded; avoids "-0". */
static void fmt_temp(char *out, size_t n, float v)
{
    const int t = (int)lroundf(v);
    if (t < 0) {
        snprintf(out, n, "\xE2\x88\x92%d", -t);
    } else {
        snprintf(out, n, "%d", t);
    }
}

const char *ui_weekday_short(int wday)
{
    static const char *const d[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    return d[((wday % 7) + 7) % 7];
}

void ui_format_time(time_t t, char *out, size_t n)
{
    if (!t) {
        snprintf(out, n, "--");
        return;
    }
    struct tm tm, now;
    time_t cur = time(NULL);
    localtime_r(&t, &tm);
    localtime_r(&cur, &now);
    if (tm.tm_year == now.tm_year && tm.tm_yday == now.tm_yday) {
        snprintf(out, n, "%02d:%02d", tm.tm_hour, tm.tm_min);
    } else if (cur - t < 6 * 24 * 3600 && cur > t) {
        snprintf(out, n, "%s %02d:%02d", ui_weekday_short(tm.tm_wday), tm.tm_hour, tm.tm_min);
    } else {
        static const char *const m[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                         "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
        snprintf(out, n, "%s %d", m[tm.tm_mon % 12], tm.tm_mday);
    }
}

/* Heading row of a card: icon, caption, optional trailing label. Returns the trailing label. */
static lv_obj_t *card_header(lv_obj_t *card, uint32_t icon_cp, const char *caption, lv_obj_t **caption_out)
{
    lv_obj_t *row = ui_row(card);
    lv_obj_set_style_pad_gap(row, 12, 0);
    ui_icon(row, &g_st.icon_ui_s, false, icon_cp);
    lv_obj_t *cap = label_fill(row, &g_st.heading, caption);
    if (caption_out) {
        *caption_out = cap;
    }
    lv_obj_t *trail = ui_label(row, &g_st.small_muted, "");
    return trail;
}

/* ================================================================ Clock == */

static lv_obj_t *s_digit[4];
static lv_obj_t *s_date, *s_week;
#define FLAP_W 130
#define FLAP_H 236

static lv_obj_t *make_flap(lv_obj_t *parent, lv_obj_t **digit)
{
    lv_obj_t *f = box(parent);
    lv_obj_set_size(f, FLAP_W, FLAP_H);
    lv_obj_add_style(f, &g_st.flap, 0);

    lv_obj_t *top = box(f);
    lv_obj_set_size(top, FLAP_W, FLAP_H / 2);
    lv_obj_set_pos(top, 0, 0);
    lv_obj_add_style(top, &g_st.flap_top, 0);

    lv_obj_t *bot = box(f);
    lv_obj_set_size(bot, FLAP_W, FLAP_H / 2);
    lv_obj_set_pos(bot, 0, FLAP_H / 2);
    lv_obj_add_style(bot, &g_st.flap_bottom, 0);

    *digit = ui_label(f, &g_st.flap_digit, "0");
    lv_obj_center(*digit);

    /* Split line with the hinge pins at both ends. */
    lv_obj_t *split = box(f);
    lv_obj_align(split, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_add_style(split, &g_st.flap_split, 0);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *pin = box(f);
        lv_obj_set_size(pin, 14, 38);
        lv_obj_align(pin, i ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_add_style(pin, &g_st.flap_pin, 0);
    }
    return f;
}

lv_obj_t *ui_clock_create(lv_obj_t *parent)
{
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(card, 14, 0);

    lv_obj_t *row = ui_row(card);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(row, 8, 0);
    make_flap(row, &s_digit[0]);
    make_flap(row, &s_digit[1]);
    lv_obj_t *colon = box(row);                 /* two dots between hours and minutes */
    lv_obj_set_size(colon, 18, FLAP_H);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *d = box(colon);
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

void ui_update_clock(const struct tm *tm)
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

void ui_clock_tick(void)
{
    const time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    ui_update_clock(&tm);
}

/* ============================================================== Weather == */

static lv_obj_t *s_wx_place, *s_wx_updated, *s_wx_icon, *s_wx_temp, *s_wx_unit, *s_wx_cond, *s_wx_feels, *s_wx_wind;
static lv_obj_t *s_wx_msg;
static lv_obj_t *s_wx_body;
static struct {
    lv_obj_t *day, *icon, *range, *rain;
} s_fc[3];

static uint32_t wx_icon(int code, bool day)
{
    switch (code) {
    case 0:  return day ? WI_DAY_SUNNY : WI_NIGHT_CLEAR;
    case 1: case 2: return day ? WI_DAY_CLOUDY : WI_NIGHT_CLOUDY;
    case 3:  return WI_CLOUDY;
    case 45: case 48: return WI_FOG;
    case 51: case 53: case 55: case 56: case 57: return WI_SPRINKLE;
    case 61: case 63: case 65: return WI_RAIN;
    case 80: case 81: case 82: return WI_SHOWERS;
    case 66: case 67: return WI_SLEET;
    case 71: case 73: case 75: case 77: case 85: case 86: return WI_SNOW;
    case 95: case 96: case 99: return WI_THUNDER;
    default: return WI_CLOUDY;
    }
}

lv_obj_t *ui_weather_create(lv_obj_t *parent)
{
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_style_pad_gap(card, 10, 0);

    s_wx_updated = card_header(card, IC_PLACE, "WEATHER", &s_wx_place);

    s_wx_msg = ui_label(card, &g_st.text_muted, "Waiting for weather data...");
    show(s_wx_msg, false);

    s_wx_body = box(card);
    lv_obj_set_size(s_wx_body, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_wx_body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_wx_body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_gap(s_wx_body, 8, 0);

    /* Current conditions */
    lv_obj_t *cur = ui_row(s_wx_body);
    lv_obj_set_style_pad_gap(cur, 14, 0);
    lv_obj_set_flex_align(cur, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    s_wx_icon = ui_icon(cur, &g_st.icon_wx_xl, true, WI_DAY_SUNNY);
    lv_obj_set_width(s_wx_icon, 118);
    lv_obj_set_style_text_align(s_wx_icon, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *temp = ui_row(cur);
    lv_obj_set_size(temp, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_align(temp, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    s_wx_temp = ui_label(temp, &g_st.big_temp, "--");
    s_wx_unit = ui_label(temp, &g_st.temp_unit, "\xC2\xB0");

    lv_obj_t *info = ui_col(cur);
    lv_obj_set_style_pad_gap(info, 4, 0);
    lv_obj_set_flex_grow(info, 1);
    s_wx_cond = label_line(info, &g_st.text_strong, lv_pct(100));
    s_wx_feels = label_line(info, &g_st.text_muted, lv_pct(100));
    s_wx_wind = label_line(info, &g_st.text_muted, lv_pct(100));
    lv_obj_set_width(info, 0);

    divider(s_wx_body);

    /* Three-day forecast */
    lv_obj_t *fc = ui_row(s_wx_body);
    lv_obj_set_flex_align(fc, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    for (int i = 0; i < 3; i++) {
        lv_obj_t *c = ui_col(fc);
        lv_obj_set_flex_grow(c, 1);
        lv_obj_set_width(c, 0);
        lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_gap(c, 2, 0);
        s_fc[i].day = ui_label(c, &g_st.small_strong, "");
        s_fc[i].icon = ui_icon(c, &g_st.icon_wx_m, true, WI_CLOUDY);
        s_fc[i].range = ui_label(c, &g_st.temp_small, "");
        s_fc[i].rain = ui_label(c, &g_st.small_muted, "");
    }
    return card;
}

static int weekday_of(const char *ymd)        /* "2026-11-26" -> 0=Sunday */
{
    int y, m, d;
    if (sscanf(ymd, "%d-%d-%d", &y, &m, &d) != 3) {
        return 0;
    }
    static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) {
        y--;
    }
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

void ui_update_weather(const weather_data_t *w)
{
    if (!s_wx_place) {
        return;
    }
    show(s_wx_msg, !w);
    show(s_wx_body, w != NULL);
    if (!w) {
        lv_label_set_text(s_wx_place, "WEATHER");
        lv_label_set_text(s_wx_updated, "");
        return;
    }
    char b[96], a[16], c[16];
    lv_label_set_text(s_wx_place, w->place);
    ui_format_time(w->updated, b, sizeof(b));
    lv_label_set_text(s_wx_updated, b);

    ui_icon_set(s_wx_icon, wx_icon(w->code, w->is_day));
    fmt_temp(b, sizeof(b), w->temp);
    lv_label_set_text(s_wx_temp, b);
    snprintf(b, sizeof(b), "\xC2\xB0%s", w->imperial ? "F" : "C");
    lv_label_set_text(s_wx_unit, b);
    lv_label_set_text(s_wx_cond, weather_code_text(w->code));
    fmt_temp(a, sizeof(a), w->feels_like);
    snprintf(b, sizeof(b), "Feels like %s\xC2\xB0", a);
    lv_label_set_text(s_wx_feels, b);
    snprintf(b, sizeof(b), "Wind %.0f %s", w->wind, w->imperial ? "mph" : "m/s");
    lv_label_set_text(s_wx_wind, b);

    for (int i = 0; i < 3; i++) {
        const weather_day_t *d = &w->day[i + 1];
        lv_label_set_text(s_fc[i].day, ui_weekday_short(weekday_of(d->date)));
        ui_icon_set(s_fc[i].icon, wx_icon(d->code, true));
        fmt_temp(a, sizeof(a), d->tmax);
        fmt_temp(c, sizeof(c), d->tmin);
        snprintf(b, sizeof(b), "%s\xC2\xB0 / %s\xC2\xB0", a, c);
        lv_label_set_text(s_fc[i].range, b);
        if (d->precip_pct >= 0) {
            snprintf(b, sizeof(b), "Rain %d%%", d->precip_pct);
        } else {
            b[0] = '\0';
        }
        lv_label_set_text(s_fc[i].rain, b);
    }
}

/* ================================================================= Mail == */

static lv_obj_t *s_mail_badge, *s_mail_badge_lbl, *s_mail_msg;
static struct {
    lv_obj_t *row, *from, *subject, *when, *div;
} s_mail[MAIL_MAX_ITEMS];
#define MAIL_ROWS 5

lv_obj_t *ui_mail_create(lv_obj_t *parent)
{
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_style_pad_gap(card, 4, 0);

    lv_obj_t *head = ui_row(card);
    lv_obj_set_style_pad_gap(head, 12, 0);
    ui_icon(head, &g_st.icon_ui_s, false, IC_MAIL);
    label_fill(head, &g_st.heading, "INBOX");
    s_mail_badge = box(head);
    lv_obj_set_size(s_mail_badge, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_add_style(s_mail_badge, &g_st.badge, 0);
    s_mail_badge_lbl = ui_label(s_mail_badge, &g_st.badge_text, "0");
    show(s_mail_badge, false);

    s_mail_msg = ui_label(card, &g_st.text_muted, "");
    lv_obj_set_width(s_mail_msg, lv_pct(100));
    lv_label_set_long_mode(s_mail_msg, LV_LABEL_LONG_MODE_WRAP);
    show(s_mail_msg, false);

    lv_obj_t *list = box(card);
    lv_obj_set_size(list, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    for (int i = 0; i < MAIL_ROWS; i++) {
        s_mail[i].row = ui_row(list);
        lv_obj_set_height(s_mail[i].row, 60);
        lv_obj_set_style_pad_gap(s_mail[i].row, 14, 0);
        lv_obj_t *col = ui_col(s_mail[i].row);
        lv_obj_set_width(col, 0);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_style_pad_gap(col, 0, 0);
        s_mail[i].from = label_line(col, &g_st.text_strong, lv_pct(100));
        s_mail[i].subject = label_line(col, &g_st.text_muted, lv_pct(100));
        s_mail[i].when = ui_label(s_mail[i].row, &g_st.small_muted, "");
    }
    return card;
}

void ui_update_mail(const mail_data_t *m)
{
    if (!s_mail_badge || !m) {
        return;
    }
    const char *msg = NULL;
    switch (m->state) {
    case MAIL_STATE_NONE:           msg = "Checking mail..."; break;
    case MAIL_STATE_NOT_CONFIGURED: msg = "Mail is not set up. Open Settings > Mail and enter your Gmail address and app password."; break;
    case MAIL_STATE_AUTH_FAILED:    msg = "Gmail rejected the login. Check the address and use an app password."; break;
    default: break;
    }
    const bool have_list = m->state == MAIL_STATE_OK || (m->state == MAIL_STATE_ERROR && m->count > 0);
    lv_label_set_text(s_mail_msg, msg ? msg : (m->state == MAIL_STATE_ERROR ? "Cannot reach Gmail, retrying..." : ""));
    show(s_mail_msg, msg != NULL || m->state == MAIL_STATE_ERROR);

    show(s_mail_badge, have_list && m->unread > 0);
    char b[32];
    snprintf(b, sizeof(b), "%u", m->unread);
    lv_label_set_text(s_mail_badge_lbl, b);

    for (int i = 0; i < MAIL_ROWS; i++) {
        const bool on = have_list && (size_t)i < m->count;
        show(s_mail[i].row, on);
        if (!on) {
            continue;
        }
        lv_label_set_text(s_mail[i].from, m->items[i].from);
        lv_label_set_text(s_mail[i].subject, m->items[i].subject);
        char t[24];
        ui_format_time(m->items[i].date, t, sizeof(t));
        lv_label_set_text(s_mail[i].when, t);
    }
    if (have_list && m->count == 0 && m->state == MAIL_STATE_OK) {
        lv_label_set_text(s_mail_msg, "No unread mail");
        show(s_mail_msg, true);
    }
}

/* =============================================================== Spotify == */

static lv_obj_t *s_sp_title, *s_sp_artist, *s_sp_album, *s_sp_pos, *s_sp_len, *s_sp_bar, *s_sp_play, *s_sp_idle;
static lv_obj_t *s_sp_main, *s_sp_art, *s_sp_art_icon;
static lv_image_dsc_t s_sp_art_dsc;
static bool s_sp_playing;
static uint32_t s_sp_base_s, s_sp_len_s, s_sp_base_ms;   /* last polled position, length, LVGL tick at that poll */
#define SP_ART_PX 280                                     /* the art box; Spotify's 300 px image is scaled to it */
#define SP_IDLE_TEXT "Nothing playing. Start Spotify on any device."
static struct {
    lv_obj_t *row, *title, *artist;
} s_q[UI_QUEUE_MAX];
#define QUEUE_ROWS 4

static void sp_cmd_cb(lv_event_t *e)
{
    ui_send_spotify_cmd((ui_spotify_cmd_t)(intptr_t)lv_event_get_user_data(e));
}

static lv_obj_t *round_button(lv_obj_t *parent, bool primary, int size, uint32_t cp, lv_obj_t **icon_out,
                              ui_spotify_cmd_t cmd)
{
    lv_obj_t *b = box(parent);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, sp_cmd_cb, LV_EVENT_CLICKED, (void *)(intptr_t)cmd);
    lv_obj_set_size(b, size, size);
    lv_obj_add_style(b, primary ? &g_st.btn_primary : &g_st.btn, 0);
    lv_obj_t *ic = ui_icon(b, primary ? &g_st.btn_primary_icon : &g_st.btn_icon, false, cp);
    lv_obj_center(ic);
    if (icon_out) {
        *icon_out = ic;
    }
    return b;
}

lv_obj_t *ui_spotify_create(lv_obj_t *parent)
{
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(card, 26, 0);

    s_sp_idle = ui_label(card, &g_st.text_muted, SP_IDLE_TEXT);
    lv_label_set_long_mode(s_sp_idle, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(s_sp_idle, lv_pct(100));
    show(s_sp_idle, false);

    s_sp_main = box(card);
    lv_obj_set_size(s_sp_main, lv_pct(100), lv_pct(100));
    lv_obj_set_flex_flow(s_sp_main, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_sp_main, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(s_sp_main, 26, 0);

    lv_obj_t *art = box(s_sp_main);
    lv_obj_set_size(art, SP_ART_PX, SP_ART_PX);
    lv_obj_add_style(art, &g_st.art, 0);
    lv_obj_set_style_clip_corner(art, true, 0);
    s_sp_art_icon = ui_icon(art, &g_st.art_icon, false, IC_MUSIC);
    lv_obj_center(s_sp_art_icon);
    s_sp_art = lv_image_create(art);
    lv_obj_center(s_sp_art);
    show(s_sp_art, false);

    lv_obj_t *info = box(s_sp_main);
    lv_obj_set_size(info, 0, lv_pct(100));
    lv_obj_set_flex_grow(info, 1);
    lv_obj_set_flex_flow(info, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(info, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    lv_obj_t *top = ui_col(info);
    lv_obj_set_width(top, lv_pct(100));
    lv_obj_set_style_pad_gap(top, 6, 0);
    lv_obj_t *hrow = ui_row(top);
    lv_obj_set_style_pad_gap(hrow, 10, 0);
    ui_icon(hrow, &g_st.icon_ui_s, false, IC_MUSIC);
    ui_label(hrow, &g_st.heading, "NOW PLAYING");
    s_sp_title = label_line(top, &g_st.title_big, lv_pct(100));
    s_sp_artist = label_line(top, &g_st.accent_text, lv_pct(100));
    s_sp_album = label_line(top, &g_st.text_muted, lv_pct(100));

    lv_obj_t *prog = ui_row(info);
    lv_obj_set_style_pad_gap(prog, 14, 0);
    s_sp_pos = ui_label(prog, &g_st.small_muted, "0:00");
    s_sp_bar = lv_bar_create(prog);
    lv_obj_remove_style_all(s_sp_bar);
    lv_obj_set_height(s_sp_bar, 10);
    lv_obj_set_flex_grow(s_sp_bar, 1);
    lv_obj_add_style(s_sp_bar, &g_st.bar_bg, LV_PART_MAIN);
    lv_obj_add_style(s_sp_bar, &g_st.bar_ind, LV_PART_INDICATOR);
    lv_bar_set_range(s_sp_bar, 0, 1000);
    s_sp_len = ui_label(prog, &g_st.small_muted, "0:00");

    lv_obj_t *ctl = ui_row(info);
    lv_obj_set_flex_align(ctl, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(ctl, 26, 0);
    round_button(ctl, false, 78, IC_PREV, NULL, UI_SPOTIFY_PREVIOUS);
    round_button(ctl, true, 100, IC_PAUSE, &s_sp_play, UI_SPOTIFY_PLAY_PAUSE);
    round_button(ctl, false, 78, IC_NEXT, NULL, UI_SPOTIFY_NEXT);

    lv_obj_t *q = box(s_sp_main);
    lv_obj_set_size(q, 250, lv_pct(100));
    lv_obj_set_flex_flow(q, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(q, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_gap(q, 14, 0);
    lv_obj_t *qh = ui_row(q);
    lv_obj_set_style_pad_gap(qh, 10, 0);
    ui_icon(qh, &g_st.icon_ui_s, false, IC_QUEUE);
    ui_label(qh, &g_st.heading, "UP NEXT");
    for (int i = 0; i < QUEUE_ROWS; i++) {
        s_q[i].row = ui_col(q);
        lv_obj_set_width(s_q[i].row, lv_pct(100));
        lv_obj_set_style_pad_gap(s_q[i].row, 0, 0);
        s_q[i].title = label_line(s_q[i].row, &g_st.text, lv_pct(100));
        s_q[i].artist = label_line(s_q[i].row, &g_st.small_muted, lv_pct(100));
    }
    return card;
}

static void fmt_mmss(char *out, size_t n, uint32_t s)
{
    snprintf(out, n, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
}

/* Position label and bar for a given second. */
static void sp_show_progress(uint32_t pos_s, uint32_t len_s)
{
    char t[16];
    fmt_mmss(t, sizeof(t), pos_s);
    lv_label_set_text(s_sp_pos, t);
    fmt_mmss(t, sizeof(t), len_s);
    lv_label_set_text(s_sp_len, t);
    lv_bar_set_value(s_sp_bar, len_s ? (int32_t)((uint64_t)pos_s * 1000 / len_s) : 0, LV_ANIM_OFF);
}

void ui_update_spotify(const ui_spotify_t *s)
{
    if (!s_sp_main) {
        return;
    }
    const bool on = s && s->valid;
    show(s_sp_idle, !on);
    show(s_sp_main, on);
    if (!on) {
        lv_label_set_text(s_sp_idle, s && s->status[0] ? s->status : SP_IDLE_TEXT);
        s_sp_playing = false;
        return;
    }
    lv_label_set_text(s_sp_title, s->title);
    lv_label_set_text(s_sp_artist, s->artist);
    lv_label_set_text(s_sp_album, s->album);
    s_sp_playing = s->playing;
    s_sp_base_s = s->pos_s;
    s_sp_len_s = s->len_s;
    s_sp_base_ms = lv_tick_get();
    sp_show_progress(s_sp_base_s, s_sp_len_s);
    ui_icon_set(s_sp_play, s->playing ? IC_PAUSE : IC_PLAY);
    for (int i = 0; i < QUEUE_ROWS; i++) {
        const bool q = (size_t)i < s->queue_n;
        show(s_q[i].row, q);
        if (q) {
            lv_label_set_text(s_q[i].title, s->queue[i].title);
            lv_label_set_text(s_q[i].artist, s->queue[i].artist);
        }
    }
}

/* Between polls the progress keeps moving while a track plays. */
void ui_spotify_tick(void)
{
    if (!s_sp_main || !s_sp_playing || !s_sp_len_s) {
        return;
    }
    uint32_t pos = s_sp_base_s + (lv_tick_get() - s_sp_base_ms) / 1000;
    if (pos > s_sp_len_s) {
        pos = s_sp_len_s;
    }
    sp_show_progress(pos, s_sp_len_s);
}

void ui_update_spotify_art(const uint16_t *px, uint16_t w, uint16_t h)
{
    if (!s_sp_art) {
        return;
    }
    if (!px || !w || !h) {
        show(s_sp_art, false);
        show(s_sp_art_icon, true);
        return;
    }
    s_sp_art_dsc = (lv_image_dsc_t){
        .header = {
            .magic = LV_IMAGE_HEADER_MAGIC,
            .cf = LV_COLOR_FORMAT_RGB565,
            .w = w,
            .h = h,
            .stride = (uint32_t)w * 2,
        },
        .data_size = (uint32_t)w * h * 2,
        .data = (const uint8_t *)px,
    };
    lv_image_set_src(s_sp_art, &s_sp_art_dsc);
    lv_image_set_scale(s_sp_art, (uint32_t)(SP_ART_PX * 256 / w));
    show(s_sp_art, true);
    show(s_sp_art_icon, false);
}

/* ================================================================= News == */

#define NEWS_ROWS 5
static lv_obj_t *s_news_updated, *s_news_msg;
static struct {
    lv_obj_t *row, *title, *meta;
} s_n[NEWS_ROWS];

lv_obj_t *ui_news_create(lv_obj_t *parent)
{
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_style_pad_gap(card, 0, 0);

    s_news_updated = card_header(card, IC_NEWS, "NEWS", NULL);
    s_news_msg = ui_label(card, &g_st.text_muted, "Waiting for news...");
    show(s_news_msg, false);

    lv_obj_t *list = box(card);
    lv_obj_set_size(list, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    for (int i = 0; i < NEWS_ROWS; i++) {
        s_n[i].row = ui_col(list);
        lv_obj_set_size(s_n[i].row, lv_pct(100), 60);
        lv_obj_set_flex_align(s_n[i].row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_gap(s_n[i].row, 0, 0);
        s_n[i].title = label_line(s_n[i].row, &g_st.text, lv_pct(100));
        s_n[i].meta = label_line(s_n[i].row, &g_st.small_muted, lv_pct(100));
    }
    return card;
}

void ui_update_news(const news_data_t *n)
{
    if (!s_news_updated) {
        return;
    }
    const bool have = n && n->count > 0;
    show(s_news_msg, !have);
    char b[24];
    if (n) {
        ui_format_time(n->updated, b, sizeof(b));
        lv_label_set_text(s_news_updated, b);
    }
    for (int i = 0; i < NEWS_ROWS; i++) {
        const bool on = have && (size_t)i < n->count;
        show(s_n[i].row, on);
        if (!on) {
            continue;
        }
        char meta[NEWS_SOURCE_MAX + 40];
        ui_format_time(n->items[i].published, b, sizeof(b));
        if (n->items[i].source[0]) {
            snprintf(meta, sizeof(meta), "%s  \xC2\xB7  %s", n->items[i].source, b);
        } else {
            snprintf(meta, sizeof(meta), "%s", b);
        }
        lv_label_set_text(s_n[i].title, n->items[i].title);
        lv_label_set_text(s_n[i].meta, meta);
    }
}

/* ======================================================= Widget registry == */

const ui_widget_def_t UI_WIDGETS[] = {
    { ui_clock_create,   "clock",   36 },
    { ui_weather_create, "weather", 31 },
    { ui_mail_create,    "mail",    33 },
    { ui_spotify_create, "spotify", 54 },
    { ui_news_create,    "news",    46 },
};
