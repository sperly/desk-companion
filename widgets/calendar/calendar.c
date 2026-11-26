/*
 * Calendar widget: the current month (or week) with today marked, Monday or Sunday
 * first, and ISO week numbers.
 */

#include <stdio.h>
#include <string.h>

#include "settings.h"
#include "ui_widget.h"

/* ================================================================ Settings == */

enum { VIEW_MONTH, VIEW_WEEK };
enum { FIRST_MONDAY, FIRST_SUNDAY };

typedef struct {
    uint8_t view;
    uint8_t first;
    bool    week_numbers;
} calendar_cfg_t;

static calendar_cfg_t s_cfg;
static const char *const s_view_names[] = { "month", "week", NULL };
static const char *const s_first_names[] = { "monday", "sunday", NULL };

static const setting_def_t s_defs[] = {
    { .key = "calendar.view", .label = "Show", .help = "The whole month, or this week", .type = SETTING_ENUM,
      .max = VIEW_WEEK, .enum_names = s_view_names, .def_int = VIEW_MONTH, .nvs_key = "cal_view",
      SETTING_FIELD(calendar_cfg_t, view) },
    { .key = "calendar.week_start", .label = "Week starts", .help = "First day of the week", .type = SETTING_ENUM,
      .max = FIRST_SUNDAY, .enum_names = s_first_names, .def_int = FIRST_MONDAY, .nvs_key = "cal_first",
      SETTING_FIELD(calendar_cfg_t, first) },
    { .key = "calendar.week_numbers", .label = "Week numbers", .help = "Show ISO week numbers", .type = SETTING_BOOL,
      .max = 1, .def_int = 1, .nvs_key = "cal_weeknr", SETTING_FIELD(calendar_cfg_t, week_numbers) },
};

static const settings_group_t s_group = SETTINGS_GROUP("calendar", "Calendar", s_cfg, s_defs);
SETTINGS_REGISTER(s_group)

static bool page_summary(char *value, size_t n)
{
    calendar_cfg_t c;
    settings_read(&s_group, &c);
    snprintf(value, n, "%s, %s first%s", c.view == VIEW_WEEK ? "Week" : "Month",
             c.first == FIRST_SUNDAY ? "Sunday" : "Monday", c.week_numbers ? ", week no." : "");
    return true;
}

static const ui_settings_page_t s_page = {
    .group = "calendar",
    .title = "CALENDAR",
    .summary = page_summary,
};

/* ================================================================= Dates == */

