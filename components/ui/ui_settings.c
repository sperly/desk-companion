/*
 * Touch settings. Full-screen sheets over the pages:
 *
 *   settings  theme, brightness, a card for every widget with a settings page, and the
 *             dashboard card. Opened by the gear button.
 *   widget    a widget's settings sheet: generated from its settings group (text fields
 *             with a keyboard, - / + steppers, Save and the page's own buttons), or the
 *             widget's own sheet (ui_settings_page_t.open).
 *   widgets   which compiled-in widgets are on the dashboard, and a layout reset.
 *   background  the background image of the current theme, from the files the host lists.
 *
 * Values are read and written through the settings registry; the device applies them
 * with its own listeners. Everything uses the shared styles, so it restyles with the
 * theme like the rest.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui_internal.h"

#define SCREEN_W        1920
#define SCREEN_H        480
#define MARGIN          UI_SHEET_MARGIN
#define MAX_THEMES      8
#define MAX_SHEETS      16
#define MAX_PAGES       16              /* cards with a sheet on the settings screen */
#define BRIGHT_MIN      10
#define BRIGHT_MAX      100
#define BRIGHT_STEP     10
#define FORM_W          776             /* left column of a generated sheet */
#define FORM_TOP        104             /* below the back button and heading */
#define FORM_FIELDS     4
#define FORM_STEPS      4
#define MSG_SHOW_MS     5000            /* an action's message hides the status line this long */
#define CARDS_FIT       6               /* cards in a row that share the screen width */
#define CARD_W          340             /* card width in a row with more, which scrolls */

#define C(x) lv_color_hex(x)

static ui_host_t s_host;
static lv_obj_t *s_screen;
static lv_obj_t *s_sheets[MAX_SHEETS];
static int s_sheet_n;

static lv_obj_t *s_settings;
static lv_obj_t *s_tiles[MAX_THEMES];
static lv_obj_t *s_bg_value;            /* the background tile's file name */

/* Background sheet: "None" and the image files, for the current theme. */
#define BG_FILES_MAX 32
static lv_obj_t *s_bg_sheet, *s_bg_list, *s_bg_title, *s_bg_status;
static char s_bg_files[BG_FILES_MAX][UI_BG_NAME_MAX];
static lv_obj_t *s_bg_tiles[BG_FILES_MAX + 1];  /* [0] = None */
static int s_bg_n;
static lv_obj_t *s_bar, *s_bright_value;

/* A card on the settings screen (a core page or a widget's), and its generated sheet
 * (NULL with a custom one). */
typedef struct form form_t;
static struct {
    const char *name, *title;
    const ui_settings_page_t *pg;
    lv_obj_t *value, *status, *btn_label;
    form_t *form;
} s_pages[MAX_PAGES];
static int s_page_n;

typedef struct {
    const setting_def_t *def;
    lv_obj_t *value, *plus;
    form_t *form;
} stepper_t;

/* An ENUM shown as pictures (ui_settings_page_t.draw_choice): one tile per choice. */
#define CHOICE_MAX 8
typedef struct {
    const setting_def_t *def;
    lv_obj_t *tile[CHOICE_MAX];
    int n;
    form_t *form;
} choice_t;

struct form {
    const ui_settings_page_t *pg;
    lv_obj_t *sheet, *kb, *status, *info, *target;
    lv_obj_t *fields[FORM_FIELDS];
    const setting_def_t *fdefs[FORM_FIELDS];
    int nfields;
    stepper_t steps[FORM_STEPS];
    int nsteps;
    choice_t choice;            /* one ENUM as pictures, if the page draws one */
    int32_t step_rows[FORM_STEPS + 1];
    bool upper;
    uint32_t msg_until;         /* lv_tick until which an action's message stays */
};

/* Dashboard card and the widgets sheet. */
#define WIDGETS_MAX 24
static lv_obj_t *s_widgets, *s_dash_value, *s_widgets_msg;
static struct {
    lv_obj_t *card, *btn, *btn_label;
} s_wrows[WIDGETS_MAX];
static uint32_t s_widgets_msg_until;

void ui_set_host(const ui_host_t *host)
{
    s_host = *host;
}

const ui_host_t *ui_host(void)
{
    return &s_host;
}

/* ============================================================== Helpers == */

static lv_obj_t *plain_box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

/* A large symbol for +/- (the icon fonts only hold icons, so this uses the text font). */
static lv_obj_t *big_symbol(lv_obj_t *parent, const char *text)
{
    lv_obj_t *l = ui_label(parent, &g_st.text_strong, text);
    lv_obj_set_style_text_font(l, ui_font(UI_SANS, UI_BOLD, 48), 0);
    return l;
}

/* A card that is as tall as its content (the default card is 100 % of its parent). */
/* A row that scrolls sideways with a finger. It must be clickable:
 * LVGL starts a drag on the object the press lands on (the cards are not clickable),
 * otherwise the press goes to the sheet behind and nothing scrolls. */
static void scroll_row(lv_obj_t *row)
{
    lv_obj_add_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(row, LV_DIR_HOR);
    lv_obj_set_scroll_snap_x(row, LV_SCROLL_SNAP_NONE);     /* snapping parks the last card at the left */
    lv_obj_set_scrollbar_mode(row, LV_SCROLLBAR_MODE_ACTIVE);
    lv_obj_add_style(row, &g_st.divider, LV_PART_SCROLLBAR);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLL_ELASTIC);
}

