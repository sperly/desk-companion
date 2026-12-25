/*
 * Screen assembly: pages of widget cards, page dots and the status strip.
 *
 * The dashboard layout is a list of pages, each holding up to PAGE_SLOTS widgets
 * registered (sorted by their order field), left to right. It is stored as text in the setting ui.layout:
 *
 *     clock,weather,mail/spotify,news        pages separated by '/', "" = default
 *
 * A page holds what fits: widths are shared by weight but never below a widget's
 * min_w, and a widget that would not fit goes to the next page.
 * A widget left out of the layout is hidden (its data still updates). Every card is
 * built once at start; changing the layout only moves cards between page containers.
 *
 * Rearranging: hold a card's top-right corner for HOLD_MS (a ring fills while you
 * hold), then drag the card. A gap shows where it will land. Hold it at the left or
 * right screen edge to carry it to the next page with room for it, or to a new page
 * when there is none. Releasing drops it in the gap and saves the layout through the host.
 *
 * Swiping slides the next page in. The screen as it will be is drawn once into a picture
 * (lv_snapshot, 1.8 MB in PSRAM) and the host slides the panel to it (ui_host_t.slide; on the
 * device straight in the frame buffers, see components/board/board_slide.c), so no card is
 * drawn during the SLIDE_MS of the slide. The status strip stays put. Without a host slide
 * (the simulator) or memory for the picture the page changes at once.
 *
 * When the background changes from left to right (an image, Aurora's sideways gradient, the
 * falling code), moving it would show, so the pages slide over it instead: the host gets the
 * two pages as pictures with transparency and the screen without them, and lays the pages
 * over the background in every frame (slide_layered). It keeps the background and the page
 * the slide ended on, and they are used again while unchanged.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "ui_internal.h"

static const char *TAG = "ui";

#define SCREEN_W   1920
#define SCREEN_H   480
#define MARGIN     20
#define GAP        20
#define STRIP_H    62
#define PAGE_W     (SCREEN_W - 2 * MARGIN)
#define PAGE_H     (SCREEN_H - MARGIN - STRIP_H)
#define MAX_PAGES  8
#define CORE_LAYOUT_TEXT 256    /* room for ui.layout */
#define PAGE_SLOTS 4
#define MAX_WIDGETS 24

#define CARD_PAD   22           /* g_st.card padding (ui_theme.c) */
#define GRIP_SIZE  84           /* touch area in a card's top-right corner */
#define HOLD_MS    1000         /* hold the corner this long to pick a card up */
#define RING_DELAY 200          /* the progress ring shows after this, so taps do not flash it */
#define HOLD_SLOP  24           /* moving further than this while holding cancels */
#define EDGE_W     90           /* screen edge zone that carries a card to the next page */
#define EDGE_MS    600          /* how long to hold in the edge zone */
#define SLIDE_MS   320          /* page slide */
#define NEW_PAGE_FILL 3         /* an enabled widget joins the last page while it has fewer */

#define EMPTY      (-1)
#define GHOST      (-2)         /* the gap that marks where the dragged card will land */

static lv_obj_t *s_screen;
static lv_obj_t *s_strip;               /* Wi-Fi, page dots and the gear, at the bottom */
static lv_obj_t *s_page[MAX_PAGES];
static lv_obj_t *s_dots_box, *s_dots[MAX_PAGES];
static lv_obj_t *s_wifi_icon, *s_wifi_text;
static int s_current;

/* Layout model: widget index per page and slot, EMPTY after the last one. */
static int8_t s_lay[MAX_PAGES][PAGE_SLOTS];
static int s_npages;

static lv_obj_t *s_card[MAX_WIDGETS];   /* every widget's card, built once */
static lv_obj_t *s_holder;              /* hidden parent of the cards left out of the layout */

/* Drag state */
static struct {
    int       widget;       /* card being held or dragged, -1 = none */
    bool      lifted;       /* false: still holding the corner */
    uint32_t  press_tick;
    lv_point_t press_pt;
    lv_point_t grab;        /* pointer offset inside the card */
    int       edge;         /* -1 left, 1 right, 0 none */
    uint32_t  edge_tick;
    lv_obj_t *ring;         /* progress ring in the held card's corner */
} s_drag = { .widget = -1 };

static lv_obj_t *s_ghost;
static lv_obj_t *s_edge_bar[2];         /* left, right */

static int widget_count(void);

/* ============================================================ Layout model == */

static int widget_by_name(const char *name, size_t len)
{
    for (int i = 0; i < widget_count(); i++) {
        if (strlen(ui_widget_at(i)->name) == len && strncmp(ui_widget_at(i)->name, name, len) == 0) {
            return i;
        }
    }
    return -1;
}