static int days_in_month(int y, int m)      /* m 0-11 */
{
    static const int dm[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    return m == 1 && leap ? 29 : dm[m];
}

/* A date that may run over the month's ends: normalised by mktime. */
static struct tm date_add(const struct tm *base, int days)
{
    struct tm t = { 0 };
    t.tm_year = base->tm_year;
    t.tm_mon = base->tm_mon;
    t.tm_mday = base->tm_mday + days;
    t.tm_hour = 12;                     /* clear of daylight-saving changes */
    t.tm_isdst = -1;
    mktime(&t);
    return t;
}

/* ISO 8601 week of a date. */
static int iso_week(const struct tm *d)
{
    const int wd = (d->tm_wday + 6) % 7;                /* Monday 0 */
    const struct tm thu = date_add(d, 3 - wd);          /* the week's Thursday decides the year */
    return thu.tm_yday / 7 + 1;
}

/* ================================================================== Card == */

#define ROWS     6
#define COLS     8              /* week number + 7 days */
#define CELL_H   36

static lv_obj_t *s_title, *s_trail, *s_grid, *s_week_box;
static lv_obj_t *s_head[COLS], *s_cell[ROWS][COLS];
static lv_obj_t *s_wday[7], *s_wnum[7], *s_wmon[7], *s_wtile[7];
static calendar_cfg_t s_shown;
static int s_shown_yday = -1;

static const char *const MONTHS[] = { "JANUARY", "FEBRUARY", "MARCH", "APRIL", "MAY", "JUNE", "JULY", "AUGUST",
                                      "SEPTEMBER", "OCTOBER", "NOVEMBER", "DECEMBER" };
static const char *const MON_SHORT[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct",
                                         "Nov", "Dec" };
static const char *const WD2[] = { "Su", "Mo", "Tu", "We", "Th", "Fr", "Sa" };
static const char *const WD3[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };

/* Only the shared styles change; size and grid cell are local properties and stay. */
static void cell_style(lv_obj_t *o, const lv_style_t *text, bool today)
{
    lv_obj_remove_style(o, &g_st.badge, 0);
    lv_obj_remove_style(o, &g_st.badge_text, 0);
    lv_obj_remove_style(o, &g_st.text, 0);
    lv_obj_remove_style(o, &g_st.small_muted, 0);
    lv_obj_add_style(o, today ? &g_st.badge_text : text, 0);
    if (today) {
        lv_obj_add_style(o, &g_st.badge, 0);
    }
    lv_obj_set_style_pad_hor(o, 0, 0);
    lv_obj_set_style_text_align(o, LV_TEXT_ALIGN_CENTER, 0);
}

static void show_month(const struct tm *now, const calendar_cfg_t *c)
{
    char text[32];
    snprintf(text, sizeof(text), "%s %d", MONTHS[now->tm_mon], now->tm_year + 1900);
    lv_label_set_text(s_title, text);
    lv_label_set_text(s_trail, "");

    const int first_col = c->first == FIRST_SUNDAY ? 0 : 1;     /* tm_wday of column 0 */
    ui_show(s_head[0], c->week_numbers);
    lv_label_set_text(s_head[0], "Wk");
    for (int i = 0; i < 7; i++) {
        lv_label_set_text(s_head[i + 1], WD2[(i + first_col) % 7]);
    }

    struct tm day1 = date_add(now, 1 - now->tm_mday);
    const int lead = (day1.tm_wday - first_col + 7) % 7;
    const int dim = days_in_month(now->tm_year + 1900, now->tm_mon);
    const int rows = (lead + dim + 6) / 7;
    for (int r = 0; r < ROWS; r++) {
        const bool used = r < rows;
        const struct tm row0 = date_add(&day1, r * 7 - lead);
        /* The row's Monday decides the ISO week, also when the week starts on Sunday. */
        const struct tm monday = date_add(&row0, first_col == 0 ? 1 : 0);
        snprintf(text, sizeof(text), "%d", iso_week(&monday));
        lv_label_set_text(s_cell[r][0], text);
        ui_show(s_cell[r][0], used && c->week_numbers);
        for (int i = 0; i < 7; i++) {
            const struct tm d = date_add(&row0, i);
            const bool in = d.tm_mon == now->tm_mon;
            const bool today = in && d.tm_mday == now->tm_mday;
            snprintf(text, sizeof(text), "%d", d.tm_mday);
            lv_label_set_text(s_cell[r][i + 1], text);
            cell_style(s_cell[r][i + 1], in ? &g_st.text : &g_st.small_muted, today);
            lv_obj_set_style_opa(s_cell[r][i + 1], in ? LV_OPA_COVER : LV_OPA_60, 0);
            ui_show(s_cell[r][i + 1], used);
        }
    }
}

static void show_week(const struct tm *now, const calendar_cfg_t *c)
{
    const int first_col = c->first == FIRST_SUNDAY ? 0 : 1;
    const struct tm start = date_add(now, -((now->tm_wday - first_col + 7) % 7));
    const struct tm last = date_add(&start, 6);
    char text[48];
    if (start.tm_mon == last.tm_mon) {
        snprintf(text, sizeof(text), "%s %d", MONTHS[start.tm_mon], start.tm_year + 1900);
    } else {
        snprintf(text, sizeof(text), "%.3s - %.3s %d", MONTHS[start.tm_mon], MONTHS[last.tm_mon],
                 last.tm_year + 1900);
    }
    lv_label_set_text(s_title, text);
    if (c->week_numbers) {
        snprintf(text, sizeof(text), "WEEK %d", iso_week(now));
    } else {
        text[0] = '\0';
    }
    lv_label_set_text(s_trail, text);

    for (int i = 0; i < 7; i++) {
        const struct tm d = date_add(&start, i);
        const bool today = d.tm_yday == now->tm_yday;
        lv_label_set_text(s_wday[i], WD3[d.tm_wday]);
        snprintf(text, sizeof(text), "%d", d.tm_mday);
        lv_label_set_text(s_wnum[i], text);
        lv_label_set_text(s_wmon[i], MON_SHORT[d.tm_mon]);
        lv_obj_remove_style(s_wtile[i], &g_st.badge, 0);
        lv_obj_remove_style(s_wtile[i], &g_st.btn, 0);
        lv_obj_add_style(s_wtile[i], today ? &g_st.badge : &g_st.btn, 0);
        lv_obj_set_style_radius(s_wtile[i], 16, 0);
        lv_obj_set_style_pad_all(s_wtile[i], 8, 0);
        const lv_style_t *t = today ? &g_st.badge_text : &g_st.text_muted;
        lv_obj_remove_style(s_wday[i], NULL, 0);
        lv_obj_add_style(s_wday[i], t, 0);
        lv_obj_remove_style(s_wmon[i], NULL, 0);
        lv_obj_add_style(s_wmon[i], t, 0);
        lv_obj_remove_style(s_wnum[i], NULL, 0);
        lv_obj_add_style(s_wnum[i], today ? &g_st.badge_text : &g_st.clock_date, 0);
    }
}

static void show(void)
{
    if (!s_grid) {
        return;
    }
    const time_t t = ui_time();
    struct tm now;
    localtime_r(&t, &now);
    settings_read(&s_group, &s_shown);
    ui_show(s_grid, s_shown.view == VIEW_MONTH);
    ui_show(s_week_box, s_shown.view == VIEW_WEEK);
    if (s_shown.view == VIEW_WEEK) {
        show_week(&now, &s_shown);
    } else {
        show_month(&now, &s_shown);
    }
    s_shown_yday = now.tm_yday;
}

static lv_obj_t *calendar_create(lv_obj_t *parent)
{
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_style_pad_gap(card, 6, 0);
    s_trail = ui_card_header(card, IC_SCHEDULE, "", &s_title);

    /* Month: a grid of labels, the first column the week number. */
    s_grid = ui_box(card);
    lv_obj_set_width(s_grid, lv_pct(100));
    lv_obj_set_flex_grow(s_grid, 1);
    static int32_t cols[] = { 44, LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1),
                              LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
    static int32_t rows[] = { 30, CELL_H, CELL_H, CELL_H, CELL_H, CELL_H, CELL_H, LV_GRID_TEMPLATE_LAST };
    lv_obj_set_layout(s_grid, LV_LAYOUT_GRID);
    lv_obj_set_grid_dsc_array(s_grid, cols, rows);
    lv_obj_set_style_pad_row(s_grid, 2, 0);
    for (int i = 0; i < COLS; i++) {
        s_head[i] = ui_label(s_grid, i ? &g_st.heading : &g_st.small_muted, "");
        lv_obj_set_style_text_letter_space(s_head[i], 0, 0);
        lv_obj_set_grid_cell(s_head[i], LV_GRID_ALIGN_CENTER, i, 1, LV_GRID_ALIGN_CENTER, 0, 1);
    }
    for (int r = 0; r < ROWS; r++) {
        for (int i = 0; i < COLS; i++) {
            lv_obj_t *l = lv_label_create(s_grid);
            cell_style(l, i ? &g_st.text : &g_st.small_muted, false);
            if (i) {
                lv_obj_set_size(l, CELL_H, CELL_H);
                lv_obj_set_style_pad_top(l, 4, 0);
            }
            lv_obj_set_grid_cell(l, LV_GRID_ALIGN_CENTER, i, 1, LV_GRID_ALIGN_CENTER, r + 1, 1);
            s_cell[r][i] = l;
        }
    }

    /* Week: seven tiles. */
    s_week_box = ui_row(card);
    lv_obj_set_flex_grow(s_week_box, 1);
    lv_obj_set_style_pad_gap(s_week_box, 10, 0);
    lv_obj_set_flex_align(s_week_box, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    for (int i = 0; i < 7; i++) {
        lv_obj_t *tile = ui_col(s_week_box);
        lv_obj_set_flex_grow(tile, 1);
        lv_obj_set_width(tile, 0);
        lv_obj_set_height(tile, lv_pct(80));
        lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        s_wtile[i] = tile;
        s_wday[i] = ui_label(tile, &g_st.text_muted, "");
        s_wnum[i] = ui_label(tile, &g_st.clock_date, "");
        s_wmon[i] = ui_label(tile, &g_st.text_muted, "");
    }
    show();
    return card;
}

static void calendar_tick(void)
{
    if (!s_grid) {
        return;
    }
    calendar_cfg_t c;
    settings_read(&s_group, &c);
    const time_t t = ui_time();
    struct tm now;
    localtime_r(&t, &now);
    if (now.tm_yday != s_shown_yday || memcmp(&c, &s_shown, sizeof(c)) != 0) {
        show();
    }
}

static void calendar_update(const char *topic, const void *data)
{
    if (strcmp(topic, "time") == 0 || strcmp(topic, "theme") == 0) {
        show();                         /* the week tiles keep style references to re-apply */
    }
}

static const ui_widget_t s_widget = {
    .name = "calendar",
    .title = "Calendar",
    .description = "This month or this week, with week numbers",
    .order = 70,
    .weight = 30,
    .min_w = 500,
    .default_off = true,
    .create = calendar_create,
    .update = calendar_update,
    .tick = calendar_tick,
    .settings = &s_page,
};
UI_WIDGET_REGISTER(s_widget)