static lv_obj_t *card(lv_obj_t *parent)
{
    lv_obj_t *c = ui_card_create(parent);
    lv_obj_set_height(c, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(c, 16, 0);
    return c;
}

static bool expired(uint32_t until)
{
    return (int32_t)(lv_tick_get() - until) >= 0;
}

/* ================================================================ Sheets == */

static void sheet_hide(lv_obj_t *s)
{
    lv_obj_add_flag(s, LV_OBJ_FLAG_HIDDEN);
}

static bool sheet_visible(lv_obj_t *s)
{
    return s && !lv_obj_has_flag(s, LV_OBJ_FLAG_HIDDEN);
}

/* A full-screen sheet. It is clickable so that touches and swipes do not reach the pages below. */
static lv_obj_t *sheet_new(void)
{
    lv_obj_t *s = plain_box(s_screen ? s_screen : lv_screen_active());
    lv_obj_add_style(s, &g_st.screen, 0);
    lv_obj_set_size(s, SCREEN_W, SCREEN_H);
    lv_obj_add_flag(s, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s, LV_OBJ_FLAG_HIDDEN);
    if (s_sheet_n < MAX_SHEETS) {
        s_sheets[s_sheet_n++] = s;
    }
    return s;
}

static void back_cb(lv_event_t *e)
{
    (void)e;
    ui_settings_open();
}

lv_obj_t *ui_sheet_create(const char *title)
{
    lv_obj_t *s = sheet_new();
    lv_obj_t *back = ui_button(s, 64, 64, &g_st.btn);
    lv_obj_set_pos(back, MARGIN, MARGIN);
    ui_icon(back, &g_st.btn_icon, false, IC_CHEVRON_LEFT);
    lv_obj_add_event_cb(back, back_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *t = ui_label(s, &g_st.heading, title ? title : "");
    lv_obj_set_pos(t, MARGIN + 84, MARGIN + 22);
    return s;
}

void ui_close_sheets(void)
{
    for (int i = 0; i < s_sheet_n; i++) {
        sheet_hide(s_sheets[i]);
    }
}

void ui_sheet_open(lv_obj_t *sheet)
{
    ui_close_sheets();
    if (sheet) {
        lv_obj_remove_flag(sheet, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(sheet);
    }
}

/* ================================================================ Actions == */

static void open_page(int idx);
static void open_widgets(void);
static void open_backgrounds(void);
static void widgets_refresh(void);
static void dashboard_refresh(void);
static void pages_refresh(void);

static void close_settings_cb(lv_event_t *e)
{
    (void)e;
    sheet_hide(s_settings);
}

static void tile_cb(lv_event_t *e)
{
    const int idx = (int)(intptr_t)lv_event_get_user_data(e);
    /* The device's listener on ui.theme switches the theme. */
    settings_set_value("ui.theme", ui_theme_name(idx));
    ui_settings_refresh();
}

static void background_tile_cb(lv_event_t *e)
{
    (void)e;
    open_backgrounds();
}

static void brightness_cb(lv_event_t *e)
{
    const int delta = (int)(intptr_t)lv_event_get_user_data(e);
    int v = (int)settings_get_int("display.brightness", 60) + delta;
    if (v < BRIGHT_MIN) v = BRIGHT_MIN;
    if (v > BRIGHT_MAX) v = BRIGHT_MAX;
    char text[8];
    snprintf(text, sizeof(text), "%d", v);
    settings_set_value("display.brightness", text);
    ui_settings_refresh();
}

static void open_settings_cb(lv_event_t *e)
{
    (void)e;
    ui_settings_open();
}

/* ============================================================ Settings sheet == */

static void build_theme_card(lv_obj_t *parent)
{
    lv_obj_t *c = card(parent);
    lv_obj_set_width(c, lv_pct(100));
    ui_label(c, &g_st.heading, "THEME");

    lv_obj_t *row = ui_row(c);
    lv_obj_set_style_pad_gap(row, 14, 0);

    const int n = ui_theme_count() < MAX_THEMES ? ui_theme_count() : MAX_THEMES;
    for (int i = 0; i < n; i++) {
        const ui_theme_t *t = ui_theme_at(i);

        /* Each tile shows its own theme's colours, whichever theme is active. */
        lv_obj_t *tile = plain_box(row);
        lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_flex_grow(tile, 1);
        lv_obj_set_height(tile, 96);
        lv_obj_set_style_radius(tile, t->card_radius ? 16 : 0, 0);
        lv_obj_set_style_bg_color(tile, C(t->bg), 0);
        lv_obj_set_style_bg_grad_color(tile, C(t->bg2), 0);
        lv_obj_set_style_bg_grad_dir(tile, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(tile, 2, 0);          /* colour and width follow the selection */
        lv_obj_set_style_border_color(tile, C(t->divider), 0);
        lv_obj_add_event_cb(tile, tile_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_tiles[i] = tile;

        lv_obj_t *name = lv_label_create(tile);
        lv_label_set_text(name, ui_theme_name(i));
        lv_obj_set_style_text_font(name, ui_font(t->family, UI_BOLD, 26), 0);
        lv_obj_set_style_text_color(name, C(t->text), 0);
        lv_obj_align(name, LV_ALIGN_TOP_LEFT, 14, 10);

        lv_obj_t *dots = plain_box(tile);
        lv_obj_set_size(dots, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(dots, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_gap(dots, 8, 0);
        lv_obj_align(dots, LV_ALIGN_BOTTOM_LEFT, 14, -12);
        const uint32_t swatch[3] = { t->accent, t->accent2, t->text };
        for (int k = 0; k < 3; k++) {
            lv_obj_t *d = plain_box(dots);
            lv_obj_set_size(d, 22, 22);
            lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(d, C(swatch[k]), 0);
            lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        }
    }

    /* The current theme's background image. */
    lv_obj_t *bg = plain_box(row);
    lv_obj_add_style(bg, &g_st.btn, 0);
    lv_obj_add_flag(bg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(bg, 230, 96);
    lv_obj_set_style_radius(bg, 16, 0);
    lv_obj_set_style_pad_hor(bg, 14, 0);
    lv_obj_set_style_pad_ver(bg, 10, 0);
    lv_obj_set_flex_flow(bg, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(bg, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_add_event_cb(bg, background_tile_cb, LV_EVENT_CLICKED, NULL);
    ui_label(bg, &g_st.heading, "BACKGROUND");
    s_bg_value = ui_one_line(bg, &g_st.text_strong, "");
}

static void build_brightness_card(lv_obj_t *parent)
{
    lv_obj_t *c = card(parent);
    lv_obj_set_flex_grow(c, 1);

    lv_obj_t *head = ui_row(c);
    ui_label(head, &g_st.heading, "BRIGHTNESS");
    lv_obj_t *gap = plain_box(head);
    lv_obj_set_flex_grow(gap, 1);
    lv_obj_set_height(gap, 1);
    s_bright_value = ui_label(head, &g_st.text_strong, "");

    lv_obj_t *ctl = ui_row(c);
    lv_obj_set_style_pad_gap(ctl, 16, 0);
    lv_obj_set_flex_align(ctl, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *minus = ui_button(ctl, 72, 72, &g_st.btn);
    big_symbol(minus, "-");
    lv_obj_add_event_cb(minus, brightness_cb, LV_EVENT_CLICKED, (void *)(intptr_t)-BRIGHT_STEP);

    s_bar = lv_bar_create(ctl);
    lv_obj_set_flex_grow(s_bar, 1);
    lv_obj_set_height(s_bar, 22);
    lv_bar_set_range(s_bar, BRIGHT_MIN, BRIGHT_MAX);
    lv_obj_add_style(s_bar, &g_st.bar_bg, LV_PART_MAIN);
    lv_obj_add_style(s_bar, &g_st.bar_ind, LV_PART_INDICATOR);

    lv_obj_t *plus = ui_button(ctl, 72, 72, &g_st.btn);
    big_symbol(plus, "+");
    lv_obj_add_event_cb(plus, brightness_cb, LV_EVENT_CLICKED, (void *)(intptr_t)BRIGHT_STEP);
}

static void page_card_cb(lv_event_t *e)
{
    open_page((int)(intptr_t)lv_event_get_user_data(e));
}

static void build_page_card(lv_obj_t *parent, int idx)
{
    const ui_settings_page_t *pg = s_pages[idx].pg;
    lv_obj_t *c = card(parent);

    lv_obj_t *head = ui_row(c);
    lv_obj_set_style_pad_gap(head, 12, 0);
    ui_label(head, &g_st.heading, pg->title ? pg->title : s_pages[idx].title);
    lv_obj_t *st = ui_label(head, &g_st.small_muted, "");
    /* One line: a long status ends in "..." instead of wrapping and pushing the button down. */
    lv_label_set_long_mode(st, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(st, lv_font_get_line_height(lv_obj_get_style_text_font(st, LV_PART_MAIN)));
    lv_obj_set_flex_grow(st, 1);
    lv_obj_set_style_text_align(st, LV_TEXT_ALIGN_RIGHT, 0);
    s_pages[idx].status = st;

    s_pages[idx].value = ui_one_line(c, &g_st.text_strong, "");

    lv_obj_t *b = ui_button(c, lv_pct(100), 56, &g_st.btn_primary);
    s_pages[idx].btn_label = ui_label(b, &g_st.badge_text, "");
    lv_obj_add_event_cb(b, page_card_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
}

static void dashboard_card_cb(lv_event_t *e)
{
    (void)e;
    open_widgets();
}

static void build_dashboard_card(lv_obj_t *parent)
{
    lv_obj_t *c = card(parent);
    ui_label(c, &g_st.heading, "DASHBOARD");
    s_dash_value = ui_one_line(c, &g_st.text_strong, "");

    lv_obj_t *b = ui_button(c, lv_pct(100), 56, &g_st.btn_primary);
    ui_label(b, &g_st.badge_text, "Choose widgets");
    lv_obj_add_event_cb(b, dashboard_card_cb, LV_EVENT_CLICKED, NULL);
}

static void build_settings(lv_obj_t *s)
{
    lv_obj_set_flex_flow(s, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(s, MARGIN, 0);
    lv_obj_set_style_pad_gap(s, 14, 0);

    /* Close where the sheets have their back button. */
    lv_obj_t *head = ui_row(s);
    lv_obj_set_style_pad_gap(head, 20, 0);
    lv_obj_t *close = ui_button(head, 64, 64, &g_st.btn);
    ui_icon(close, &g_st.btn_icon, false, IC_CLOSE);
    lv_obj_add_event_cb(close, close_settings_cb, LV_EVENT_CLICKED, NULL);
    ui_label(head, &g_st.title_big, "Settings");

    build_theme_card(s);

    lv_obj_t *row = ui_row(s);
    lv_obj_set_style_pad_gap(row, 16, 0);
    build_brightness_card(row);
    build_dashboard_card(row);          /* first, so it stays in view without scrolling */
    for (int i = 0; i < s_page_n; i++) {
        build_page_card(row, i);
    }

    /* A grid, so the cards stretch to the tallest one in every theme. Up to CARDS_FIT
     * cards share the width; more get a fixed width and the row scrolls sideways. */
    static int32_t cols[MAX_PAGES + 3];
    static const int32_t rows[] = { LV_GRID_CONTENT, LV_GRID_TEMPLATE_LAST };
    const int n = (int)lv_obj_get_child_count(row);
    int ncol = 0;
    for (int i = 0; i < n && ncol < MAX_PAGES + 2; i++) {
        lv_obj_set_grid_cell(lv_obj_get_child(row, i), LV_GRID_ALIGN_STRETCH, ncol, 1, LV_GRID_ALIGN_STRETCH, 0, 1);
        cols[ncol++] = n <= CARDS_FIT ? LV_GRID_FR(1) : CARD_W;
    }
    cols[ncol] = LV_GRID_TEMPLATE_LAST;
    lv_obj_set_layout(row, LV_LAYOUT_GRID);
    lv_obj_set_grid_dsc_array(row, cols, rows);
    if (n > CARDS_FIT) {
        lv_obj_set_width(row, lv_pct(100));
        scroll_row(row);
    }
}

/* ========================================================= Generated sheets == */

/* Text of a field without leading and trailing spaces. */
static void field_text(lv_obj_t *ta, char *out, size_t n)
{
    const char *s = lv_textarea_get_text(ta);
    while (*s == ' ') s++;
    snprintf(out, n, "%s", s);
    size_t l = strlen(out);
    while (l > 0 && out[l - 1] == ' ') out[--l] = '\0';
}

static const char *label_of(const setting_def_t *d)
{
    return d->label ? d->label : d->key;
}

/* A message from the last action shows instead of the page's status for a while. */
static void form_msg(form_t *f, const char *text)
{
    lv_label_set_text(f->status, text);
    f->msg_until = lv_tick_get() + MSG_SHOW_MS;
}

static void form_status_refresh(form_t *f)
{
    if (!expired(f->msg_until)) {
        return;
    }
    char st[96] = "";
    if (f->pg->status) {
        f->pg->status(st, sizeof(st));
    }
    lv_label_set_text(f->status, st);
    if (f->info && f->pg->info) {
        f->pg->info(st, sizeof(st));
        lv_label_set_text(f->info, st);
    }
}

/* The field that receives the keys has an accent border and the cursor. */
static void form_focus(form_t *f, lv_obj_t *ta)
{
    f->target = ta;
    for (int i = 0; i < f->nfields; i++) {
        lv_obj_t *o = f->fields[i];
        if (o == ta) {
            lv_obj_set_style_border_color(o, C(ui_theme_current()->accent), 0);
            lv_obj_set_style_border_width(o, 3, 0);
            lv_obj_remove_local_style_prop(o, LV_STYLE_OPA, LV_PART_CURSOR);
            lv_obj_add_state(o, LV_STATE_FOCUSED);
        } else {
            lv_obj_remove_local_style_prop(o, LV_STYLE_BORDER_COLOR, 0);
            lv_obj_remove_local_style_prop(o, LV_STYLE_BORDER_WIDTH, 0);
            lv_obj_set_style_opa(o, LV_OPA_TRANSP, LV_PART_CURSOR);   /* LVGL draws it even unfocused */
            lv_obj_remove_state(o, LV_STATE_FOCUSED);
        }
    }
}

static void field_cb(lv_event_t *e)
{
    form_focus(lv_event_get_user_data(e), lv_event_get_target(e));
}

/* ---- Steppers: a number, a choice or on/off, changed with - and +, saved at once ---- */

static void stepper_show(stepper_t *st)
{
    char v[48], text[64];
    if (settings_get_value(st->def->key, v, sizeof(v), false) != ESP_OK) {
        v[0] = '\0';
    }
    snprintf(text, sizeof(text), "%s%s", v[0] ? v : "-",
             st->def->type == SETTING_INT && st->def->unit ? st->def->unit : "");
    lv_label_set_text(st->value, text);
}

static void choice_show(choice_t *c);

static void stepper_cb(lv_event_t *e)
{
    stepper_t *st = lv_event_get_user_data(e);
    const setting_def_t *d = st->def;
    const bool up = lv_event_get_target(e) == st->plus;
    int32_t v = settings_get_int(d->key, d->def_int);
    if (d->type == SETTING_BOOL) {
        v = !v;
    } else if (d->type == SETTING_ENUM) {
        v = up ? (v >= d->max ? d->min : v + 1) : (v <= d->min ? d->max : v - 1);    /* wraps */
    } else {
        const int32_t step = d->step > 0 ? d->step : 1;
        v += up ? step : -step;
        v = v < d->min ? d->min : v > d->max ? d->max : v;
    }
    char next[16];
    snprintf(next, sizeof(next), "%ld", (long)v);
    settings_set_value(d->key, next);
    stepper_show(st);
    if (st->form->choice.def) {
        choice_show(&st->form->choice);
    }
}

/* One row of the steppers grid: label, -, value, +. */
static void stepper(lv_obj_t *grid, int row, stepper_t *st)
{
    lv_obj_t *l = ui_label(grid, &g_st.text_muted, label_of(st->def));
    lv_obj_set_grid_cell(l, LV_GRID_ALIGN_START, 0, 1, LV_GRID_ALIGN_CENTER, row, 1);
    lv_obj_t *minus = ui_button(grid, 56, 56, &g_st.btn);
    big_symbol(minus, "-");
    lv_obj_set_grid_cell(minus, LV_GRID_ALIGN_CENTER, 1, 1, LV_GRID_ALIGN_CENTER, row, 1);
    lv_obj_add_event_cb(minus, stepper_cb, LV_EVENT_CLICKED, st);
    st->value = ui_label(grid, &g_st.text_strong, "");
    lv_obj_set_style_text_align(st->value, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_grid_cell(st->value, LV_GRID_ALIGN_STRETCH, 2, 1, LV_GRID_ALIGN_CENTER, row, 1);
    st->plus = ui_button(grid, 56, 56, &g_st.btn);
    big_symbol(st->plus, "+");
    lv_obj_set_grid_cell(st->plus, LV_GRID_ALIGN_CENTER, 3, 1, LV_GRID_ALIGN_CENTER, row, 1);
    lv_obj_add_event_cb(st->plus, stepper_cb, LV_EVENT_CLICKED, st);
}

/* ---- Choices drawn as pictures ---- */

static void choice_show(choice_t *c)
{
    const int32_t v = settings_get_int(c->def->key, c->def->def_int);
    const ui_theme_t *t = ui_theme_current();
    for (int i = 0; i < c->n; i++) {
        const bool on = c->def->min + i == v;
        lv_obj_set_style_border_width(c->tile[i], on ? 4 : 2, 0);
        lv_obj_set_style_border_color(c->tile[i], C(on ? t->accent : t->divider), 0);
        lv_obj_invalidate(c->tile[i]);          /* the pictures may follow other settings */
    }
}

static void choice_draw_cb(lv_event_t *e)
{
    lv_obj_t *tile = lv_event_get_target(e);
    choice_t *c = lv_event_get_user_data(e);
    lv_area_t a;
    lv_obj_get_coords(tile, &a);
    lv_area_increase(&a, -10, -10);
    c->form->pg->draw_choice(c->def->key, c->def->min + (int)lv_obj_get_index(tile), lv_event_get_layer(e), &a);
}

static void choice_cb(lv_event_t *e)
{
    lv_obj_t *tile = lv_event_get_target(e);
    choice_t *c = lv_event_get_user_data(e);
    char v[16];
    snprintf(v, sizeof(v), "%ld", (long)(c->def->min + (int32_t)lv_obj_get_index(tile)));
    settings_set_value(c->def->key, v);
    choice_show(c);
}

static void choices(lv_obj_t *row, choice_t *c)
{
    int n = (int)(c->def->max - c->def->min + 1);
    c->n = n < CHOICE_MAX ? n : CHOICE_MAX;
    const int32_t gap = 12;
    int32_t size = (FORM_W - (c->n - 1) * gap) / c->n;
    size = size > 150 ? 150 : size;
    lv_obj_set_style_pad_gap(row, gap, 0);
    for (int i = 0; i < c->n; i++) {
        lv_obj_t *tile = plain_box(row);
        lv_obj_add_style(tile, &g_st.card, 0);
        lv_obj_set_style_pad_all(tile, 0, 0);
        lv_obj_set_style_radius(tile, 16, 0);
        lv_obj_set_size(tile, size, size);
        lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(tile, choice_draw_cb, LV_EVENT_DRAW_MAIN_END, c);
        lv_obj_add_event_cb(tile, choice_cb, LV_EVENT_CLICKED, c);
        c->tile[i] = tile;
    }
}

/* ---- Keyboard ---- */

/* Full keyboard for addresses, passwords and ids. 5 rows; index comments are for the widths. */
static const char *const KB_LOWER[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "Del", "\n",     /* 0-10 */
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",            /* 11-20 */
    "a", "s", "d", "f", "g", "h", "j", "k", "l", "@", "\n",            /* 21-30 */
    "ABC", "z", "x", "c", "v", "b", "n", "m", ".", "_", "-", "\n",     /* 31-41 */
    "+", " ", "Save", "",                                              /* 42-44 */
};
static const char *const KB_UPPER[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "Del", "\n",
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "@", "\n",
    "abc", "Z", "X", "C", "V", "B", "N", "M", ".", "_", "-", "\n",
    "+", " ", "Save", "",
};

static void kb_set_map(lv_obj_t *kb, bool upper)
{
    lv_buttonmatrix_set_map(kb, upper ? KB_UPPER : KB_LOWER);
    lv_buttonmatrix_set_button_width(kb, 10, 2);    /* Del */
    lv_buttonmatrix_set_button_width(kb, 31, 2);    /* ABC / abc */
    lv_buttonmatrix_set_button_width(kb, 43, 6);    /* space */
    lv_buttonmatrix_set_button_width(kb, 44, 3);    /* Save */
}

static void form_save(form_t *f);

static void form_key_cb(lv_event_t *e)
{
    form_t *f = lv_event_get_user_data(e);
    lv_obj_t *kb = lv_event_get_target(e);
    const uint32_t id = lv_buttonmatrix_get_selected_button(kb);
    const char *t = id == LV_BUTTONMATRIX_BUTTON_NONE ? NULL : lv_buttonmatrix_get_button_text(kb, id);
    if (!t) {
        return;
    }
    if (strcmp(t, "ABC") == 0 || strcmp(t, "abc") == 0) {
        f->upper = !f->upper;
        kb_set_map(kb, f->upper);
    } else if (strcmp(t, "Save") == 0) {
        form_save(f);
    } else if (f->target) {
        if (strcmp(t, "Del") == 0) {
            lv_textarea_delete_char(f->target);
        } else {
            lv_textarea_add_text(f->target, t);
        }
        lv_obj_add_state(f->target, LV_STATE_FOCUSED);   /* the key press may have taken it */
    }
}

/* ---- Load, save, clear, import ---- */

static void form_load(form_t *f)
{
    for (int i = 0; i < f->nfields; i++) {
        const setting_def_t *d = f->fdefs[i];
        if (d->flags & SETTING_SECRET) {
            lv_textarea_set_text(f->fields[i], "");
            lv_textarea_set_placeholder_text(f->fields[i], settings_is_set(d->key)
                                             ? "Saved. Type a new one to replace it."
                                             : d->hint ? d->hint : "");
        } else {
            char v[400] = "";
            settings_get_value(d->key, v, sizeof(v), true);
            lv_textarea_set_text(f->fields[i], v);
        }
    }
    for (int i = 0; i < f->nsteps; i++) {
        stepper_show(&f->steps[i]);
    }
    if (f->choice.def) {
        choice_show(&f->choice);
    }
    if (f->nfields) {
        form_focus(f, f->fields[0]);        /* tap another field to change it */
    }
}

static void form_save(form_t *f)
{
    char text[FORM_FIELDS][400];
    for (int i = 0; i < f->nfields; i++) {
        const setting_def_t *d = f->fdefs[i];
        field_text(f->fields[i], text[i], sizeof(text[i]));
        const bool keep_secret = (d->flags & SETTING_SECRET) && !text[i][0];
        char msg[96];
        if ((d->flags & SETTING_REQUIRED) && !text[i][0] && !(keep_secret && settings_is_set(d->key))) {
            snprintf(msg, sizeof(msg), "Type the %s.", label_of(d));
            form_msg(f, msg);
            form_focus(f, f->fields[i]);
            return;
        }
        const char *refused = keep_secret || !f->pg->check ? NULL : f->pg->check(d->key, text[i]);
        if (refused) {
            form_msg(f, refused);
            form_focus(f, f->fields[i]);
            return;
        }
    }
    /* Secrets first, so a service woken by the other changes finds them in place. */
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < f->nfields; i++) {
            const setting_def_t *d = f->fdefs[i];
            const bool secret = (d->flags & SETTING_SECRET) != 0;
            if (secret != (pass == 0) || (secret && !text[i][0])) {
                continue;
            }
            char now[400] = "";
            settings_get_value(d->key, now, sizeof(now), true);
            if (strcmp(now, text[i]) == 0) {
                continue;
            }
            if (settings_set_value(d->key, text[i]) != ESP_OK) {
                char msg[96];
                snprintf(msg, sizeof(msg), "%s not accepted.", label_of(d));
                form_msg(f, msg);
                form_focus(f, f->fields[i]);
                return;
            }
        }
    }
    form_load(f);
    form_msg(f, f->pg->saved ? f->pg->saved() : "Saved.");
}

static void form_save_cb(lv_event_t *e)
{
    form_save(lv_event_get_user_data(e));
}

static void form_clear_cb(lv_event_t *e)
{
    form_t *f = lv_event_get_user_data(e);
    for (const char *const *k = f->pg->clear_keys; k && *k; k++) {
        settings_unset(*k);
    }
    form_load(f);
    form_msg(f, f->pg->cleared ? f->pg->cleared : "Cleared.");
}

/* Import DESK.CFG from the uSD card. One file may set several widgets' settings. */
static void form_import_cb(lv_event_t *e)
{
    form_t *f = lv_event_get_user_data(e);
    char msg[96] = "Import is not available.";
    if (s_host.import_sd_config) {
        s_host.import_sd_config(msg, sizeof(msg));
    }
    form_load(f);
    form_msg(f, msg);
}

/* ---- Building a sheet from a settings group ---- */

static void form_label(lv_obj_t *col, const char *text, int32_t y)
{
    lv_obj_t *l = ui_label(col, &g_st.small_muted, text);
    lv_obj_set_pos(l, 0, y);
}

static lv_obj_t *form_button(lv_obj_t *row, int32_t w, bool primary, const char *text, lv_event_cb_t cb,
                             void *user_data)
{
    lv_obj_t *b = ui_button(row, w, 56, primary ? &g_st.btn_primary : &g_st.btn);
    ui_label(b, primary ? &g_st.badge_text : &g_st.text_strong, text);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
    return b;
}

static lv_obj_t *form_row(lv_obj_t *col, int32_t y)
{
    lv_obj_t *r = ui_row(col);
    lv_obj_set_pos(r, 0, y);
    lv_obj_set_width(r, FORM_W);
    lv_obj_set_style_pad_gap(r, 12, 0);
    return r;
}

static form_t *build_form(const ui_settings_page_t *pg, const char *title)
{
    const settings_group_t *g = settings_group_find(pg->group);
    form_t *f = calloc(1, sizeof(*f));
    if (!f) {
        return NULL;
    }
    f->pg = pg;
    f->sheet = ui_sheet_create(pg->title ? pg->title : title);

    /* Left column; scrolls if a group has more than fits. */
    lv_obj_t *col = plain_box(f->sheet);
    lv_obj_set_pos(col, MARGIN, FORM_TOP);
    lv_obj_set_size(col, FORM_W, SCREEN_H - FORM_TOP);
    lv_obj_add_flag(col, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(col, LV_SCROLLBAR_MODE_AUTO);

    int32_t y = 0;
    for (size_t i = 0; g && i < g->count; i++) {
        const setting_def_t *d = &g->defs[i];
        if ((d->flags & SETTING_HIDDEN) || d->type != SETTING_STR || f->nfields >= FORM_FIELDS) {
            continue;
        }
        form_label(col, label_of(d), y);
        lv_obj_t *ta = ui_text_field(col);
        lv_obj_set_pos(ta, 0, y + 24);
        lv_obj_set_size(ta, FORM_W, 60);
        lv_textarea_set_max_length(ta, (uint32_t)d->max);
        if (d->flags & SETTING_SECRET) {
            lv_textarea_set_password_bullet(ta, "*");
            lv_textarea_set_password_mode(ta, true);
        } else if (d->hint) {
            lv_textarea_set_placeholder_text(ta, d->hint);
        }
        lv_obj_add_event_cb(ta, field_cb, LV_EVENT_CLICKED, f);
        f->fdefs[f->nfields] = d;
        f->fields[f->nfields++] = ta;
        y += 96;
    }

    if (pg->info) {
        form_label(col, pg->info_label ? pg->info_label : "", y);
        f->info = ui_one_line(col, &g_st.text_strong, "");
        lv_obj_set_pos(f->info, 0, y + 24);
        y += 56;
    }
    if (pg->help) {
        lv_obj_t *help = ui_label(col, &g_st.small_muted, pg->help);
        lv_label_set_long_mode(help, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_pos(help, 0, y);
        lv_obj_set_width(help, FORM_W);
        lv_obj_update_layout(help);
        y += lv_obj_get_height(help) + 2;
    }

    f->status = ui_one_line(col, &g_st.small_muted, "");
    lv_obj_set_pos(f->status, 0, y);
    y += 30;

    /* An ENUM the page draws: a row of pictures, above the steppers. */
    for (size_t i = 0; g && pg->draw_choice && i < g->count && !f->choice.def; i++) {
        const setting_def_t *d = &g->defs[i];
        if (!(d->flags & SETTING_HIDDEN) && d->type == SETTING_ENUM && pg->draw_choice(d->key, 0, NULL, NULL)) {
            form_label(col, label_of(d), y);
            lv_obj_t *row = form_row(col, y + 28);
            f->choice.def = d;
            f->choice.form = f;
            choices(row, &f->choice);
            lv_obj_update_layout(row);
            y += 28 + lv_obj_get_height(row) + 16;
        }
    }

    /* Steppers in a grid: label, -, value, + line up from row to row. */
    static const int32_t step_cols[] = { LV_GRID_CONTENT, 56, 180, 56, LV_GRID_TEMPLATE_LAST };
    lv_obj_t *steps = NULL;
    for (size_t i = 0; g && i < g->count; i++) {
        const setting_def_t *d = &g->defs[i];
        if ((d->flags & SETTING_HIDDEN) || d->type == SETTING_STR || d == f->choice.def ||
            f->nsteps >= FORM_STEPS) {
            continue;
        }
        if (!steps) {
            steps = plain_box(col);
            lv_obj_set_pos(steps, 0, y);
            lv_obj_set_size(steps, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
            lv_obj_set_style_pad_column(steps, 12, 0);
            lv_obj_set_style_pad_row(steps, 12, 0);
        }
        f->step_rows[f->nsteps] = LV_GRID_CONTENT;
        f->steps[f->nsteps].def = d;
        f->steps[f->nsteps].form = f;
        stepper(steps, f->nsteps, &f->steps[f->nsteps]);
        f->nsteps++;
    }
    if (steps) {
        f->step_rows[f->nsteps] = LV_GRID_TEMPLATE_LAST;
        lv_obj_set_grid_dsc_array(steps, step_cols, f->step_rows);
        lv_obj_set_layout(steps, LV_LAYOUT_GRID);
        lv_obj_update_layout(steps);
        y += lv_obj_get_height(steps) + 12;
    }

    lv_obj_t *btns = form_row(col, y);
    if (f->nfields) {
        form_button(btns, 160, true, "Save", form_save_cb, f);
    }
    if (pg->sd_import) {
        form_button(btns, 300, false, "Import from SD card", form_import_cb, f);
    }
    if (pg->clear_label && pg->clear_keys) {
        form_button(btns, 260, false, pg->clear_label, form_clear_cb, f);
    }

    if (f->nfields) {
        lv_obj_t *kb = lv_buttonmatrix_create(f->sheet);
        lv_obj_set_pos(kb, 820, MARGIN);
        lv_obj_set_size(kb, SCREEN_W - 820 - MARGIN, SCREEN_H - 2 * MARGIN);
        lv_obj_remove_flag(kb, LV_OBJ_FLAG_CLICK_FOCUSABLE);   /* keep the field focused */
        kb_set_map(kb, false);
        ui_keyboard_style(kb);
        lv_obj_add_event_cb(kb, form_key_cb, LV_EVENT_VALUE_CHANGED, f);
        f->kb = kb;
    }
    return f;
}

static void open_page(int idx)
{
    if (idx < 0 || idx >= s_page_n) {
        return;
    }
    const ui_settings_page_t *pg = s_pages[idx].pg;
    if (pg->open) {
        pg->open();
        return;
    }
    form_t *f = s_pages[idx].form;
    if (!f) {
        return;
    }
    f->msg_until = 0;
    f->upper = false;
    if (f->kb) {
        kb_set_map(f->kb, false);
    }
    form_load(f);
    form_status_refresh(f);
    ui_sheet_open(f->sheet);
}

/* Card values and statuses, also refreshed by a timer while a sheet is open. */
static void pages_refresh(void)
{
    for (int i = 0; i < s_page_n; i++) {
        const ui_settings_page_t *pg = s_pages[i].pg;
        char v[96] = "";
        const bool set_up = pg->summary ? pg->summary(v, sizeof(v)) : true;
        lv_label_set_text(s_pages[i].value, v);
        lv_label_set_text(s_pages[i].btn_label, set_up ? (pg->button ? pg->button : "Change")
                                                       : (pg->button_new ? pg->button_new : "Set up"));
        v[0] = '\0';
        if (pg->status) {
            pg->status(v, sizeof(v));
        }
        lv_label_set_text(s_pages[i].status, v);
    }
}

static void refresh_timer_cb(lv_timer_t *t)
{
    (void)t;
    if (sheet_visible(s_settings)) {
        pages_refresh();
    }
    for (int i = 0; i < s_page_n; i++) {
        if (s_pages[i].form && sheet_visible(s_pages[i].form->sheet)) {
            form_status_refresh(s_pages[i].form);
        }
    }
    if (sheet_visible(s_widgets) && s_widgets_msg_until) {
        widgets_refresh();
    }
}

/* ========================================================= Background sheet == */

static void bg_refresh(void)
{
    if (!s_bg_sheet) {
        return;
    }
    const int theme = ui_get_theme();
    char cur[UI_BG_NAME_MAX];
    ui_background_get(theme, cur, sizeof(cur));
    char title[96];
    snprintf(title, sizeof(title), "For the %s theme. JPEG files from the folder backgrounds on the uSD card.",
             ui_theme_name(theme));
    lv_label_set_text(s_bg_title, title);
    for (int i = 0; i <= s_bg_n; i++) {
        const bool sel = i == 0 ? !cur[0] : strcmp(cur, s_bg_files[i - 1]) == 0;
        lv_obj_set_style_border_width(s_bg_tiles[i], sel ? 5 : 0, 0);
        lv_obj_set_style_border_color(s_bg_tiles[i], C(ui_theme_current()->accent), 0);
    }
    const char *err = ui_background_error();
    if (err[0]) {
        lv_label_set_text(s_bg_status, err);
    } else if (!s_bg_n) {
        lv_label_set_text(s_bg_status, "No images found. Put JPEG files in a folder named backgrounds on the uSD card.");
    } else {
        lv_label_set_text(s_bg_status, "");
    }
}

static void bg_choose_cb(lv_event_t *e)
{
    const int i = (int)(intptr_t)lv_event_get_user_data(e);
    ui_background_set(ui_get_theme(), i == 0 ? "" : s_bg_files[i - 1]);
    bg_refresh();
}

static lv_obj_t *bg_tile(int i, const char *text)
{
    lv_obj_t *t = ui_button(s_bg_list, 340, 72, &g_st.btn);
    lv_obj_set_style_pad_hor(t, 18, 0);
    lv_obj_t *l = ui_one_line(t, &g_st.text_strong, text);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_event_cb(t, bg_choose_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    return t;
}

static void build_backgrounds(void)
{
    s_bg_sheet = ui_sheet_create("BACKGROUND");
    s_bg_title = ui_label(s_bg_sheet, &g_st.text_muted, "");
    lv_obj_set_pos(s_bg_title, MARGIN, MARGIN + 84);

    /* The tiles wrap into rows and scroll up and down when there are many. */
    s_bg_list = ui_row(s_bg_sheet);
    lv_obj_set_pos(s_bg_list, MARGIN, MARGIN + 130);
    lv_obj_set_size(s_bg_list, SCREEN_W - 2 * MARGIN, SCREEN_H - 2 * MARGIN - 130 - 44);
    lv_obj_set_flex_flow(s_bg_list, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(s_bg_list, 14, 0);
    lv_obj_add_flag(s_bg_list, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(s_bg_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_bg_list, LV_SCROLLBAR_MODE_ACTIVE);
    lv_obj_add_style(s_bg_list, &g_st.divider, LV_PART_SCROLLBAR);

    s_bg_status = ui_one_line(s_bg_sheet, &g_st.text_muted, "");
    lv_obj_set_pos(s_bg_status, MARGIN, SCREEN_H - MARGIN - 36);
    lv_obj_set_width(s_bg_status, SCREEN_W - 2 * MARGIN);
}

/* The files are listed again on every open: the card may have changed. */
static void open_backgrounds(void)
{
    if (!s_bg_sheet) {
        build_backgrounds();
    }
    lv_obj_clean(s_bg_list);
    s_bg_n = s_host.bg_list ? s_host.bg_list(s_bg_files, BG_FILES_MAX) : 0;
    s_bg_tiles[0] = bg_tile(0, "None");
    for (int i = 0; i < s_bg_n; i++) {
        s_bg_tiles[i + 1] = bg_tile(i + 1, s_bg_files[i]);
    }
    lv_obj_scroll_to_y(s_bg_list, 0, LV_ANIM_OFF);
    bg_refresh();
    ui_sheet_open(s_bg_sheet);
}

/* ============================================================ Widgets sheet == */

static void widgets_msg(const char *text)
{
    lv_label_set_text(s_widgets_msg, text);
    s_widgets_msg_until = lv_tick_get() + MSG_SHOW_MS;
}

static void widgets_refresh(void)
{
    const int n = ui_widget_count() < WIDGETS_MAX ? ui_widget_count() : WIDGETS_MAX;
    for (int i = 0; i < n; i++) {
        const bool on = ui_layout_enabled(i);
        lv_obj_remove_style(s_wrows[i].btn, &g_st.btn, 0);
        lv_obj_remove_style(s_wrows[i].btn, &g_st.btn_primary, 0);
        lv_obj_add_style(s_wrows[i].btn, on ? &g_st.btn_primary : &g_st.btn, 0);
        lv_obj_remove_style(s_wrows[i].btn_label, &g_st.badge_text, 0);
        lv_obj_remove_style(s_wrows[i].btn_label, &g_st.text_strong, 0);
        lv_obj_add_style(s_wrows[i].btn_label, on ? &g_st.badge_text : &g_st.text_strong, 0);
        lv_label_set_text(s_wrows[i].btn_label, on ? "On the dashboard" : "Hidden");
        lv_obj_set_style_opa(s_wrows[i].card, on ? LV_OPA_COVER : LV_OPA_70, 0);
    }
    if (s_widgets_msg_until && lv_tick_get() - s_widgets_msg_until < 0x80000000u) {
        s_widgets_msg_until = 0;
    }
    if (!s_widgets_msg_until) {
        lv_label_set_text(s_widgets_msg,
                          "To move a widget, hold its top-right corner on the dashboard until the ring "
                          "fills, then drag it. Hold it at the screen edge to take it to another page.");
    }
}

static void widget_toggle_cb(lv_event_t *e)
{
    const int i = (int)(intptr_t)lv_event_get_user_data(e);
    const bool on = !ui_layout_enabled(i);
    if (!ui_layout_set_enabled(i, on)) {
        widgets_msg(on ? "No room for another page." : "One widget has to stay on the dashboard.");
    }
    widgets_refresh();
}

static void widgets_reset_cb(lv_event_t *e)
{
    (void)e;
    ui_layout_reset();
    widgets_msg("Every widget is back in its original place.");
    widgets_refresh();
}

static void build_widgets_in(lv_obj_t *s);

static void build_widgets(void)
{
    lv_obj_t *s = ui_sheet_create("DASHBOARD WIDGETS");
    build_widgets_in(s);
}

static void build_widgets_in(lv_obj_t *s)
{
    s_widgets = s;

    lv_obj_t *row = ui_row(s);
    lv_obj_set_pos(row, MARGIN, MARGIN + 88);
    lv_obj_set_size(row, SCREEN_W - 2 * MARGIN, 220);
    lv_obj_set_style_pad_gap(row, 16, 0);

    /* Up to CARDS_FIT widgets share the width; more get a fixed width and the row scrolls. */
    const int n = ui_widget_count() < WIDGETS_MAX ? ui_widget_count() : WIDGETS_MAX;
    if (n > CARDS_FIT) {
        scroll_row(row);
    }
    for (int i = 0; i < n; i++) {
        lv_obj_t *c = card(row);
        if (n > CARDS_FIT) {
            lv_obj_set_width(c, CARD_W);
        } else {
            lv_obj_set_flex_grow(c, 1);
            lv_obj_set_width(c, 0);
        }
        lv_obj_set_height(c, lv_pct(100));
        lv_obj_set_style_pad_gap(c, 8, 0);
        ui_label(c, &g_st.heading, ui_widget_title(i));
        lv_obj_t *d = ui_label(c, &g_st.text_muted, ui_widget_description(i));
        lv_label_set_long_mode(d, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(d, lv_pct(100));
        lv_obj_set_flex_grow(d, 1);

        lv_obj_t *b = ui_button(c, lv_pct(100), 56, &g_st.btn_primary);
        s_wrows[i].btn_label = ui_label(b, &g_st.badge_text, "");
        lv_obj_add_event_cb(b, widget_toggle_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_wrows[i].card = c;
        s_wrows[i].btn = b;
    }

    lv_obj_t *bottom = ui_row(s);
    lv_obj_set_pos(bottom, MARGIN, MARGIN + 88 + 220 + 24);
    lv_obj_set_width(bottom, SCREEN_W - 2 * MARGIN);
    lv_obj_set_style_pad_gap(bottom, 24, 0);
    lv_obj_set_flex_align(bottom, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *reset = ui_button(bottom, 260, 56, &g_st.btn);
    ui_label(reset, &g_st.text_strong, "Reset layout");
    lv_obj_add_event_cb(reset, widgets_reset_cb, LV_EVENT_CLICKED, NULL);

    s_widgets_msg = ui_label(bottom, &g_st.text_muted, "");
    lv_label_set_long_mode(s_widgets_msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_flex_grow(s_widgets_msg, 1);
}

static void open_widgets(void)
{
    s_widgets_msg_until = 0;
    widgets_refresh();
    ui_sheet_open(s_widgets);
}

static void dashboard_refresh(void)
{
    const int on = ui_layout_enabled_count();
    const int pages = ui_page_count();
    char v[64];
    snprintf(v, sizeof(v), "%d of %d widgets, %d page%s", on, ui_widget_count(), pages, pages == 1 ? "" : "s");
    lv_label_set_text(s_dash_value, v);
}

/* ================================================================== Public == */

lv_obj_t *ui_settings_button_create(lv_obj_t *parent)
{
    lv_obj_t *b = ui_button(parent, 56, 56, &g_st.btn);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, -MARGIN - 4, -4);
    ui_icon(b, &g_st.icon_ui_s, false, IC_SETTINGS);
    lv_obj_add_event_cb(b, open_settings_cb, LV_EVENT_CLICKED, NULL);
    return b;
}

void ui_settings_init(lv_obj_t *screen)
{
    s_screen = screen;
    s_page_n = 0;
    for (int i = 0; i < ui_core_page_n() && s_page_n < MAX_PAGES; i++) {
        const char *name = NULL;
        const ui_settings_page_t *pg = ui_core_page_at(i, &name);
        s_pages[s_page_n].name = name;
        s_pages[s_page_n].title = name;
        s_pages[s_page_n++].pg = pg;
    }
    for (int i = 0; i < ui_widget_n() && s_page_n < MAX_PAGES; i++) {
        const ui_widget_t *w = ui_widget_at(i);
        if (w->settings) {
            s_pages[s_page_n].name = w->name;
            s_pages[s_page_n].title = w->title;
            s_pages[s_page_n++].pg = w->settings;
        }
    }

    s_settings = sheet_new();
    build_settings(s_settings);
    for (int i = 0; i < s_page_n; i++) {
        if (!s_pages[i].pg->open) {
            s_pages[i].form = build_form(s_pages[i].pg, s_pages[i].title);
        }
    }
    build_widgets();
    lv_timer_create(refresh_timer_cb, 1000, NULL);
}

void ui_settings_refresh(void)
{
    if (!s_settings) {
        return;
    }
    const int cur = ui_get_theme();
    const int n = ui_theme_count() < MAX_THEMES ? ui_theme_count() : MAX_THEMES;
    for (int i = 0; i < n; i++) {
        const bool sel = i == cur;
        const ui_theme_t *t = ui_theme_at(i);
        lv_obj_set_style_border_width(s_tiles[i], sel ? 5 : 2, 0);
        lv_obj_set_style_border_color(s_tiles[i], C(sel ? t->accent : t->divider), 0);
    }
    char bg[UI_BG_NAME_MAX];
    ui_background_get(cur, bg, sizeof(bg));
    lv_label_set_text(s_bg_value, bg[0] ? bg : "None");
    if (sheet_visible(s_bg_sheet)) {
        bg_refresh();
    }

    const int b = (int)settings_get_int("display.brightness", 60);
    lv_bar_set_value(s_bar, b, LV_ANIM_OFF);
    char text[16];
    snprintf(text, sizeof(text), "%d %%", b);
    lv_label_set_text(s_bright_value, text);

    pages_refresh();
    dashboard_refresh();
    if (sheet_visible(s_widgets)) {
        widgets_refresh();
    }
}

void ui_settings_open(void)
{
    ui_settings_refresh();
    ui_sheet_open(s_settings);
}

bool ui_settings_page_open(const char *name)
{
    for (int i = 0; i < s_page_n; i++) {
        if (strcmp(s_pages[i].name, name) == 0) {
            open_page(i);
            return true;
        }
    }
    return false;
}

int ui_settings_page_count(void)
{
    return s_page_n;
}

const char *ui_settings_page_name(int idx)
{
    return idx >= 0 && idx < s_page_n ? s_pages[idx].name : NULL;
}

void ui_widgets_open(void)
{
    open_widgets();
}

void ui_backgrounds_open(void)
{
    open_backgrounds();
}
