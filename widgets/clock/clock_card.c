/*
 * Clock widget: flip-clock digits, the date and the ISO week. Follows the system time.
 *
 * Topics: "time" (const struct tm *) pins a fixed time (screenshots); NULL follows the clock again.
 *
 * Each digit is a split flap. When it changes, the upper leaf with the old digit falls over
 * the hinge, showing the new digit's upper half behind it, then the lower leaf with the new
 * digit lands over the old lower half. The leaves are halves of the flap scaled vertically
 * towards the hinge (transform_scale_y), so only the flap is redrawn while it turns.
 */

#include <stdio.h>
#include <string.h>

#include "ui_widget.h"

static lv_obj_t *s_date, *s_week;
#define FLAP_W 130
#define FLAP_H 236
#define FALL_MS 200             /* the upper leaf falls (speeding up) */
#define LAND_MS 260             /* the lower leaf lands (slowing down) */

typedef struct {
    lv_obj_t *box;              /* one half of the flap, clipping the digit to it */
    lv_obj_t *digit;
} half_t;

typedef struct {
    half_t top, bot;            /* what the flap shows */
    half_t leaf_top, leaf_bot;  /* the leaf turning over the hinge; hidden at rest */
    char cur;                   /* digit at rest; 0 before the first is shown */
    char next;                  /* digit being flipped to; 0 at rest */
} flap_t;

static flap_t s_flap[4];

/* One half of a flap. The digit is centred in a box the size of the whole flap, placed so
 * that the half shows its own half of it: where one digit centred on the flap would be. */
static half_t make_half(lv_obj_t *f, bool top, const lv_style_t *bg)
{
    half_t h;
    h.box = ui_box(f);
    lv_obj_set_size(h.box, FLAP_W, FLAP_H / 2);
    lv_obj_set_pos(h.box, 0, top ? 0 : FLAP_H / 2);
    lv_obj_add_style(h.box, bg, 0);
    lv_obj_t *whole = ui_box(h.box);
    lv_obj_set_size(whole, FLAP_W, FLAP_H);
    lv_obj_set_pos(whole, 0, top ? 0 : -FLAP_H / 2);
    h.digit = ui_label(whole, &g_st.flap_digit, "0");
    lv_obj_center(h.digit);
    return h;
}

