/*
 * Falling code: an animated screen background for themes with `rain` set (Matrix).
 *
 * Columns of glyphs fall down the screen behind the cards. The rain is drawn into an image of
 * the whole screen, which is the screen's background image while such a theme is shown
 * (1.8 MB, in PSRAM on the device). LVGL draws no glyphs for it: a redraw copies the image.
 * Each step changes only the cells of the image whose glyph or brightness changed, from glyph
 * masks rendered once, and only where the image shows: cells under a card are brought up to
 * date just before LVGL redraws them (a card moved, a sheet closed).
 *
 * Redrawing costs about the same per pixel whatever is drawn, so a step has LVGL redraw only
 * the changed cells that no opaque card covers (the margins, the gaps between cards, the
 * status strip). A tail has one colour except near its ends, so a falling column changes only
 * around its head and the end of its tail. Each area LVGL redraws also costs a fixed amount,
 * so neighbouring changes are merged into one area when that is cheaper.
 *
 * Text drawn on the screen itself (the Wi-Fi name, the page dots) gets no glyphs behind it, so
 * it stays legible.
 *
 * The random numbers come from a fixed seed, so screenshots are the same on every run.
 */

#include <string.h>

#include "misc/cache/lv_cache.h"     /* lv_image_cache_drop */
#include "ui_internal.h"

#define CELL_W     20           /* grid of glyph cells, px */
#define CELL_H     24
#define COLS_MAX   (1920 / CELL_W)
#define ROWS_MAX   (480 / CELL_H)
#define STEP_MS    50           /* 20 steps per second */
#define FONT_PX    20
#define FADE       4            /* cells fading out at the end of a tail */
#define LEVEL_N    (3 + FADE)   /* head, next to the head, body, the fading cells */
#define DARK       (-1)
#define PIECE_MAX  24           /* visible parts of the screen; more covers are ignored */
#define AREA_MAX   20           /* rectangles invalidated per step, of LVGL's 32 */
#define AREA_COST_PX 6000       /* an area costs LVGL about as much as this many pixels (uibench) */
#define COVER_MAX  16
#define KEEP_MAX   8
#define KEEP_PAD   6            /* space kept clear around text in front of the rain */