static int page_len(int p)
{
    int n = 0;
    while (n < PAGE_SLOTS && s_lay[p][n] != EMPTY) {
        n++;
    }
    return n;
}

static bool layout_find(int id, int *page, int *slot)
{
    for (int p = 0; p < s_npages; p++) {
        for (int i = 0; i < page_len(p); i++) {
            if (s_lay[p][i] == id) {
                if (page) *page = p;
                if (slot) *slot = i;
                return true;
            }
        }
    }
    return false;
}

static void slot_remove(int p, int slot)
{
    for (int i = slot; i < PAGE_SLOTS - 1; i++) {
        s_lay[p][i] = s_lay[p][i + 1];
    }
    s_lay[p][PAGE_SLOTS - 1] = EMPTY;
}

static bool slot_insert(int p, int slot, int id)
{
    const int n = page_len(p);
    if (n >= PAGE_SLOTS) {
        return false;
    }
    if (slot > n) {
        slot = n;
    }
    for (int i = n; i > slot; i--) {
        s_lay[p][i] = s_lay[p][i - 1];
    }
    s_lay[p][slot] = (int8_t)id;
    return true;
}

/* The widget a slot stands for (the gap stands for the card being dragged). */
static int slot_widget(int id)
{
    return id == GHOST ? s_drag.widget : id;
}

/* Would the page still look right with `extra` (a widget, or -1) added? */
static bool page_fits(int p, int extra)
{
    int n = page_len(p);
    if (extra >= 0 && n >= PAGE_SLOTS) {
        return false;
    }
    int32_t need = 0;
    for (int i = 0; i < n; i++) {
        need += ui_widget_at(slot_widget(s_lay[p][i]))->min_w;
    }
    if (extra >= 0) {
        need += ui_widget_at(extra)->min_w;
        n++;
    }
    return need + (n - 1) * GAP <= PAGE_W;
}

/* Card widths on a page: shared by weight, but never below a widget's min_w or above
 * its max_w. What a capped card leaves goes to the others; the page centres the row. */
static void page_widths(int p, int32_t *w)
{
    const int n = page_len(p);
    bool fixed[PAGE_SLOTS] = { 0 };
    int32_t avail = PAGE_W - (n - 1) * GAP;
    for (int round = 0; round <= n; round++) {
        int32_t weights = 0;
        for (int i = 0; i < n; i++) {
            if (!fixed[i]) weights += ui_widget_at(slot_widget(s_lay[p][i]))->weight;
        }
        bool changed = false;
        for (int i = 0; i < n; i++) {
            if (fixed[i]) continue;
            const ui_widget_t *def = ui_widget_at(slot_widget(s_lay[p][i]));
            w[i] = weights ? avail * def->weight / weights : avail;
            const int32_t lim = w[i] < def->min_w ? def->min_w
                              : def->max_w && w[i] > def->max_w ? def->max_w : 0;
            if (lim) {
                w[i] = lim;
                fixed[i] = true;
                avail -= w[i];
                changed = true;
            }
        }
        if (!changed) break;
    }
}

/* Drop empty pages. Keeps s_current on the same page where it can. */
static void layout_compact(void)
{
    int out = 0;
    for (int p = 0; p < s_npages; p++) {
        if (page_len(p) == 0) {
            if (s_current > out) {
                s_current--;
            }
            continue;
        }
        if (out != p) {
            memcpy(s_lay[out], s_lay[p], sizeof(s_lay[0]));
        }
        out++;
    }
    for (int p = out; p < MAX_PAGES; p++) {
        memset(s_lay[p], EMPTY, sizeof(s_lay[0]));
    }
    s_npages = out;
    if (s_current >= s_npages) {
        s_current = s_npages > 0 ? s_npages - 1 : 0;
    }
}

/* Parse "a,b/c,d". Unknown and repeated names are skipped, a full page continues on a new one. */
static bool layout_parse(const char *text)
{
    int8_t lay[MAX_PAGES][PAGE_SLOTS];
    memset(lay, EMPTY, sizeof(lay));
    bool used[MAX_WIDGETS] = { 0 };
    int p = 0, n = 0, total = 0;

    for (const char *s = text; *s && p < MAX_PAGES;) {
        const size_t len = strcspn(s, ",/");
        const char *name = s;
        size_t nlen = len;
        while (nlen && *name == ' ') { name++; nlen--; }
        while (nlen && name[nlen - 1] == ' ') { nlen--; }
        const int id = widget_by_name(name, nlen);
        if (id >= 0 && !used[id]) {
            int32_t need = ui_widget_at(id)->min_w;
            for (int i = 0; i < n; i++) {
                need += ui_widget_at(lay[p][i])->min_w + GAP;
            }
            if (n == PAGE_SLOTS || need > PAGE_W) {
                if (++p == MAX_PAGES) {
                    break;
                }
                n = 0;
            }
            lay[p][n++] = (int8_t)id;
            used[id] = true;
            total++;
        }
        s += len;
        if (*s == '/' && n > 0) {
            p++;
            n = 0;
        }
        if (*s) {
            s++;
        }
    }
    if (total == 0) {
        return false;
    }
    memcpy(s_lay, lay, sizeof(s_lay));
    s_npages = MAX_PAGES;
    layout_compact();
    return true;
}