static lv_obj_t *make_flap(lv_obj_t *parent, flap_t *fl)
{
    lv_obj_t *f = ui_box(parent);
    lv_obj_set_size(f, FLAP_W, FLAP_H);
    lv_obj_add_style(f, &g_st.flap, 0);

    fl->top = make_half(f, true, &g_st.flap_top);
    fl->bot = make_half(f, false, &g_st.flap_bottom);
    fl->leaf_top = make_half(f, true, &g_st.flap_top);
    fl->leaf_bot = make_half(f, false, &g_st.flap_bottom);
    lv_obj_set_style_transform_pivot_x(fl->leaf_top.box, FLAP_W / 2, 0);
    lv_obj_set_style_transform_pivot_y(fl->leaf_top.box, FLAP_H / 2, 0);    /* its lower edge */
    lv_obj_set_style_transform_pivot_x(fl->leaf_bot.box, FLAP_W / 2, 0);
    lv_obj_set_style_transform_pivot_y(fl->leaf_bot.box, 0, 0);             /* its upper edge */
    lv_obj_set_hidden(fl->leaf_top.box, true);
    lv_obj_set_hidden(fl->leaf_bot.box, true);

    /* Split line with the hinge pins at both ends, in front of the leaves. */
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

/* ------------------------------------------------------------------ Flip --- */

static void set_digit(const half_t *h, char c)
{
    const char t[2] = { c, 0 };
    lv_label_set_text(h->digit, t);
}

/* Height of a leaf, 0-256 of a half; never 0, which would make the transform degenerate. */
static void leaf_height(const half_t *h, int32_t v)
{
    lv_obj_set_style_transform_scale_y(h->box, LV_MAX(v, 1), 0);
}

static void rest(flap_t *fl, char c)
{
    set_digit(&fl->top, c);
    set_digit(&fl->bot, c);
    lv_obj_set_hidden(fl->leaf_top.box, true);
    lv_obj_set_hidden(fl->leaf_bot.box, true);
    fl->cur = c;
    fl->next = 0;
}

static void fall_exec(void *var, int32_t v)
{
    leaf_height(&((flap_t *)var)->leaf_top, LV_SCALE_NONE - v);
}

static void land_exec(void *var, int32_t v)
{
    leaf_height(&((flap_t *)var)->leaf_bot, v);
}

static void land_done(lv_anim_t *a)
{
    flap_t *fl = lv_anim_get_user_data(a);
    rest(fl, fl->next);
}

static void fall_done(lv_anim_t *a)
{
    flap_t *fl = lv_anim_get_user_data(a);
    lv_obj_set_hidden(fl->leaf_top.box, true);
    leaf_height(&fl->leaf_bot, 0);
    lv_obj_set_hidden(fl->leaf_bot.box, false);

    lv_anim_t b;
    lv_anim_init(&b);
    lv_anim_set_var(&b, fl);
    lv_anim_set_user_data(&b, fl);
    lv_anim_set_exec_cb(&b, land_exec);
    lv_anim_set_values(&b, 0, LV_SCALE_NONE);
    lv_anim_set_duration(&b, LAND_MS);
    lv_anim_set_path_cb(&b, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&b, land_done);
    lv_anim_start(&b);
}

/* Show digit c: at once, or by turning the flap over. */
static void flap_show(flap_t *fl, char c, bool animate)
{
    if (fl->next) {                                 /* still turning: finish that first */
        lv_anim_delete(fl, NULL);
        rest(fl, fl->next);
    }
    if (c == fl->cur) {
        return;
    }
    if (!animate || fl->cur == 0) {
        rest(fl, c);
        return;
    }
    fl->next = c;
    set_digit(&fl->top, c);                         /* behind the falling leaf */
    set_digit(&fl->leaf_top, fl->cur);
    set_digit(&fl->leaf_bot, c);
    leaf_height(&fl->leaf_top, LV_SCALE_NONE);
    lv_obj_set_hidden(fl->leaf_top.box, false);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, fl);
    lv_anim_set_user_data(&a, fl);
    lv_anim_set_exec_cb(&a, fall_exec);
    lv_anim_set_values(&a, 0, LV_SCALE_NONE);
    lv_anim_set_duration(&a, FALL_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
    lv_anim_set_completed_cb(&a, fall_done);
    lv_anim_start(&a);
}

static lv_obj_t *clock_create(lv_obj_t *parent)
{
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(card, 14, 0);

    lv_obj_t *row = ui_row(card);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(row, 8, 0);
    make_flap(row, &s_flap[0]);
    make_flap(row, &s_flap[1]);
    lv_obj_t *colon = ui_box(row);                 /* two dots between hours and minutes */
    lv_obj_set_size(colon, 18, FLAP_H);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *d = ui_box(colon);
        lv_obj_set_size(d, 14, 14);
        lv_obj_align(d, LV_ALIGN_CENTER, 0, i ? 40 : -40);
        lv_obj_add_style(d, &g_st.colon, 0);
    }
    make_flap(row, &s_flap[2]);
    make_flap(row, &s_flap[3]);

    s_date = ui_label(card, &g_st.clock_date, "");
    s_week = ui_label(card, &g_st.heading, "");
    return card;
}

/* animate: turn the flaps whose digit changed (the clock ticking), rather than a jump. */
static void clock_show(const struct tm *tm, bool animate)
{
    static const char *const days[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    static const char *const months[] = { "January", "February", "March", "April", "May", "June", "July",
                                          "August", "September", "October", "November", "December" };
    if (!s_date || !tm) {
        return;
    }
    const int v[4] = { tm->tm_hour / 10, tm->tm_hour % 10, tm->tm_min / 10, tm->tm_min % 10 };
    for (int i = 0; i < 4; i++) {
        flap_show(&s_flap[i], (char)('0' + v[i]), animate);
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

static void show_now(bool animate)
{
    struct tm tm = s_pin;
    if (!s_pinned) {
        const time_t now = time(NULL);
        localtime_r(&now, &tm);
    }
    clock_show(&tm, animate);
}

static void clock_tick(void)
{
    show_now(true);
}

/* Topic "time" (const struct tm *): show this time from now on; NULL: the system time again.
 * Going from one pinned time to another turns the flaps, as if the clock ticked (demos);
 * pinning or unpinning is a jump. */
static void clock_update(const char *topic, const void *data)
{
    if (strcmp(topic, "time") == 0) {
        const bool tick = s_pinned && data != NULL;
        s_pinned = data != NULL;
        if (data) {
            s_pin = *(const struct tm *)data;
        }
        show_now(tick);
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