/* ASCII only: the fonts are Latin subsets. */
static const char GLYPHS[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ:.=*+-<>|\"'^~#$%&";
#define GLYPH_N ((int)sizeof(GLYPHS) - 1)

typedef struct {
    int32_t  head_q8;           /* row of the head, 24.8 fixed point; negative: above the screen */
    uint16_t speed_q8;          /* rows per step, 8.8 */
    uint8_t  tail;              /* lit cells behind the head */
} drop_t;

static lv_obj_t   *s_screen;
static lv_timer_t *s_timer;
static int         s_cols, s_rows;
static drop_t      s_drop[COLS_MAX];
static uint8_t     s_glyph[COLS_MAX][ROWS_MAX];     /* index into GLYPHS */
static int8_t      s_shown[COLS_MAX][ROWS_MAX];     /* level in the image, or DARK */
static uint32_t    s_new[COLS_MAX];                 /* rows given a new glyph this step, a bit each */
static uint32_t    s_dirty[COLS_MAX];               /* rows changed in the image this step */
static uint32_t    s_rand = 0x2545F491u;

/* The image */
static uint16_t      *s_px;                         /* s_w x s_h RGB565 */
static int32_t        s_w, s_h;
static lv_image_dsc_t s_img;
static const uint16_t *s_base;                      /* what is behind the rain, or NULL: s_bg */
static uint16_t       s_bg;
static uint16_t       s_color[LEVEL_N];
static uint16_t       s_lut[LEVEL_N][256];          /* s_color[level] over s_bg, by coverage */
static uint8_t        s_mask[GLYPH_N][CELL_H][CELL_W];

static uint32_t rnd(void)
{
    /* xorshift32 */
    s_rand ^= s_rand << 13;
    s_rand ^= s_rand >> 17;
    s_rand ^= s_rand << 5;
    return s_rand;
}

static void drop_spawn(drop_t *d, bool anywhere)
{
    d->speed_q8 = (uint16_t)(64 + rnd() % 176);    /* 0.25 - 0.94 rows per step */
    d->tail = (uint8_t)(FADE + 3 + rnd() % 13);
    /* A new drop waits above the screen for a while; at start-up they are spread over it. */
    const int32_t row = anywhere ? (int32_t)(rnd() % (uint32_t)(s_rows * 2)) - s_rows
                                 : -(int32_t)(rnd() % (uint32_t)s_rows) - 1;
    d->head_q8 = row * 256;
}

/* Index into s_color: 0 head, 1 next to it, 2 the body, 3.. fading towards the end; or DARK. */
static int cell_level(const drop_t *d, int row)
{
    const int head = (int)(d->head_q8 >> 8);
    const int dist = head - row;
    if (dist < 0 || dist > d->tail) {
        return DARK;
    }
    if (dist < 2) {
        return dist;
    }
    const int from_end = d->tail - dist;                /* 0: the last cell */
    return from_end < FADE ? 3 + (FADE - 1 - from_end) : 2;
}

/* ----------------------------------------------------------------- Pixels --- */

static uint16_t to565(lv_color_t c)
{
    return (uint16_t)(((c.red & 0xF8) << 8) | ((c.green & 0xFC) << 3) | (c.blue >> 3));
}

/* fg over bg with coverage a (0..255) */
static inline uint16_t blend565(uint16_t fg, uint16_t bg, uint32_t a)
{
    uint32_t f = (fg | ((uint32_t)fg << 16)) & 0x07E0F81Fu;
    uint32_t b = (bg | ((uint32_t)bg << 16)) & 0x07E0F81Fu;
    b += ((f - b) * ((a + 4) >> 3)) >> 5;
    b &= 0x07E0F81Fu;
    return (uint16_t)(b | (b >> 16));
}

/* Render the glyphs into s_mask, each centred in its cell the way a label would place it. */
static void masks_render(const lv_font_t *font)
{
    memset(s_mask, 0, sizeof(s_mask));
    const int32_t glyph_x = (CELL_W - (int32_t)lv_font_get_glyph_width(font, '0', 0)) / 2;
    /* The rows the glyphs use, from the top of the line, to centre them as a set. */
    int32_t top = INT32_MAX, bottom = INT32_MIN;
    for (int i = 0; i < GLYPH_N; i++) {
        lv_font_glyph_dsc_t g;
        if (lv_font_get_glyph_dsc(font, &g, (uint32_t)GLYPHS[i], 0) && g.box_h > 0) {
            const int32_t y1 = (font->line_height - font->base_line) - g.box_h - g.ofs_y;
            top = LV_MIN(top, y1);
            bottom = LV_MAX(bottom, y1 + g.box_h);
        }
    }
    if (top > bottom) {
        return;
    }
    const int32_t dy = (CELL_H - (bottom - top)) / 2 - top;

    for (int i = 0; i < GLYPH_N; i++) {
        lv_font_glyph_dsc_t g;
        if (!lv_font_get_glyph_dsc(font, &g, (uint32_t)GLYPHS[i], 0) || g.box_w == 0 || g.box_h == 0 ||
            g.format <= LV_FONT_GLYPH_FORMAT_NONE || g.format >= LV_FONT_GLYPH_FORMAT_IMAGE) {
            continue;
        }
        lv_draw_buf_t *buf = lv_draw_buf_create(g.box_w, g.box_h, LV_COLOR_FORMAT_A8, LV_STRIDE_AUTO);
        if (!buf) {
            continue;
        }
        const lv_draw_buf_t *bmp = lv_font_get_glyph_bitmap(&g, buf);
        if (bmp && bmp->header.cf == LV_COLOR_FORMAT_A8) {
            const int32_t x0 = glyph_x + g.ofs_x;
            const int32_t y0 = dy + (font->line_height - font->base_line) - g.box_h - g.ofs_y;
            for (int32_t y = 0; y < (int32_t)g.box_h; y++) {
                const int32_t cy = y0 + y;
                if (cy < 0 || cy >= CELL_H) {
                    continue;
                }
                const uint8_t *src = bmp->data + (size_t)y * bmp->header.stride;
                for (int32_t x = 0; x < (int32_t)g.box_w; x++) {
                    const int32_t cx = x0 + x;
                    if (cx >= 0 && cx < CELL_W) {
                        s_mask[i][cy][cx] = src[x];
                    }
                }
            }
        }
        lv_font_glyph_release_draw_data(&g);
        lv_draw_buf_destroy(buf);
    }
}

/* Draw cell (c, r) into the image at the given level. */
static void cell_render(int c, int r, int level)
{
    const int32_t x = c * CELL_W, y = r * CELL_H;
    const int32_t w = LV_MIN(CELL_W, s_w - x), h = LV_MIN(CELL_H, s_h - y);
    uint16_t *dst = s_px + (size_t)y * s_w + x;
    const uint16_t *base = s_base ? s_base + (size_t)y * s_w + x : NULL;
    const uint8_t (*mask)[CELL_W] = s_mask[s_glyph[c][r]];
    for (int32_t j = 0; j < h; j++, dst += s_w) {
        if (level == DARK) {
            if (base) {
                memcpy(dst, base, (size_t)w * sizeof(uint16_t));
            } else {
                for (int32_t i = 0; i < w; i++) {
                    dst[i] = s_bg;
                }
            }
        } else if (base) {
            const uint16_t fg = s_color[level];
            for (int32_t i = 0; i < w; i++) {
                const uint8_t a = mask[j][i];
                dst[i] = a ? blend565(fg, base[i], a) : base[i];
            }
        } else {
            const uint16_t *lut = s_lut[level];
            for (int32_t i = 0; i < w; i++) {
                dst[i] = lut[mask[j][i]];
            }
        }
        if (base) {
            base += s_w;
        }
    }
}

/* ------------------------------------------------------- What shows through --- */

/* lv_area_intersect() is private in LVGL 9. */
static bool area_intersect(lv_area_t *res, const lv_area_t *a, const lv_area_t *b)
{
    res->x1 = LV_MAX(a->x1, b->x1);
    res->y1 = LV_MAX(a->y1, b->y1);
    res->x2 = LV_MIN(a->x2, b->x2);
    res->y2 = LV_MIN(a->y2, b->y2);
    return res->x1 <= res->x2 && res->y1 <= res->y2;
}

/* The largest rectangle an opaque object paints for sure: its area inside the rounded corners. */
static bool opaque_area(lv_obj_t *o, lv_area_t *out)
{
    if (lv_obj_is_hidden(o) || lv_obj_get_style_opa(o, LV_PART_MAIN) < LV_OPA_COVER ||
        lv_obj_get_style_bg_opa(o, LV_PART_MAIN) < LV_OPA_COVER ||
        lv_obj_get_style_transform_scale_x(o, LV_PART_MAIN) != LV_SCALE_NONE ||
        lv_obj_get_style_transform_scale_y(o, LV_PART_MAIN) != LV_SCALE_NONE ||
        lv_obj_get_style_transform_rotation(o, LV_PART_MAIN) != 0) {
        return false;
    }
    lv_obj_get_coords(o, out);
    const int32_t w = lv_area_get_width(out), h = lv_area_get_height(out);
    int32_t r = lv_obj_get_style_radius(o, LV_PART_MAIN);
    if (r > LV_MIN(w, h) / 2) {
        r = LV_MIN(w, h) / 2;
    }
    if (r > 0) {
        const int32_t inset = r - ((r * 181) >> 8) + 1;     /* r * (1 - 1/sqrt(2)) */
        lv_area_increase(out, -inset, -inset);
    }
    return lv_area_get_width(out) > 0 && lv_area_get_height(out) > 0;
}

typedef struct {
    lv_area_t cover[COVER_MAX];     /* opaque: what lies under them needs no redraw */
    int ncover;
    lv_area_t keep[KEEP_MAX];       /* see-through, e.g. the Wi-Fi name and page dots: */
    int nkeep;                      /* no glyphs behind them, so they stay legible */
} front_t;

/* Object o, `depth` levels below the screen, clipped to its parent's `clip`: an opaque one
 * covers the rain (a card, a settings sheet), a see-through one near the top is looked into
 * (a page of cards, the status strip), anything else must stay clear of glyphs. */
static void front_add(front_t *f, lv_obj_t *o, const lv_area_t *clip, int depth)
{
    if (lv_obj_is_hidden(o)) {
        return;
    }
    lv_area_t a;
    if (o != s_screen && opaque_area(o, &a)) {
        if (f->ncover < COVER_MAX && area_intersect(&a, &a, clip)) {
            f->cover[f->ncover++] = a;
        }
        return;
    }
    const uint32_t cnt = lv_obj_get_child_count(o);
    if (depth < 2 && cnt > 0) {
        lv_obj_get_coords(o, &a);
        if (area_intersect(&a, &a, clip)) {
            for (uint32_t i = 0; i < cnt; i++) {
                front_add(f, lv_obj_get_child(o, (int32_t)i), &a, depth + 1);
            }
        }
        return;
    }
    if (f->nkeep < KEEP_MAX) {
        lv_obj_get_coords(o, &a);
        lv_area_increase(&a, KEEP_PAD, KEEP_PAD);
        f->keep[f->nkeep++] = a;
    }
}

/* What is in front of the rain. */
static void front_get(front_t *f)
{
    f->ncover = f->nkeep = 0;
    if (s_screen) {
        const lv_area_t all = { 0, 0, s_w - 1, s_h - 1 };
        front_add(f, s_screen, &all, 0);
    }
}

static uint32_t row_bits(int r1, int r2)
{
    return (r2 >= 31 ? 0xFFFFFFFFu : ((1u << (r2 + 1)) - 1)) & ~((1u << r1) - 1);
}

/* A bit per row for each column: the cells that must stay clear, and those wholly covered. */
static void cell_masks(const front_t *f, uint32_t keep[COLS_MAX], uint32_t hidden[COLS_MAX])
{
    memset(keep, 0, COLS_MAX * sizeof(uint32_t));
    memset(hidden, 0, COLS_MAX * sizeof(uint32_t));
    const lv_area_t grid = { 0, 0, s_cols * CELL_W - 1, s_rows * CELL_H - 1 };
    for (int i = 0; i < f->ncover; i++) {
        const lv_area_t *a = &f->cover[i];
        const int c1 = LV_MAX(0, (a->x1 + CELL_W - 1) / CELL_W), c2 = LV_MIN(s_cols, (a->x2 + 1) / CELL_W) - 1;
        const int r1 = LV_MAX(0, (a->y1 + CELL_H - 1) / CELL_H), r2 = LV_MIN(s_rows, (a->y2 + 1) / CELL_H) - 1;
        if (c1 <= c2 && r1 <= r2) {
            for (int c = c1; c <= c2; c++) {
                hidden[c] |= row_bits(r1, r2);
            }
        }
    }
    for (int i = 0; i < f->nkeep; i++) {
        lv_area_t a;
        if (!area_intersect(&a, &f->keep[i], &grid)) {
            continue;
        }
        const uint32_t rows = row_bits(a.y1 / CELL_H, a.y2 / CELL_H);
        for (int c = a.x1 / CELL_W; c <= a.x2 / CELL_W; c++) {
            keep[c] |= rows;
        }
    }
}

typedef struct {
    lv_area_t a[PIECE_MAX];
    int n;
} pieces_t;

/* Remove `cut` from every piece; rows above and below it keep their full width. If the
 * result would not fit, nothing changes (more is redrawn than needed, which is harmless). */
static void pieces_cut(pieces_t *p, const lv_area_t *cut)
{
    pieces_t res = { .n = 0 };
    for (int i = 0; i < p->n; i++) {
        const lv_area_t *a = &p->a[i];
        lv_area_t is;
        if (!area_intersect(&is, a, cut)) {
            if (res.n >= PIECE_MAX) {
                return;
            }
            res.a[res.n++] = *a;
            continue;
        }
        if (res.n + 4 > PIECE_MAX) {
            return;
        }
        if (a->y1 < is.y1) lv_area_set(&res.a[res.n++], a->x1, a->y1, a->x2, is.y1 - 1);
        if (is.y2 < a->y2) lv_area_set(&res.a[res.n++], a->x1, is.y2 + 1, a->x2, a->y2);
        if (a->x1 < is.x1) lv_area_set(&res.a[res.n++], a->x1, is.y1, is.x1 - 1, is.y2);
        if (is.x2 < a->x2) lv_area_set(&res.a[res.n++], is.x2 + 1, is.y1, a->x2, is.y2);
    }
    *p = res;
}

/* ------------------------------------------------------------------- Step --- */

/* Move the drops and give some cells new glyphs (marked in s_new). */
static void advance(void)
{
    for (int c = 0; c < s_cols; c++) {
        drop_t *d = &s_drop[c];
        const int before = (int)(d->head_q8 >> 8);
        d->head_q8 += d->speed_q8;
        const int head = (int)(d->head_q8 >> 8);
        if (head != before && head >= 0 && head < s_rows) {
            s_glyph[c][head] = (uint8_t)(rnd() % GLYPH_N);          /* the head writes a new glyph */
            s_new[c] |= 1u << head;
        }
        if (head - d->tail >= s_rows) {
            drop_spawn(d, false);
        }
        /* Now and then a glyph in the body changes. */
        if (rnd() % 32 == 0) {
            const int r = head - 2 - (int)(rnd() % (d->tail - 1u));
            if (r >= 0 && r < s_rows) {
                s_glyph[c][r] = (uint8_t)(rnd() % GLYPH_N);
                s_new[c] |= 1u << r;
            }
        }
    }
}

/* Bring the image up to date where it may show; the cells changed are marked in s_dirty.
 * Hidden cells are left as they are until they show again: writing the image costs about as
 * much as LVGL drawing it, as PSRAM is slow to write a column of cells. */
static void update_image(const uint32_t keep[COLS_MAX], const uint32_t hidden[COLS_MAX])
{
    for (int c = 0; c < s_cols; c++) {
        const drop_t *d = &s_drop[c];
        for (int r = 0; r < s_rows; r++) {
            const uint32_t bit = 1u << r;
            if (hidden[c] & bit) {
                continue;
            }
            const int8_t want = (int8_t)((keep[c] & bit) ? DARK : cell_level(d, r));
            if (want != s_shown[c][r] || (want != DARK && (s_new[c] & bit))) {
                s_shown[c][r] = want;
                cell_render(c, r, want);
                s_dirty[c] |= bit;
            }
        }
        s_new[c] &= hidden[c];
    }
}

typedef struct {
    lv_area_t a[AREA_MAX];
    int n;
} areas_t;

static void areas_add(areas_t *out, const lv_area_t *a)
{
    if (out->n < AREA_MAX) {
        out->a[out->n++] = *a;
        return;
    }
    /* Out of rectangles: grow the last one. Still far less than the whole screen. */
    lv_area_t *l = &out->a[out->n - 1];
    l->x1 = LV_MIN(l->x1, a->x1);
    l->y1 = LV_MIN(l->y1, a->y1);
    l->x2 = LV_MAX(l->x2, a->x2);
    l->y2 = LV_MAX(l->y2, a->y2);
}

/* Pixels of the cells c1..c2 x r1..r2 within piece p, plus what redrawing an area costs LVGL
 * besides its pixels (finding what to draw, setting up the layer): about as much as
 * AREA_COST_PX pixels on the device. Neighbouring changes are merged when that is cheaper. */
static int32_t area_cost(const lv_area_t *p, int c1, int c2, int r1, int r2)
{
    const int32_t w = LV_MIN(p->x2, c2 * CELL_W + CELL_W - 1) - LV_MAX(p->x1, c1 * CELL_W) + 1;
    const int32_t h = LV_MIN(p->y2, r2 * CELL_H + CELL_H - 1) - LV_MAX(p->y1, r1 * CELL_H) + 1;
    return AREA_COST_PX + LV_MAX(w, 0) * LV_MAX(h, 0);
}

static int lowest(uint32_t m) { return __builtin_ctz(m); }
static int highest(uint32_t m) { return 31 - __builtin_clz(m); }

/* The changed cells within piece p, as few rectangles as pays: runs of neighbouring columns,
 * each cut where a gap in its rows is worth leaving out. */
static void piece_areas(const lv_area_t *p, areas_t *out)
{
    const int c1 = LV_MAX(0, p->x1 / CELL_W), c2 = LV_MIN(s_cols - 1, p->x2 / CELL_W);
    const int r1 = LV_MAX(0, p->y1 / CELL_H), r2 = LV_MIN(s_rows - 1, p->y2 / CELL_H);
    if (c1 > c2 || r1 > r2) {
        return;
    }
    const uint32_t rows = row_bits(r1, r2);

    struct { int c1, c2; uint32_t rows; } run[COLS_MAX];
    int n = 0;
    for (int c = c1; c <= c2; c++) {
        const uint32_t m = s_dirty[c] & rows;
        if (!m) {
            continue;
        }
        if (n > 0) {
            const uint32_t u = run[n - 1].rows | m;
            const int32_t apart = area_cost(p, run[n - 1].c1, run[n - 1].c2, lowest(run[n - 1].rows),
                                            highest(run[n - 1].rows)) + area_cost(p, c, c, lowest(m), highest(m));
            if (area_cost(p, run[n - 1].c1, c, lowest(u), highest(u)) <= apart) {
                run[n - 1].c2 = c;
                run[n - 1].rows = u;
                continue;
            }
        }
        run[n].c1 = run[n].c2 = c;
        run[n].rows = m;
        n++;
    }
    for (int i = 0; i < n; i++) {
        /* Runs of rows, a gap bridged when that is cheaper than another area. */
        const int ca = run[i].c1, cb = run[i].c2;
        const uint32_t m = run[i].rows;
        int lo = -1, hi = -1;
        for (int r = lowest(m); r <= highest(m); r++) {
            if (!(m & (1u << r))) {
                continue;
            }
            if (lo >= 0 && area_cost(p, ca, cb, lo, r) > area_cost(p, ca, cb, lo, hi) + area_cost(p, ca, cb, r, r)) {
                lv_area_t a = { ca * CELL_W, lo * CELL_H, cb * CELL_W + CELL_W - 1, hi * CELL_H + CELL_H - 1 };
                lv_area_t is;
                if (area_intersect(&is, &a, p)) {
                    areas_add(out, &is);
                }
                lo = -1;
            }
            if (lo < 0) {
                lo = r;
            }
            hi = r;
        }
        lv_area_t a = { ca * CELL_W, lo * CELL_H, cb * CELL_W + CELL_W - 1, hi * CELL_H + CELL_H - 1 };
        lv_area_t is;
        if (area_intersect(&is, &a, p)) {
            areas_add(out, &is);
        }
    }
}

/* Update the image where it shows, and have LVGL redraw what changed. */
static void sync(void)
{
    if (!s_px || !s_screen) {
        return;
    }
    lv_obj_update_layout(s_screen);
    front_t front;
    front_get(&front);
    uint32_t keep[COLS_MAX], hidden[COLS_MAX];
    cell_masks(&front, keep, hidden);
    update_image(keep, hidden);

    /* Invalidate what changed where it shows. The screen's coordinates are the image's. */
    pieces_t vis = { .n = 1 };
    lv_area_set(&vis.a[0], 0, 0, s_w - 1, s_h - 1);
    for (int i = 0; i < front.ncover && vis.n > 0; i++) {
        pieces_cut(&vis, &front.cover[i]);
    }
    areas_t out = { .n = 0 };
    for (int i = 0; i < vis.n; i++) {
        piece_areas(&vis.a[i], &out);
    }
    for (int i = 0; i < out.n; i++) {
        lv_obj_invalidate_area(s_screen, &out.a[i]);
    }
    memset(s_dirty, 0, sizeof(s_dirty));
}

static void step_cb(lv_timer_t *t)
{
    (void)t;
    if (s_px) {
        advance();
        sync();
    }
}

/* Before LVGL redraws: cells that were hidden and now show (a card moved, a sheet closed) are
 * brought up to date. LVGL already redraws where they are. */
static void refr_start_cb(lv_event_t *e)
{
    (void)e;
    sync();
}

/* ----------------------------------------------------------------- Public --- */

static void rain_stop(void)
{
    if (s_timer) {
        lv_timer_pause(s_timer);
    }
    if (s_px) {
        lv_image_cache_drop(&s_img);
        lv_free(s_px);
        s_px = NULL;
    }
    s_base = NULL;
}

/* The grid and the drops, once: the rain carries on where it was when the theme comes back. */
static void grid_init(int32_t w, int32_t h)
{
    s_cols = LV_MIN(COLS_MAX, (w + CELL_W - 1) / CELL_W);
    s_rows = LV_MIN(ROWS_MAX, (h + CELL_H - 1) / CELL_H);
    for (int c = 0; c < s_cols; c++) {
        drop_spawn(&s_drop[c], true);
        for (int r = 0; r < s_rows; r++) {
            s_glyph[c][r] = (uint8_t)(rnd() % GLYPH_N);
        }
    }
}

void ui_rain_init(lv_obj_t *screen)
{
    s_screen = screen;
    lv_display_add_event_cb(lv_obj_get_display(screen), refr_start_cb, LV_EVENT_REFR_START, NULL);
}

const lv_image_dsc_t *ui_rain_background(const ui_theme_t *t, const uint16_t *base, int32_t w, int32_t h)
{
    if (!t->rain) {
        rain_stop();
        return NULL;
    }
    if (s_px && (w != s_w || h != s_h)) {
        rain_stop();
    }
    if (!s_px) {
        s_px = lv_malloc((size_t)w * h * sizeof(uint16_t));
        if (!s_px) {
            LV_LOG_WARN("no memory for the falling code");
            rain_stop();
            return NULL;
        }
        s_w = w;
        s_h = h;
    }
    if (!s_cols) {
        grid_init(w, h);
    }
    lv_image_cache_drop(&s_img);
    s_img = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = (uint32_t)w, .h = (uint32_t)h,
                    .stride = (uint32_t)w * sizeof(uint16_t) },
        .data_size = (uint32_t)w * h * sizeof(uint16_t),
        .data = (const uint8_t *)s_px,
    };

    /* The head is almost white, the body a dimmed accent colour fading into the background
     * at the end. */
    masks_render(ui_font(UI_MONO, UI_REGULAR, FONT_PX));
    const lv_color_t accent = lv_color_hex(t->accent), bg = lv_color_hex(t->bg);
    lv_color_t col[LEVEL_N];
    col[0] = lv_color_mix(lv_color_white(), accent, 170);
    col[1] = lv_color_mix(accent, bg, 235);
    col[2] = lv_color_mix(accent, bg, 170);
    for (int i = 0; i < FADE; i++) {
        col[3 + i] = lv_color_mix(accent, bg, (lv_opa_t)(130 - i * 100 / (FADE - 1)));   /* 130 .. 30 */
    }
    s_base = base;
    s_bg = to565(bg);
    for (int l = 0; l < LEVEL_N; l++) {
        s_color[l] = to565(col[l]);
        for (int a = 0; a < 256; a++) {
            s_lut[l][a] = to565(lv_color_mix(col[l], bg, (lv_opa_t)a));
        }
    }

    /* The whole image: the background, then every lit cell. */
    if (base) {
        memcpy(s_px, base, (size_t)w * h * sizeof(uint16_t));
    } else {
        for (size_t i = 0; i < (size_t)w * h; i++) {
            s_px[i] = s_bg;
        }
    }
    front_t front;
    front_get(&front);
    uint32_t keep[COLS_MAX], hidden[COLS_MAX];
    cell_masks(&front, keep, hidden);
    memset(hidden, 0, sizeof(hidden));
    memset(s_shown, DARK, sizeof(s_shown));
    memset(s_new, 0, sizeof(s_new));
    update_image(keep, hidden);
    memset(s_dirty, 0, sizeof(s_dirty));

    if (!s_timer) {
        s_timer = lv_timer_create(step_cb, STEP_MS, NULL);
    }
    lv_timer_resume(s_timer);
    return &s_img;
}