/* Default: every widget not marked default_off, in registry order, each page filled with
 * as many as fit. */
static void layout_default(void)
{
    char text[MAX_WIDGETS * 24] = "";
    for (int i = 0; i < widget_count(); i++) {
        if (ui_widget_at(i)->default_off) {
            continue;
        }
        strncat(text, text[0] ? "," : "", sizeof(text) - strlen(text) - 1);
        strncat(text, ui_widget_at(i)->name, sizeof(text) - strlen(text) - 1);
    }
    layout_parse(text);
}

static void layout_format(char *out, size_t n)
{
    size_t len = 0;
    out[0] = '\0';
    for (int p = 0; p < s_npages; p++) {
        bool first = true;
        for (int i = 0; i < page_len(p); i++) {
            if (s_lay[p][i] < 0) {
                continue;
            }
            const char *sep = len == 0 ? "" : first ? "/" : ",";
            first = false;
            const int w = snprintf(out + len, n > len ? n - len : 0, "%s%s", sep, ui_widget_at(s_lay[p][i])->name);
            if (w > 0) {
                len += (size_t)w;
            }
        }
    }
}

/* ============================================================== Building == */

static void restyle_drag_parts(void)
{
    const ui_theme_t *t = ui_theme_current();
    lv_obj_set_style_radius(s_ghost, t->card_radius, 0);
    lv_obj_set_style_border_color(s_ghost, lv_color_hex(t->accent), 0);
    lv_obj_set_style_bg_color(s_ghost, lv_color_hex(t->accent), 0);
    for (int i = 0; i < 2; i++) {
        lv_obj_set_style_bg_color(s_edge_bar[i], lv_color_hex(t->accent), 0);
    }
    for (int i = 0; i < widget_count(); i++) {
        lv_obj_set_style_outline_color(s_card[i], lv_color_hex(t->accent), 0);
    }
}

