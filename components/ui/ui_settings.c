/*
 * Touch settings. Two full-screen sheets over the pages:
 *
 *   settings  theme, brightness and the weather place. Opened by the gear button.
 *   location  place search with an on-screen keyboard (å ä ö included) and the results.
 *             Opened from the settings sheet.
 *
 * Both use the shared styles, so they restyle with the theme like everything else.
 * Device actions go through ui_host_t (see ui.h). The UI never blocks on the network:
 * the host runs the search elsewhere and calls back with the lock held.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ui_icons.h"
#include "ui_internal.h"

#define SCREEN_W        1920
#define SCREEN_H        480
#define MARGIN          24
#define MAX_THEMES      8
#define BRIGHT_MIN      10
#define BRIGHT_MAX      100
#define BRIGHT_STEP     10
#define PLACE_LIST_MAX  WEATHER_SEARCH_MAX
#define QUERY_MAX       64

#define C(x) lv_color_hex(x)

static ui_host_t s_host;

static lv_obj_t *s_settings, *s_location;
static lv_obj_t *s_tiles[MAX_THEMES];
static lv_obj_t *s_bar, *s_bright_value, *s_loc_label;
static lv_obj_t *s_ta, *s_kb, *s_status, *s_results;
static weather_place_t s_places[PLACE_LIST_MAX];
static size_t s_place_n;

void ui_set_host(const ui_host_t *host)
{
    s_host = *host;
}

/* ============================================================== Helpers == */

static lv_obj_t *plain_box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

/* A button of a fixed size with press feedback. Children are laid out in a centred row. */
static lv_obj_t *button(lv_obj_t *parent, int32_t w, int32_t h, const lv_style_t *style)
{
    lv_obj_t *b = plain_box(parent);
    lv_obj_add_style(b, style, 0);
    lv_obj_set_size(b, w, h);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_opa(b, LV_OPA_60, LV_STATE_PRESSED);
    return b;
}