/* Put every card where the model says, hide the rest, and update the page dots. */
static void layout_apply(void)
{
    bool placed[MAX_WIDGETS] = { 0 };
    for (int p = 0; p < MAX_PAGES; p++) {
        int32_t w[PAGE_SLOTS];
        page_widths(p, w);
        for (int i = 0; i < page_len(p); i++) {
            const int id = s_lay[p][i];
            lv_obj_t *o = id == GHOST ? s_ghost : s_card[id];
            if (id >= 0) {
                placed[id] = true;
            }
            lv_obj_set_parent(o, s_page[p]);
            lv_obj_move_to_index(o, i);
            lv_obj_set_width(o, w[i]);
        }
    }
    for (int i = 0; i < widget_count(); i++) {
        if (!placed[i] && !(s_drag.lifted && i == s_drag.widget)) {
            lv_obj_set_parent(s_card[i], s_holder);
        }
    }
    if (!layout_find(GHOST, NULL, NULL)) {
        lv_obj_set_parent(s_ghost, s_holder);
    }
    for (int i = 0; i < MAX_PAGES; i++) {
        if (i < s_npages) {
            lv_obj_remove_flag(s_dots[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_dots[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    /* One page needs no dots. */
    if (s_npages > 1) {
        lv_obj_remove_flag(s_dots_box, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_dots_box, LV_OBJ_FLAG_HIDDEN);
    }
    ui_show_page(s_current);
}

static void layout_save(void)
{
    char text[CORE_LAYOUT_TEXT];
    layout_format(text, sizeof(text));
    settings_set_value("ui.layout", text);
}

static lv_obj_t *build_page(void)
{
    lv_obj_t *p = lv_obj_create(s_screen);
    lv_obj_remove_style_all(p);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(p, MARGIN, MARGIN);
    lv_obj_set_size(p, PAGE_W, PAGE_H);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(p, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_gap(p, GAP, 0);
    return p;
}

static void build_strip(void)
{
    lv_obj_t *strip = lv_obj_create(s_screen);
    s_strip = strip;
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
    s_dots_box = lv_obj_create(strip);
    lv_obj_t *dots = s_dots_box;
    lv_obj_remove_style_all(dots);
    lv_obj_remove_flag(dots, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(dots, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(dots, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dots, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(dots, 14, 0);
    lv_obj_align(dots, LV_ALIGN_CENTER, 0, -4);
    for (int i = 0; i < MAX_PAGES; i++) {
        s_dots[i] = lv_obj_create(dots);
        lv_obj_remove_style_all(s_dots[i]);
        lv_obj_remove_flag(s_dots[i], LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(s_dots[i], 14, 14);
        lv_obj_add_style(s_dots[i], &g_st.dot, 0);
    }

    /* Settings, right */
    ui_settings_button_create(strip);
}

/* ================================================================ Dragging == */

static void ring_hide(void)
{
    if (s_drag.ring) {
        lv_obj_delete(s_drag.ring);
        s_drag.ring = NULL;
    }
}

static void drag_reset(void)
{
    ring_hide();
    s_drag.widget = -1;
    s_drag.lifted = false;
    s_drag.edge = 0;
}

/* Lift the card: it leaves its page for the top of the screen and a gap takes its place. */
static void drag_lift(lv_point_t pt)
{
    const int id = s_drag.widget;
    lv_obj_t *card = s_card[id];
    int p = 0, slot = 0;
    if (!layout_find(id, &p, &slot)) {
        drag_reset();
        return;
    }
    ring_hide();

    lv_area_t a;
    lv_obj_get_coords(card, &a);
    s_drag.lifted = true;
    s_drag.grab.x = pt.x - a.x1;
    s_drag.grab.y = pt.y - a.y1;
    s_lay[p][slot] = GHOST;

    lv_obj_set_parent(card, s_screen);
    lv_obj_add_flag(card, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_size(card, lv_area_get_width(&a), lv_area_get_height(&a));
    lv_obj_set_pos(card, a.x1, a.y1);
    lv_obj_set_style_outline_width(card, 4, 0);
    lv_obj_set_style_outline_pad(card, 2, 0);
    lv_obj_set_style_outline_opa(card, LV_OPA_COVER, 0);
    lv_obj_move_foreground(card);
    layout_apply();

    for (int i = 0; i < 2; i++) {
        lv_obj_remove_flag(s_edge_bar[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_opa(s_edge_bar[i], LV_OPA_30, 0);
        lv_obj_move_foreground(s_edge_bar[i]);
    }
    lv_obj_move_foreground(card);
}

/* Move the gap so the card would land where its centre is now. */
static void drag_track_slot(void)
{
    lv_obj_t *card = s_card[s_drag.widget];
    lv_area_t a;
    lv_obj_get_coords(card, &a);
    const int32_t cx = (a.x1 + a.x2) / 2;

    int p = 0, slot = 0;
    if (!layout_find(GHOST, &p, &slot)) {
        return;
    }
    int want = 0;
    for (int i = 0; i < page_len(p); i++) {
        if (s_lay[p][i] == GHOST) {
            continue;
        }
        lv_area_t b;
        lv_obj_get_coords(s_card[s_lay[p][i]], &b);
        if (cx > (b.x1 + b.x2) / 2) {
            want++;
        }
    }
    if (want != slot) {
        slot_remove(p, slot);
        slot_insert(p, want, GHOST);
        layout_apply();
        lv_obj_update_layout(s_page[p]);
    }
}

/* Held at a screen edge long enough: carry the gap to the neighbouring page. */
/*
 * Held at a screen edge long enough: carry the gap to the nearest page that way with
 * room for the card. With none, a new page is opened at that end, unless the card is
 * already alone on its page (that would only leave an empty page behind).
 */
static void drag_change_page(int dir)
{
    int p = 0, slot = 0;
    if (!layout_find(GHOST, &p, &slot)) {
        return;
    }
    int to = -1;
    for (int q = p + dir; q >= 0 && q < s_npages; q += dir) {
        if (page_fits(q, s_drag.widget)) {
            to = q;
            break;
        }
    }
    if (to < 0) {
        if (s_npages >= MAX_PAGES || page_len(p) <= 1) {
            return;
        }
        if (dir > 0) {
            to = s_npages;
        } else {
            memmove(s_lay[1], s_lay[0], sizeof(s_lay[0]) * (size_t)s_npages);
            to = 0;
            p++;
        }
        memset(s_lay[to], EMPTY, sizeof(s_lay[0]));
        s_npages++;
    }
    slot_remove(p, slot);
    slot_insert(to, dir > 0 ? 0 : PAGE_SLOTS, GHOST);
    s_current = to;
    layout_apply();
    lv_obj_update_layout(s_page[to]);
    drag_track_slot();
}

static void drag_move(lv_point_t pt)
{
    lv_obj_t *card = s_card[s_drag.widget];
    lv_obj_set_pos(card, pt.x - s_drag.grab.x, pt.y - s_drag.grab.y);
    lv_obj_update_layout(card);
    drag_track_slot();

    const int edge = pt.x < EDGE_W ? -1 : pt.x >= SCREEN_W - EDGE_W ? 1 : 0;
    if (edge != s_drag.edge) {
        s_drag.edge = edge;
        s_drag.edge_tick = lv_tick_get();
    } else if (edge != 0 && lv_tick_elaps(s_drag.edge_tick) >= EDGE_MS) {
        drag_change_page(edge);
        s_drag.edge_tick = lv_tick_get();       /* keep holding to go on to the next page */
    }
    for (int i = 0; i < 2; i++) {
        const bool hot = (i == 0 && edge < 0) || (i == 1 && edge > 0);
        lv_obj_set_style_bg_opa(s_edge_bar[i], hot ? LV_OPA_80 : LV_OPA_30, 0);
    }
}

static void drag_drop(void)
{
    const int id = s_drag.widget;
    lv_obj_t *card = s_card[id];
    int p = 0, slot = 0;
    if (layout_find(GHOST, &p, &slot)) {
        s_lay[p][slot] = (int8_t)id;
    }
    lv_obj_remove_flag(card, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_style_outline_width(card, 0, 0);
    lv_obj_set_height(card, lv_pct(100));
    for (int i = 0; i < 2; i++) {
        lv_obj_add_flag(s_edge_bar[i], LV_OBJ_FLAG_HIDDEN);
    }
    drag_reset();
    layout_compact();
    layout_apply();
    layout_save();
}

static void grip_cb(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    const int id = (int)(intptr_t)lv_event_get_user_data(e);
    lv_point_t pt;
    lv_indev_get_point(lv_indev_active(), &pt);

    if (code == LV_EVENT_PRESSED) {
        drag_reset();
        s_drag.widget = id;
        s_drag.press_tick = lv_tick_get();
        s_drag.press_pt = pt;
        return;
    }
    if (s_drag.widget != id) {
        return;
    }
    if (code == LV_EVENT_PRESSING) {
        if (s_drag.lifted) {
            drag_move(pt);
            return;
        }
        if (LV_ABS(pt.x - s_drag.press_pt.x) > HOLD_SLOP || LV_ABS(pt.y - s_drag.press_pt.y) > HOLD_SLOP) {
            drag_reset();                       /* moved away: not a hold */
            return;
        }
        const uint32_t held = lv_tick_elaps(s_drag.press_tick);
        if (held >= HOLD_MS) {
            drag_lift(pt);
        } else if (held >= RING_DELAY) {
            if (!s_drag.ring) {
                lv_obj_t *r = lv_arc_create(lv_event_get_target_obj(e));
                lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_size(r, 48, 48);
                lv_obj_center(r);
                lv_arc_set_bg_angles(r, 0, 360);
                lv_arc_set_rotation(r, 270);
                lv_arc_set_range(r, RING_DELAY, HOLD_MS);
                lv_obj_set_style_arc_width(r, 6, LV_PART_MAIN);
                lv_obj_set_style_arc_width(r, 6, LV_PART_INDICATOR);
                lv_obj_set_style_arc_color(r, lv_color_hex(ui_theme_current()->divider), LV_PART_MAIN);
                lv_obj_set_style_arc_color(r, lv_color_hex(ui_theme_current()->accent), LV_PART_INDICATOR);
                lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, LV_PART_KNOB);
                lv_obj_set_style_pad_all(r, 0, LV_PART_KNOB);
                s_drag.ring = r;
            }
            lv_arc_set_value(s_drag.ring, (int32_t)held);
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (s_drag.lifted) {
            drag_drop();
        } else {
            drag_reset();
        }
    }
}

/* Invisible touch area over the card's top-right corner. Created last, so it is on top. */
static void add_grip(lv_obj_t *card, int id)
{
    lv_obj_t *g = lv_obj_create(card);
    lv_obj_remove_style_all(g);
    lv_obj_remove_flag(g, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_SCROLL_CHAIN);
    lv_obj_add_flag(g, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_FLOATING);
    lv_obj_set_size(g, GRIP_SIZE, GRIP_SIZE);
    lv_obj_align(g, LV_ALIGN_TOP_RIGHT, CARD_PAD, -CARD_PAD);
    lv_obj_add_event_cb(g, grip_cb, LV_EVENT_PRESSED, (void *)(intptr_t)id);
    lv_obj_add_event_cb(g, grip_cb, LV_EVENT_PRESSING, (void *)(intptr_t)id);
    lv_obj_add_event_cb(g, grip_cb, LV_EVENT_RELEASED, (void *)(intptr_t)id);
    lv_obj_add_event_cb(g, grip_cb, LV_EVENT_PRESS_LOST, (void *)(intptr_t)id);
}

static void build_drag_parts(void)
{
    s_ghost = lv_obj_create(s_holder);
    lv_obj_remove_style_all(s_ghost);
    lv_obj_remove_flag(s_ghost, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(s_ghost, 0, lv_pct(100));
    lv_obj_set_style_border_width(s_ghost, 3, 0);
    lv_obj_set_style_border_opa(s_ghost, LV_OPA_60, 0);
    lv_obj_set_style_bg_opa(s_ghost, LV_OPA_10, 0);

    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = lv_obj_create(s_screen);
        lv_obj_remove_style_all(b);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(b, 10, PAGE_H - 40);
        lv_obj_set_style_radius(b, 5, 0);
        lv_obj_align(b, i == 0 ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID, i == 0 ? 4 : -4, -STRIP_H / 2 + MARGIN / 2);
        lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
        s_edge_bar[i] = b;
    }
}

/* ============================================================ Page changes == */

static void dots_show(int idx)
{
    for (int i = 0; i < MAX_PAGES; i++) {
        lv_obj_remove_style(s_dots[i], NULL, 0);
        lv_obj_add_style(s_dots[i], i == idx ? &g_st.dot_on : &g_st.dot, 0);
        lv_obj_set_size(s_dots[i], i == idx ? 40 : 14, 14);
    }
}

/* A page as a picture with transparency, handed to the host as layer `which`. */
static bool page_layer(const ui_host_t *h, int which, lv_obj_t *page)
{
    lv_draw_buf_t *pic = lv_snapshot_take(page, LV_COLOR_FORMAT_ARGB8888);
    if (!pic) {
        return false;
    }
    lv_area_t a;
    lv_obj_get_coords(page, &a);
    const bool ok = h->slide_layer(which, pic->data, (int32_t)pic->header.stride, a.x1, a.y1, lv_area_get_width(&a),
                                   lv_area_get_height(&a));
    lv_draw_buf_destroy(pic);
    return ok;
}

/* The host keeps the picture of the page the last layered slide ended on. It is used again for
 * the next slide while nothing on that page has been redrawn since (a clock without a second
 * hand, between minutes); LVGL reports every area it is asked to redraw. */
static int s_kept_page = -1;
static bool s_kept_dirty;
static uint32_t s_kept_bg;              /* ui_background_gen() of the host's background, 0: none */

static void kept_drop(void)
{
    if (s_kept_page >= 0 || s_kept_bg) {
        s_kept_page = -1;
        s_kept_bg = 0;
        ui_host()->slide_layers(0, 0);
    }
}

/* The screen without its pages for the host (kept there until the background is restyled; the
 * falling code changes all the time), and this slide's status strip to lay over it. */
static bool background_layer(const ui_host_t *h, lv_obj_t *to_page)
{
    const bool rain = ui_theme_current()->rain;
    if (rain || s_kept_bg != ui_background_gen() || !h->slide_layer(0, NULL, 0, 0, 0, 0, 0)) {
        s_kept_bg = 0;
        lv_obj_set_hidden(to_page, true);
        lv_obj_set_hidden(s_strip, true);
        lv_draw_buf_t *bg = lv_snapshot_take(s_screen, LV_COLOR_FORMAT_RGB565);
        lv_obj_set_hidden(to_page, false);
        lv_obj_set_hidden(s_strip, false);
        const bool ok = bg && h->slide_layer(0, bg->data, (int32_t)bg->header.stride, 0, 0, SCREEN_W, SCREEN_H);
        if (bg) {
            lv_draw_buf_destroy(bg);
        }
        if (!ok) {
            return false;
        }
        s_kept_bg = rain ? 0 : ui_background_gen();
    }
    return page_layer(h, 3, s_strip);
}

static void invalidate_cb(lv_event_t *e)
{
    const lv_area_t *a = lv_event_get_invalidated_area(e);
    if (s_kept_page < 0 || s_kept_dirty || !a) {
        return;
    }
    lv_area_t p;
    lv_obj_get_coords(s_page[s_kept_page], &p);
    s_kept_dirty = a->x1 <= p.x2 && a->x2 >= p.x1 && a->y1 <= p.y2 && a->y2 >= p.y1;
}

/* The slide with the background standing still (see ui_host_t.slide_layer): the page before
 * (unless the host still has it), the page after and the screen without pages, each drawn
 * once. false: not done, nothing changed. */
static bool slide_layered(int to, int dir)
{
    const ui_host_t *h = ui_host();
    if (!h->slide_layer || !h->slide_layers || !ui_background_moves()) {
        kept_drop();
        return false;
    }
    const uint32_t t0 = lv_tick_get();
    lv_obj_t *from_page = s_page[s_current], *to_page = s_page[to];
    const bool reuse = s_kept_page == s_current && !s_kept_dirty && h->slide_layer(1, NULL, 0, 0, 0, 0, 0);
    s_kept_page = -1;
    if (!reuse && !page_layer(h, 1, from_page)) {
        h->slide_layers(0, 0);
        return false;
    }
    const uint32_t t1 = lv_tick_get();
    ui_show_page(to);
    bool ok = page_layer(h, 2, to_page);
    const uint32_t t2 = lv_tick_get();
    const uint32_t bg_was = s_kept_bg;
    ok = ok && background_layer(h, to_page);
    if (!ok) {
        ESP_LOGW(TAG, "no memory for a layered page slide");
        s_kept_bg = 0;
        h->slide_layers(0, 0);
        return true;                    /* the page has changed, without a slide */
    }
    const uint32_t t3 = lv_tick_get();
    if (h->slide_layers(dir, SLIDE_MS)) {
        /* Kept from here: the redraw of the whole screen after the slide does not count. */
        s_kept_page = to;
        s_kept_dirty = false;
        ESP_LOGI(TAG, "slide: pages drawn in %u%s + %u ms, background in %u ms%s", (unsigned)(t1 - t0),
                 reuse ? " (kept)" : "", (unsigned)(t2 - t1), (unsigned)(t3 - t2),
                 bg_was && bg_was == s_kept_bg ? " (kept)" : "");
    } else {
        s_kept_bg = 0;
    }
    return true;
}

/* Change to page `to` with a slide, coming in from the right (dir 1) or the left (-1). The
 * screen as it will be is drawn once into a picture; the host slides to it from what the
 * panel shows and returns when done, and LVGL then redraws the screen as usual. When the
 * background would show moving, the pages slide over it instead (slide_layered). */
static void slide_to(int to, int dir)
{
    const ui_host_t *h = ui_host();
    if (to != s_current && slide_layered(to, dir)) {
        return;
    }
    if (!h->slide || to == s_current) {
        ui_show_page(to);
        return;
    }
    const uint32_t t0 = lv_tick_get();
    ui_show_page(to);
    lv_draw_buf_t *pic = lv_snapshot_take(s_screen, LV_COLOR_FORMAT_RGB565);
    if (!pic) {
        ESP_LOGW(TAG, "no memory for a page slide");
        return;
    }
    const uint32_t drawn_ms = lv_tick_elaps(t0);
    if (h->slide(pic->data, (int32_t)pic->header.stride, dir, STRIP_H, SLIDE_MS)) {
        ESP_LOGI(TAG, "slide: next screen drawn in %u ms", (unsigned)drawn_ms);
    }
    lv_draw_buf_destroy(pic);
}

/* A swipe that starts on the screen or a card counts. One on a sheet (scrolling the settings
 * cards) reaches the screen too, as LVGL sends a gesture to the first object that does not
 * pass it on, and must not change the page behind the sheet. */
static bool on_dashboard(lv_obj_t *o)
{
    if (o == s_screen) {
        return true;
    }
    for (; o; o = lv_obj_get_parent(o)) {
        for (int i = 0; i < MAX_PAGES; i++) {
            if (o == s_page[i]) {
                return true;
            }
        }
    }
    return false;
}

static void gesture_cb(lv_event_t *e)
{
    (void)e;
    if (s_drag.widget >= 0 || s_npages < 2 || !on_dashboard(lv_indev_get_active_obj())) {
        return;
    }
    const lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_active());
    if (dir == LV_DIR_LEFT) {
        slide_to((s_current + 1) % s_npages, 1);
    } else if (dir == LV_DIR_RIGHT) {
        slide_to((s_current + s_npages - 1) % s_npages, -1);
    }
}

void ui_swipe(int dir)
{
    if (s_npages >= 2) {
        slide_to((s_current + s_npages + (dir < 0 ? -1 : 1)) % s_npages, dir < 0 ? -1 : 1);
    }
}

static void clock_timer_cb(lv_timer_t *t)
{
    (void)t;
    ui_widgets_tick();
}

static bool s_ready;

void ui_init(int theme)
{
    ui_theme_init(theme);

    s_screen = lv_screen_active();
    lv_display_add_event_cb(lv_display_get_default(), invalidate_cb, LV_EVENT_INVALIDATE_AREA, NULL);
    lv_obj_remove_style_all(s_screen);
    lv_obj_remove_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_style(s_screen, &g_st.screen, 0);
    lv_obj_add_flag(s_screen, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_screen, gesture_cb, LV_EVENT_GESTURE, NULL);
    ui_rain_init(s_screen);

    for (int i = 0; i < MAX_PAGES; i++) {
        s_page[i] = build_page();
    }
    s_holder = build_page();
    lv_obj_add_flag(s_holder, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < widget_count(); i++) {
        s_card[i] = ui_widget_at(i)->create(s_holder);
        add_grip(s_card[i], i);
    }
    build_drag_parts();
    build_strip();
    ui_settings_init(s_screen);     /* above the pages and the strip */

    char layout[CORE_LAYOUT_TEXT] = "";
    settings_get_value("ui.layout", layout, sizeof(layout), false);
    if (!layout_parse(layout)) {
        layout_default();
    }
    restyle_drag_parts();
    layout_apply();

    ui_widgets_tick();
    ui_update_status(false, NULL);

    ui_show_page(0);
    lv_timer_create(clock_timer_cb, 1000, NULL);
    s_ready = true;
}

bool ui_ready(void)
{
    return s_ready;
}

int ui_page_count(void) { return s_npages; }
int ui_current_page(void) { return s_current; }

void ui_show_page(int idx)
{
    if (idx < 0 || idx >= s_npages) {
        return;
    }
    s_current = idx;
    for (int i = 0; i < MAX_PAGES; i++) {
        lv_obj_set_hidden(s_page[i], i != idx);
    }
    dots_show(idx);
}

void ui_set_theme(int idx)
{
    ui_theme_apply(idx);
    ui_publish("theme", ui_theme_current());    /* for widgets with styles of their own */
    restyle_drag_parts();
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

/* ================================================================== Layout == */

static int widget_count(void)
{
    return ui_widget_n() < MAX_WIDGETS ? ui_widget_n() : MAX_WIDGETS;
}

int ui_widget_count(void) { return widget_count(); }

const char *ui_widget_name(int idx)
{
    return idx >= 0 && idx < widget_count() ? ui_widget_at(idx)->name : NULL;
}

const char *ui_widget_title(int idx)
{
    return idx >= 0 && idx < widget_count() ? ui_widget_at(idx)->title : NULL;
}

const char *ui_widget_description(int idx)
{
    return idx >= 0 && idx < widget_count() ? ui_widget_at(idx)->description : NULL;
}

bool ui_set_layout(const char *layout)
{
    if (!s_screen || s_drag.lifted) {
        return false;
    }
    char cur[CORE_LAYOUT_TEXT];
    layout_format(cur, sizeof(cur));
    const bool ok = layout && layout[0] && layout_parse(layout);
    if (!ok) {
        layout_default();
    }
    char now[CORE_LAYOUT_TEXT];
    layout_format(now, sizeof(now));
    if (strcmp(cur, now) != 0) {
        layout_apply();
        ui_settings_refresh();
    }
    return ok;
}

void ui_get_layout(char *out, size_t n)
{
    layout_format(out, n);
}

bool ui_layout_enabled(int widget)
{
    return layout_find(widget, NULL, NULL);
}

int ui_layout_enabled_count(void)
{
    int n = 0;
    for (int i = 0; i < widget_count(); i++) {
        n += ui_layout_enabled(i);
    }
    return n;
}

bool ui_layout_set_enabled(int widget, bool on)
{
    if (widget < 0 || widget >= widget_count() || s_drag.widget >= 0) {
        return false;
    }
    int p = 0, slot = 0;
    const bool is_on = layout_find(widget, &p, &slot);
    if (on == is_on) {
        return true;
    }
    if (on) {
        int last = s_npages - 1;
        if (last < 0 || page_len(last) >= NEW_PAGE_FILL || !page_fits(last, widget)) {
            if (s_npages >= MAX_PAGES) {
                return false;
            }
            memset(s_lay[s_npages], EMPTY, sizeof(s_lay[0]));
            last = s_npages++;
        }
        slot_insert(last, PAGE_SLOTS, widget);
    } else {
        if (ui_layout_enabled_count() <= 1) {
            return false;               /* the dashboard keeps at least one widget */
        }
        slot_remove(p, slot);
        layout_compact();
    }
    layout_apply();
    layout_save();
    return true;
}

void ui_layout_reset(void)
{
    if (s_drag.widget >= 0) {
        return;
    }
    layout_default();
    s_current = 0;
    layout_apply();
    settings_set_value("ui.layout", "");
}