/* A label that stays on one line and ends in "..." when too long. */
static lv_obj_t *one_line(lv_obj_t *parent, const lv_style_t *style, const char *text)
{
    lv_obj_t *l = ui_label(parent, style, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(l, lv_pct(100));
    lv_obj_set_height(l, lv_font_get_line_height(lv_obj_get_style_text_font(l, LV_PART_MAIN)));
    return l;
}

/* A large symbol for +/- (the icon fonts only hold icons, so this uses the text font). */
static lv_obj_t *big_symbol(lv_obj_t *parent, const char *text)
{
    lv_obj_t *l = ui_label(parent, &g_st.text_strong, text);
    lv_obj_set_style_text_font(l, ui_font(UI_SANS, UI_BOLD, 48), 0);
    return l;
}

/* A card that is as tall as its content (the default card is 100 % of its parent). */
static lv_obj_t *card(lv_obj_t *parent)
{
    lv_obj_t *c = ui_card_create(parent);
    lv_obj_set_height(c, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(c, 16, 0);
    return c;
}

static void sheet_hide(lv_obj_t *s)
{
    lv_obj_add_flag(s, LV_OBJ_FLAG_HIDDEN);
}

static void sheet_show(lv_obj_t *s)
{
    lv_obj_remove_flag(s, LV_OBJ_FLAG_HIDDEN);
}

/* A full-screen sheet. It is clickable so that touches and swipes do not reach the pages below. */
static lv_obj_t *sheet_create(lv_obj_t *screen)
{
    lv_obj_t *s = plain_box(screen);
    lv_obj_add_style(s, &g_st.screen, 0);
    lv_obj_set_size(s, SCREEN_W, SCREEN_H);
    lv_obj_add_flag(s, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s, LV_OBJ_FLAG_HIDDEN);
    return s;
}

/* ================================================================ Actions == */

static void open_location(const char *query);

static void close_settings_cb(lv_event_t *e)
{
    (void)e;
    sheet_hide(s_settings);
}

void ui_send_spotify_cmd(ui_spotify_cmd_t cmd)
{
    if (s_host.spotify_control) {
        s_host.spotify_control(cmd);
    }
}

static void tile_cb(lv_event_t *e)
{
    const int idx = (int)(intptr_t)lv_event_get_user_data(e);
    s_host.set_theme(idx);
    ui_settings_refresh();
}

static void brightness_cb(lv_event_t *e)
{
    const int delta = (int)(intptr_t)lv_event_get_user_data(e);
    int v = s_host.get_brightness() + delta;
    if (v < BRIGHT_MIN) v = BRIGHT_MIN;
    if (v > BRIGHT_MAX) v = BRIGHT_MAX;
    s_host.set_brightness(v);
    ui_settings_refresh();
}

static void open_settings_cb(lv_event_t *e)
{
    (void)e;
    ui_settings_open();
}

static void change_place_cb(lv_event_t *e)
{
    (void)e;
    open_location(NULL);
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

    lv_obj_t *minus = button(ctl, 72, 72, &g_st.btn);
    big_symbol(minus, "-");
    lv_obj_add_event_cb(minus, brightness_cb, LV_EVENT_CLICKED, (void *)(intptr_t)-BRIGHT_STEP);

    s_bar = lv_bar_create(ctl);
    lv_obj_set_flex_grow(s_bar, 1);
    lv_obj_set_height(s_bar, 22);
    lv_bar_set_range(s_bar, BRIGHT_MIN, BRIGHT_MAX);
    lv_obj_add_style(s_bar, &g_st.bar_bg, LV_PART_MAIN);
    lv_obj_add_style(s_bar, &g_st.bar_ind, LV_PART_INDICATOR);

    lv_obj_t *plus = button(ctl, 72, 72, &g_st.btn);
    big_symbol(plus, "+");
    lv_obj_add_event_cb(plus, brightness_cb, LV_EVENT_CLICKED, (void *)(intptr_t)BRIGHT_STEP);
}

static void build_location_card(lv_obj_t *parent)
{
    lv_obj_t *c = card(parent);
    lv_obj_set_flex_grow(c, 1);
    ui_label(c, &g_st.heading, "WEATHER LOCATION");

    s_loc_label = one_line(c, &g_st.text_strong, "");

    lv_obj_t *b = button(c, lv_pct(100), 56, &g_st.btn_primary);
    ui_label(b, &g_st.badge_text, "Change place");
    lv_obj_add_event_cb(b, change_place_cb, LV_EVENT_CLICKED, NULL);
}

static void build_settings(lv_obj_t *s)
{
    lv_obj_set_flex_flow(s, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(s, MARGIN, 0);
    lv_obj_set_style_pad_gap(s, 14, 0);

    lv_obj_t *head = ui_row(s);
    ui_label(head, &g_st.title_big, "Settings");
    lv_obj_t *gap = plain_box(head);
    lv_obj_set_flex_grow(gap, 1);
    lv_obj_set_height(gap, 1);
    lv_obj_t *close = button(head, 56, 56, &g_st.btn);
    ui_icon(close, &g_st.btn_icon, false, IC_CLOSE);
    lv_obj_add_event_cb(close, close_settings_cb, LV_EVENT_CLICKED, NULL);

    build_theme_card(s);

    lv_obj_t *row = ui_row(s);
    lv_obj_set_style_pad_gap(row, 16, 0);
    build_brightness_card(row);
    build_location_card(row);
}

/* ============================================================= Place picker == */

static void clear_results(void)
{
    lv_obj_clean(s_results);
}

static void set_status(const char *text)
{
    lv_label_set_text(s_status, text);
}

static void start_search(void);
static void pick_cb(lv_event_t *e);

/* Keyboard keys: letters insert their text, "Del" deletes, "Search" starts the search. */
static void key_cb(lv_event_t *e)
{
    lv_obj_t *kb = lv_event_get_target(e);
    const uint32_t id = lv_buttonmatrix_get_selected_button(kb);
    if (id == LV_BUTTONMATRIX_BUTTON_NONE) {
        return;
    }
    const char *t = lv_buttonmatrix_get_button_text(kb, id);
    if (!t) {
        return;
    }
    if (strcmp(t, "Del") == 0) {
        lv_textarea_delete_char(s_ta);
    } else if (strcmp(t, "Search") == 0) {
        start_search();
    } else {
        lv_textarea_add_text(s_ta, t);
    }
}

static void search_cb(lv_event_t *e)
{
    (void)e;
    start_search();
}

static void back_cb(lv_event_t *e)
{
    (void)e;
    sheet_hide(s_location);
    ui_settings_open();
}

/* "Göteborg, Västra Götaland, Sweden". Always with the country, so similar names can be told apart. */
static void place_text(const weather_place_t *p, char *out, size_t n)
{
    size_t k = (size_t)snprintf(out, n, "%s", p->name);
    if (p->region[0] && strcmp(p->region, p->name) != 0 && k < n) {
        k += (size_t)snprintf(out + k, n - k, ", %s", p->region);
    }
    if (p->country[0] && k < n) {
        snprintf(out + k, n - k, ", %s", p->country);
    }
}

/* Results come back here with the LVGL lock held (see ui_host_t). */
static void search_done(bool ok, const weather_place_t *places, size_t count)
{
    clear_results();
    s_place_n = 0;
    if (!ok || !places) {
        set_status("Search failed. Check the Wi-Fi connection and try again.");
        return;
    }
    if (count > PLACE_LIST_MAX) {
        count = PLACE_LIST_MAX;
    }
    memcpy(s_places, places, count * sizeof(s_places[0]));
    s_place_n = count;
    if (count == 0) {
        set_status("No places found. Check the spelling.");
        return;
    }
    set_status("Tap a place");

    for (size_t i = 0; i < count; i++) {
        char label[120];
        place_text(&s_places[i], label, sizeof(label));
        lv_obj_t *b = button(s_results, lv_pct(100), 56, &g_st.btn);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_hor(b, 20, 0);
        one_line(b, &g_st.text, label);
        lv_obj_add_event_cb(b, pick_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
}

static void start_search(void)
{
    char q[QUERY_MAX];
    snprintf(q, sizeof(q), "%s", lv_textarea_get_text(s_ta));
    char *s = q;
    while (*s == ' ') s++;
    memmove(q, s, strlen(s) + 1);
    size_t l = strlen(q);
    while (l > 0 && q[l - 1] == ' ') q[--l] = '\0';

    if (strlen(q) < 2) {
        set_status("Type at least two letters.");
        return;
    }
    clear_results();
    set_status("Searching...");
    s_host.search_places(q, search_done);
}

static void pick_cb(lv_event_t *e)
{
    const size_t i = (size_t)(intptr_t)lv_event_get_user_data(e);
    if (i >= s_place_n) {
        return;
    }
    s_host.select_place(&s_places[i]);
    sheet_hide(s_location);
    ui_settings_open();
}

static void build_location(lv_obj_t *s)
{
    lv_obj_t *back = button(s, 64, 64, &g_st.btn);
    lv_obj_set_pos(back, MARGIN, MARGIN);
    ui_icon(back, &g_st.btn_icon, false, IC_CHEVRON_LEFT);
    lv_obj_add_event_cb(back, back_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *title = ui_label(s, &g_st.heading, "FIND A PLACE");
    lv_obj_set_pos(title, MARGIN + 84, MARGIN + 22);

    s_ta = lv_textarea_create(s);
    lv_obj_set_pos(s_ta, MARGIN, 108);
    lv_obj_set_size(s_ta, 640, 64);
    lv_textarea_set_one_line(s_ta, true);
    lv_textarea_set_placeholder_text(s_ta, "City or town");
    lv_obj_add_style(s_ta, &g_st.card, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(s_ta, 20, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(s_ta, 12, LV_PART_MAIN);
    lv_obj_add_style(s_ta, &g_st.text, 0);
    lv_obj_add_style(s_ta, &g_st.text_muted, LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_add_style(s_ta, &g_st.colon, LV_PART_CURSOR);

    lv_obj_t *go = button(s, 120, 64, &g_st.btn_primary);
    lv_obj_set_pos(go, 700, 108);
    ui_icon(go, &g_st.btn_primary_icon, false, IC_SEARCH);
    lv_obj_add_event_cb(go, search_cb, LV_EVENT_CLICKED, NULL);

    s_status = one_line(s, &g_st.small_muted, "");
    lv_obj_set_pos(s_status, MARGIN, 192);
    lv_obj_set_width(s_status, 760);

    s_results = plain_box(s);
    lv_obj_add_flag(s_results, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(s_results, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_add_style(s_results, &g_st.divider, LV_PART_SCROLLBAR);
    lv_obj_set_pos(s_results, MARGIN, 228);
    lv_obj_set_size(s_results, 760, 228);
    lv_obj_set_flex_flow(s_results, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(s_results, 8, 0);

    /* On-screen keyboard. Rows are 11 units wide: Del is 2, the space bar 8, Search 3. */
    static const char *const KB_MAP[] = {
        "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "å", "\n",
        "a", "s", "d", "f", "g", "h", "j", "k", "l", "ö", "ä", "\n",
        "z", "x", "c", "v", "b", "n", "m", "-", ".", "Del", "\n",
        " ", "Search", "",
    };
    s_kb = lv_buttonmatrix_create(s);
    lv_obj_set_pos(s_kb, 820, MARGIN);
    lv_obj_set_size(s_kb, SCREEN_W - 820 - MARGIN, SCREEN_H - 2 * MARGIN);
    lv_buttonmatrix_set_map(s_kb, KB_MAP);
    lv_buttonmatrix_set_button_width(s_kb, 31, 2);      /* Del */
    lv_buttonmatrix_set_button_width(s_kb, 32, 8);      /* space */
    lv_buttonmatrix_set_button_width(s_kb, 33, 3);      /* Search */
    lv_obj_set_style_bg_opa(s_kb, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_kb, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_kb, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(s_kb, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_column(s_kb, 8, LV_PART_MAIN);
    lv_obj_add_style(s_kb, &g_st.btn, LV_PART_ITEMS);
    lv_obj_set_style_border_width(s_kb, 0, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(s_kb, 0, LV_PART_ITEMS);
    lv_obj_add_style(s_kb, &g_st.text_strong, LV_PART_ITEMS);
    lv_obj_add_event_cb(s_kb, key_cb, LV_EVENT_VALUE_CHANGED, NULL);
}

static void open_location(const char *query)
{
    sheet_hide(s_settings);
    sheet_show(s_location);
    if (query) {
        lv_textarea_set_text(s_ta, query);
    }
    clear_results();
    set_status("Type a city, then tap search.");
    if (query && query[0]) {
        start_search();
    }
}

/* ================================================================== Public == */

lv_obj_t *ui_settings_button_create(lv_obj_t *parent)
{
    lv_obj_t *b = button(parent, 56, 56, &g_st.btn);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, -MARGIN - 4, -4);
    ui_icon(b, &g_st.icon_ui_s, false, IC_SETTINGS);
    lv_obj_add_event_cb(b, open_settings_cb, LV_EVENT_CLICKED, NULL);
    return b;
}

void ui_settings_init(lv_obj_t *screen)
{
    s_settings = sheet_create(screen);
    build_settings(s_settings);

    s_location = sheet_create(screen);
    build_location(s_location);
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

    const int b = s_host.get_brightness();
    lv_bar_set_value(s_bar, b, LV_ANIM_OFF);
    char text[16];
    snprintf(text, sizeof(text), "%d %%", b);
    lv_label_set_text(s_bright_value, text);

    char place[96];
    s_host.get_location(place, sizeof(place));
    lv_label_set_text(s_loc_label, place[0] ? place : "Not set");
}

void ui_settings_open(void)
{
    ui_settings_refresh();
    sheet_hide(s_location);
    sheet_show(s_settings);
}

void ui_location_open(const char *query)
{
    open_location(query);
}

void ui_close_sheets(void)
{
    sheet_hide(s_settings);
    sheet_hide(s_location);
}
