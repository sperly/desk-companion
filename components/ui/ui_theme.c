/*
 * Themes.
 *
 * A theme is a table of colours and shape parameters. Every widget uses the
 * shared styles in g_st, and applying a theme rewrites those styles in place,
 * so switching themes restyles the whole UI live without rebuilding anything.
 * The order here must match theme_id_t in settings.h.
 *
 * THEME_DEFS holds the themes as designed; THEMES is what is shown. They differ only for
 * Aurora, whose colours and glass the user can change (ui.aurora.*, see aurora_custom()).
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "misc/cache/lv_cache.h"     /* lv_image_cache_drop */
#include "ui_internal.h"

static const ui_theme_t THEME_DEFS[] = {
    {
        .name = "Midnight",
        .description = "Deep blue, soft cards, cool accents",
        .family = UI_SANS, .digits = UI_SANS, .dark = true,
        .bg_mode = UI_BG_VERTICAL, .bg = 0x0A0F20, .bg2 = 0x151D3B,
        .card = 0x18213F, .card_opa = 255, .card_border = 0x2A3664, .card_border_opa = 255, .card_border_w = 2,
        .card_radius = 30, .shadow_w = 0,
        .text = 0xEAF0FF, .muted = 0x8D99C2, .accent = 0x6A97FF, .accent2 = 0x39D5BE, .on_accent = 0x0A1230,
        .divider = 0x2B3866,
        .flap = 0x222E57, .flap_text = 0xF4F7FF, .flap_split = 0x0A0F20, .flap_radius = 18, .flap_split_w = 4,
    },
    {
        .name = "Daylight",
        .description = "Bright and airy, dark flip cards",
        .family = UI_SANS, .digits = UI_SANS, .dark = false,
        .bg_mode = UI_BG_VERTICAL, .bg = 0xF1F4F9, .bg2 = 0xDDE4EF,
        .card = 0xFFFFFF, .card_opa = 255, .card_border = 0xD5DCE8, .card_border_opa = 255, .card_border_w = 1,
        .card_radius = 30, .shadow_w = 30, .shadow_color = 0x6F7FA5, .shadow_opa = 70,
        .text = 0x1B2234, .muted = 0x687390, .accent = 0x2F6BFF, .accent2 = 0xFF8A3D, .on_accent = 0xFFFFFF,
        .divider = 0xE3E8F1,
        .flap = 0x262E45, .flap_text = 0xFFFFFF, .flap_split = 0xFFFFFF, .flap_radius = 18, .flap_split_w = 4,
    },
    {
        .name = "Amber",
        .description = "Departure-board monochrome, easy on the eyes at night",
        .family = UI_MONO, .digits = UI_MONO, .dark = true,
        .bg_mode = UI_BG_FLAT, .bg = 0x050301, .bg2 = 0x050301,
        .card = 0x0D0A04, .card_opa = 255, .card_border = 0x4A3510, .card_border_opa = 255, .card_border_w = 2,
        .card_radius = 8, .shadow_w = 0,
        .text = 0xFFB400, .muted = 0x9C6C0E, .accent = 0xFFC93C, .accent2 = 0xFF7A18, .on_accent = 0x120C00,
        .divider = 0x3A290C,
        .flap = 0x1B1406, .flap_text = 0xFFB400, .flap_split = 0x000000, .flap_radius = 6, .flap_split_w = 6,
    },
    {
        .name = "Aurora",
        .description = "Dark violet gradient with glassy cards and neon accents",
        .family = UI_SANS, .digits = UI_SANS, .dark = true,
        .bg_mode = UI_BG_HORIZONTAL, .bg = 0x09123A, .bg2 = 0x3A1257,
        .card = 0x7C70E8, .card_opa = 51, .card_border = 0xB5ACFF, .card_border_opa = 80, .card_border_w = 2,
        .card_radius = 38, .shadow_w = 0,
        .text = 0xFFFFFF, .muted = 0xB7B0E0, .accent = 0x7CF5D2, .accent2 = 0xFF7AC8, .on_accent = 0x10133A,
        .divider = 0x5A4FA0,
        .flap = 0x3A2E86, .flap_text = 0xFFFFFF, .flap_split = 0x120B3A, .flap_radius = 26, .flap_split_w = 3,
    },
    {
        .name = "Paper",
        .description = "High contrast, flat black on warm white",
        .family = UI_SANS, .digits = UI_SANS, .dark = false,
        .bg_mode = UI_BG_FLAT, .bg = 0xF2EFE7, .bg2 = 0xF2EFE7,
        .card = 0xF2EFE7, .card_opa = 255, .card_border = 0x15150F, .card_border_opa = 255, .card_border_w = 3,
        .card_radius = 0, .shadow_w = 0,
        .text = 0x15150F, .muted = 0x5C5A50, .accent = 0x15150F, .accent2 = 0xC1342A, .on_accent = 0xF2EFE7,
        .divider = 0x15150F,
        .flap = 0x15150F, .flap_text = 0xF2EFE7, .flap_split = 0xF2EFE7, .flap_radius = 0, .flap_split_w = 5,
    },
    {
        .name = "Clockwork",
        .description = "Steampunk: brass and leather, serif type, rivet-edged cards",
        .family = UI_SERIF, .digits = UI_SERIF, .dark = true,
        .bg_mode = UI_BG_VERTICAL, .bg = 0x21160B, .bg2 = 0x4A2E17,
        .card = 0x2B1C0F, .card_opa = 255, .card_border = 0xB8893E, .card_border_opa = 255, .card_border_w = 3,
        .card_radius = 10, .shadow_w = 14, .shadow_color = 0x000000, .shadow_opa = 90,
        .text = 0xF3E3BF, .muted = 0xB59A6A, .accent = 0xE0A84A, .accent2 = 0xC4683A, .on_accent = 0x2A1A0A,
        .divider = 0x6B4A22,
        .flap = 0x3A2513, .flap_text = 0xF6E4B8, .flap_split = 0x140B05, .flap_radius = 12, .flap_split_w = 5,
    },
    {
        .name = "Matrix",
        .description = "Green phosphor on black, monospace, sharp edges",
        .family = UI_MONO, .digits = UI_MONO, .dark = true,
        .bg_mode = UI_BG_FLAT, .bg = 0x000000, .bg2 = 0x000000, .rain = true,
        .card = 0x010D05, .card_opa = 255, .card_border = 0x0E5A22, .card_border_opa = 255, .card_border_w = 1,
        .card_radius = 0, .shadow_w = 0,
        .text = 0x3CFF6E, .muted = 0x1F9A45, .accent = 0x00FF41, .accent2 = 0x9CFF3A, .on_accent = 0x001A07,
        .divider = 0x0F4F22,
        .flap = 0x031A0A, .flap_text = 0x00FF41, .flap_split = 0x000000, .flap_radius = 0, .flap_split_w = 4,
    },
};

#define THEME_COUNT ((int)(sizeof(THEME_DEFS) / sizeof(THEME_DEFS[0])))

static ui_theme_t THEMES[THEME_COUNT];
static bool s_themes_ready;

ui_styles_t g_st;
static int s_theme = 0;
static bool s_ready;

static void themes_build(void);

static const ui_theme_t *themes(void)
{
    if (!s_themes_ready) {
        themes_build();
    }
    return THEMES;
}

/* Names come from the designed table: the settings registry asks for them before start-up. */
int ui_theme_count(void) { return THEME_COUNT; }
const char *ui_theme_name(int i) { return i >= 0 && i < THEME_COUNT ? THEME_DEFS[i].name : "?"; }
const char *ui_theme_description(int i) { return i >= 0 && i < THEME_COUNT ? THEME_DEFS[i].description : ""; }
int ui_get_theme(void) { return s_theme; }
const ui_theme_t *ui_theme_current(void) { return &themes()[s_theme]; }
const ui_theme_t *ui_theme_at(int i) { return i >= 0 && i < THEME_COUNT ? &themes()[i] : NULL; }

/* ---------------------------------------------------------------- Aurora --- */

/*
 * Aurora's settings: the two ends of the background gradient, the widgets' cards, the text
 * and the two highlights, each "#RRGGBB" ("" = as designed), and the glass, how see-through
 * the cards are in percent. The colours that go with them follow when one is changed:
 *   background  the dividers and flip-clock flaps keep their place relative to it (hue
 *               turned, saturation and lightness scaled alike), and so do the cards and
 *               their borders unless the cards have a colour of their own;
 *   widgets     the card borders are a lighter shade of it;
 *   text        the muted text is mixed from it and the cards, the clock digits use it;
 *   highlight 1 the text on highlighted fills turns dark or light to stay readable.
 * When a colour is as designed, what goes with it stays as designed too.
 */
#define AURORA_NAME "Aurora"

static const char *const AURORA_KEYS[UI_AURORA_COLORS] = {
    "ui.aurora.bg", "ui.aurora.bg2", "ui.aurora.card", "ui.aurora.text", "ui.aurora.accent", "ui.aurora.accent2",
};

static const char *const AURORA_LABELS[UI_AURORA_COLORS] = {
    "Background left", "Background right", "Widgets", "Text", "Highlight 1", "Highlight 2",
};

int ui_aurora_theme(void)
{
    for (int i = 0; i < THEME_COUNT; i++) {
        if (strcmp(THEME_DEFS[i].name, AURORA_NAME) == 0) {
            return i;
        }
    }
    return -1;
}

const char *ui_aurora_key(int which)
{
    return which >= 0 && which < UI_AURORA_COLORS ? AURORA_KEYS[which] : "";
}

const char *ui_aurora_label(int which)
{
    return which >= 0 && which < UI_AURORA_COLORS ? AURORA_LABELS[which] : "";
}

static uint32_t aurora_pick(const ui_theme_t *t, int which)
{
    switch (which) {
    case UI_AURORA_BG: return t->bg;
    case UI_AURORA_BG2: return t->bg2;
    case UI_AURORA_CARD: return t->card;
    case UI_AURORA_TEXT: return t->text;
    case UI_AURORA_ACCENT: return t->accent;
    default: return t->accent2;
    }
}

uint32_t ui_aurora_default(int which)
{
    const int idx = ui_aurora_theme();
    return idx < 0 ? 0 : aurora_pick(&THEME_DEFS[idx], which);
}

uint32_t ui_aurora_color(int which)
{
    const int idx = ui_aurora_theme();
    return idx < 0 ? 0 : aurora_pick(&themes()[idx], which);
}

/* "#RRGGBB" or "RRGGBB" to 0xRRGGBB; false for anything else. */
bool ui_color_parse(const char *s, uint32_t *out)
{
    if (s[0] == '#') {
        s++;
    }
    if (strlen(s) != 6) {
        return false;
    }
    char *end = NULL;
    const unsigned long v = strtoul(s, &end, 16);
    if (*end) {
        return false;
    }
    *out = (uint32_t)v;
    return true;
}

static uint32_t setting_color(const char *key, uint32_t def)
{
    char v[16] = "";
    uint32_t c;
    if (settings_get_value(key, v, sizeof(v), false) != ESP_OK || !v[0] || !ui_color_parse(v, &c)) {
        return def;
    }
    return c;
}

int ui_aurora_glass(void)
{
    const int g = (int)settings_get_int("ui.aurora.glass", UI_AURORA_GLASS_DEFAULT);
    return g < 0 ? 0 : g > 100 ? 100 : g;
}

/* Hue in degrees, saturation and value 0-1. */
typedef struct {
    float h, s, v;
} hsv_t;

static hsv_t to_hsv(uint32_t c)
{
    const float r = ((c >> 16) & 0xFF) / 255.0f, g = ((c >> 8) & 0xFF) / 255.0f, b = (c & 0xFF) / 255.0f;
    const float mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b)), d = mx - mn;
    hsv_t o = { 0, mx > 0 ? d / mx : 0, mx };
    if (d > 0) {
        o.h = mx == r ? 60.0f * fmodf((g - b) / d, 6.0f) : mx == g ? 60.0f * ((b - r) / d + 2) : 60.0f * ((r - g) / d + 4);
        if (o.h < 0) {
            o.h += 360.0f;
        }
    }
    return o;
}

uint32_t ui_color_hsv(float h, float s, float v)
{
    h = fmodf(h, 360.0f);
    if (h < 0) {
        h += 360.0f;
    }
    s = fminf(fmaxf(s, 0), 1);
    v = fminf(fmaxf(v, 0), 1);
    const float c = v * s, x = c * (1 - fabsf(fmodf(h / 60.0f, 2) - 1)), m = v - c;
    float r = 0, g = 0, b = 0;
    switch ((int)(h / 60.0f) % 6) {
    case 0: r = c; g = x; break;
    case 1: r = x; g = c; break;
    case 2: g = c; b = x; break;
    case 3: g = x; b = c; break;
    case 4: r = x; b = c; break;
    default: r = c; b = x; break;
    }
    return ((uint32_t)lroundf((r + m) * 255) << 16) | ((uint32_t)lroundf((g + m) * 255) << 8) |
           (uint32_t)lroundf((b + m) * 255);
}

void ui_color_to_hsv(uint32_t c, float *h, float *s, float *v)
{
    const hsv_t o = to_hsv(c);
    *h = o.h;
    *s = o.s;
    *v = o.v;
}

static uint32_t mix(uint32_t a, uint32_t b, int a_parts)      /* a_parts of 255 from a */
{
    uint32_t o = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        const int ca = (a >> sh) & 0xFF, cb = (b >> sh) & 0xFF;
        o |= (uint32_t)((ca * a_parts + cb * (255 - a_parts) + 127) / 255) << sh;
    }
    return o;
}

/* Perceived lightness, 0-1 (Rec. 601 weights). */
static float lum(uint32_t c)
{
    return (((c >> 16) & 0xFF) * 0.299f + ((c >> 8) & 0xFF) * 0.587f + (c & 0xFF) * 0.114f) / 255.0f;
}

/* A designed colour moved the way the background moved: hue turned by dh and saturation
 * scaled by ks, at the designed colour's lightness times kl. Lightness rather than HSV value,
 * since a yellow looks much lighter than a violet of the same value. */
static uint32_t follow(uint32_t c, float dh, float ks, float kl)
{
    const hsv_t o = to_hsv(c);
    const float want = fminf(lum(c) * kl, 1.0f);
    float v = o.v;
    uint32_t out = ui_color_hsv(o.h + dh, o.s * ks, v);
    for (int i = 0; i < 4 && lum(out) > 0.001f; i++) {      /* lightness is nearly linear in value */
        v = fminf(v * want / lum(out), 1.0f);
        out = ui_color_hsv(o.h + dh, o.s * ks, v);
    }
    return out;
}

static void aurora_custom(ui_theme_t *t, const ui_theme_t *def)
{
    t->bg = setting_color(AURORA_KEYS[UI_AURORA_BG], def->bg);
    t->bg2 = setting_color(AURORA_KEYS[UI_AURORA_BG2], def->bg2);
    t->text = setting_color(AURORA_KEYS[UI_AURORA_TEXT], def->text);
    t->accent = setting_color(AURORA_KEYS[UI_AURORA_ACCENT], def->accent);
    t->accent2 = setting_color(AURORA_KEYS[UI_AURORA_ACCENT2], def->accent2);
    t->card_opa = (uint8_t)((100 - ui_aurora_glass()) * 255 / 100);

    if (t->bg != def->bg || t->bg2 != def->bg2) {
        const uint32_t was_c = mix(def->bg, def->bg2, 128), now_c = mix(t->bg, t->bg2, 128);
        const hsv_t was = to_hsv(was_c), now = to_hsv(now_c);
        const float dh = now.h - was.h;
        const float ks = was.s > 0 ? now.s / was.s : 1, kl = lum(was_c) > 0 ? lum(now_c) / lum(was_c) : 1;
        /* The glass keeps its lightness; what is drawn in the background's own shade follows it. */
        t->card = follow(def->card, dh, ks, 1);
        t->card_border = follow(def->card_border, dh, ks, 1);
        t->divider = follow(def->divider, dh, ks, kl);
        t->flap = follow(def->flap, dh, ks, kl);
        t->flap_split = follow(def->flap_split, dh, ks, kl);
    }
    const uint32_t card = setting_color(AURORA_KEYS[UI_AURORA_CARD], def->card);
    if (card != def->card) {
        t->card = card;
        t->card_border = mix(0xFFFFFF, card, 115);
    }
    if (t->text != def->text || t->card != def->card) {
        t->muted = mix(t->text, t->card, 150);
    }
    if (t->text != def->text) {
        t->flap_text = t->text;
    }
    if (t->accent != def->accent) {
        const uint32_t a = t->accent;
        const int lum = (int)(((a >> 16) & 0xFF) * 299 + ((a >> 8) & 0xFF) * 587 + (a & 0xFF) * 114) / 1000;
        t->on_accent = lum > 140 ? def->on_accent : 0xFFFFFF;
    }
}

static void themes_build(void)
{
    memcpy(THEMES, THEME_DEFS, sizeof(THEMES));
    const int a = ui_aurora_theme();
    if (a >= 0) {
        aurora_custom(&THEMES[a], &THEME_DEFS[a]);
    }
    s_themes_ready = true;
}

static bool s_aurora_hold, s_aurora_pending;

void ui_aurora_hold(bool hold)
{
    s_aurora_hold = hold;
    if (!hold && s_aurora_pending) {
        s_aurora_pending = false;
        ui_aurora_reload();
    }
}

void ui_aurora_reload(void)
{
    if (s_aurora_hold) {
        s_aurora_pending = true;
        return;
    }
    themes_build();
    if (s_ready && s_theme == ui_aurora_theme()) {
        ui_set_theme(s_theme);          /* restyles everything, settings included */
    } else if (s_ready) {
        ui_settings_refresh();          /* the Aurora tile shows its colours */
    }
}

static void st_reset(lv_style_t *s)
{
    if (s_ready) {
        lv_style_reset(s);
    } else {
        lv_style_init(s);
    }
}

#define C(x) lv_color_hex(x)

static void text_style(lv_style_t *s, const lv_font_t *font, uint32_t color)
{
    st_reset(s);
    lv_style_set_text_font(s, font);
    lv_style_set_text_color(s, C(color));
}

static void icon_style(lv_style_t *s, bool weather, int px, uint32_t color)
{
    text_style(s, ui_icon_font(weather, px), color);
}

/* ------------------------------------------------------------ Background --- */

/*
 * The screen background is the theme's colour or gradient, or the image the user chose for
 * the theme (ui.backgrounds). One image is kept, decoded to the screen's size (in PSRAM on
 * the device): the current theme's. Drawing it is a copy of 1.8 MB per full repaint, about
 * 23 ms on the device (uibench); a gradient or colour is cheaper.
 */
#define BG_W        1920
#define BG_H        480
#define BG_SETTING  "ui.backgrounds"
#define BG_LIST_MAX 400

static uint16_t *s_bg_px;
static lv_image_dsc_t s_bg_img;
static char s_bg_key[UI_BG_NAME_MAX + 16];      /* what s_bg_px holds, "file:lake.jpg" */
static char s_bg_err[UI_BG_NAME_MAX + 80];

const char *ui_background_error(void)
{
    return s_bg_err;
}

/* An image, the falling code or a sideways gradient: a page slide that moves the background
 * shows it moving. */
static uint32_t s_bg_gen = 1;

uint32_t ui_background_gen(void)
{
    return s_bg_gen;
}

bool ui_background_moves(void)
{
    const ui_theme_t *t = &themes()[s_theme];
    return s_bg_key[0] || t->rain || t->bg_mode == UI_BG_HORIZONTAL;
}

/* Calls fn for each "Theme=file" entry of the setting; stops when it returns true. */
static void bg_entries(bool (*fn)(const char *theme, size_t theme_len, const char *file, size_t file_len, void *ctx),
                       void *ctx)
{
    char list[BG_LIST_MAX] = "";
    if (settings_get_value(BG_SETTING, list, sizeof(list), false) != ESP_OK) {
        return;
    }
    for (const char *p = list; *p;) {
        const char *end = strchr(p, ';');
        const size_t len = end ? (size_t)(end - p) : strlen(p);
        const char *eq = memchr(p, '=', len);
        if (eq && fn(p, (size_t)(eq - p), eq + 1, len - (size_t)(eq - p) - 1, ctx)) {
            return;
        }
        p += len + (end ? 1 : 0);
    }
}

typedef struct {
    const char *theme;
    char *out;
    size_t out_size;
} bg_find_t;

static bool bg_find(const char *theme, size_t theme_len, const char *file, size_t file_len, void *ctx)
{
    bg_find_t *f = ctx;
    if (strlen(f->theme) != theme_len || strncasecmp(f->theme, theme, theme_len) != 0) {
        return false;
    }
    snprintf(f->out, f->out_size, "%.*s", (int)file_len, file);
    return true;
}

void ui_background_get(int theme, char *out, size_t out_size)
{
    out[0] = '\0';
    if (theme >= 0 && theme < THEME_COUNT) {
        bg_find_t f = { THEME_DEFS[theme].name, out, out_size };
        bg_entries(bg_find, &f);
    }
}

typedef struct {
    const char *skip;
    char *out;
    size_t out_size;
    bool full;
} bg_build_t;

static bool bg_keep(const char *theme, size_t theme_len, const char *file, size_t file_len, void *ctx)
{
    bg_build_t *b = ctx;
    if (strlen(b->skip) == theme_len && strncasecmp(b->skip, theme, theme_len) == 0) {
        return false;
    }
    const size_t used = strlen(b->out);
    const int n = snprintf(b->out + used, b->out_size - used, "%s%.*s=%.*s", used ? ";" : "", (int)theme_len, theme,
                           (int)file_len, file);
    b->full |= n < 0 || (size_t)n >= b->out_size - used;
    return b->full;
}

bool ui_background_set(int theme, const char *file)
{
    if (theme < 0 || theme >= THEME_COUNT || strchr(file, ';') || strchr(file, '=')) {
        return false;
    }
    char list[BG_LIST_MAX] = "";
    bg_build_t b = { THEME_DEFS[theme].name, list, sizeof(list), false };
    bg_entries(bg_keep, &b);
    if (file[0] && !b.full) {
        const size_t used = strlen(list);
        const int n = snprintf(list + used, sizeof(list) - used, "%s%s=%s", used ? ";" : "", THEME_DEFS[theme].name, file);
        b.full = n < 0 || (size_t)n >= sizeof(list) - used;
    }
    if (b.full) {
        snprintf(s_bg_err, sizeof(s_bg_err), "Too many backgrounds chosen");
        return false;
    }
    /* The device's listener on ui.backgrounds calls ui_background_reload(). */
    return settings_set_value(BG_SETTING, list) == ESP_OK;
}

static void bg_release(void)
{
    if (s_bg_px) {
        lv_image_cache_drop(&s_bg_img);
        lv_free(s_bg_px);
        s_bg_px = NULL;
    }
    s_bg_key[0] = '\0';
}

static bool bg_alloc(void)
{
    if (!s_bg_px) {
        s_bg_px = lv_malloc((size_t)BG_W * BG_H * sizeof(uint16_t));
    }
    if (!s_bg_px) {
        snprintf(s_bg_err, sizeof(s_bg_err), "Out of memory for the background");
    }
    return s_bg_px != NULL;
}

/* Make s_bg_px hold the image theme idx shows. Returns false when it shows none. */
static bool bg_prepare(int idx, const ui_theme_t *t)
{
    char file[UI_BG_NAME_MAX], key[sizeof(s_bg_key)];
    ui_background_get(idx, file, sizeof(file));
    const ui_host_t *host = ui_host();
    if (file[0] && host->bg_load) {
        snprintf(key, sizeof(key), "file:%s", file);
        if (strcmp(key, s_bg_key) == 0) {
            return true;
        }
        if (bg_alloc()) {
            s_bg_key[0] = '\0';
            char err[72] = "";
            if (host->bg_load(file, s_bg_px, BG_W, BG_H, err, sizeof(err))) {
                snprintf(s_bg_key, sizeof(s_bg_key), "%s", key);
                s_bg_err[0] = '\0';
                return true;
            }
            snprintf(s_bg_err, sizeof(s_bg_err), "%s: %s", file, err[0] ? err : "could not load");
            LV_LOG_WARN("background %s", s_bg_err);
        }
    } else {
        s_bg_err[0] = '\0';
    }
    bg_release();
    return false;
}

/* The screen's background and the sheets': the same, but the falling code only on the screen
 * (it would run behind the text of the settings). */
static void screen_style(int idx, const ui_theme_t *t)
{
    s_bg_gen++;
    lv_style_t *styles[] = { &g_st.screen, &g_st.sheet };
    const bool image = bg_prepare(idx, t);
    if (image) {
        lv_image_cache_drop(&s_bg_img);
        s_bg_img = (lv_image_dsc_t){
            .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = BG_W, .h = BG_H,
                        .stride = BG_W * sizeof(uint16_t) },
            .data_size = (uint32_t)BG_W * BG_H * sizeof(uint16_t),
            .data = (const uint8_t *)s_bg_px,
        };
    }
    const lv_image_dsc_t *rain = ui_rain_background(t, image ? s_bg_px : NULL, BG_W, BG_H);
    for (int i = 0; i < 2; i++) {
        lv_style_t *st = styles[i];
        st_reset(st);
        lv_style_set_bg_color(st, C(t->bg));
        lv_style_set_bg_opa(st, LV_OPA_COVER);      /* opaque, so LVGL skips what is behind a sheet */
        if (rain && st == &g_st.screen) {
            lv_style_set_bg_image_src(st, rain);
        } else if (image) {
            lv_style_set_bg_image_src(st, &s_bg_img);
        } else if (t->bg_mode != UI_BG_FLAT) {
            lv_style_set_bg_grad_color(st, C(t->bg2));
            lv_style_set_bg_grad_dir(st, t->bg_mode == UI_BG_VERTICAL ? LV_GRAD_DIR_VER : LV_GRAD_DIR_HOR);
        }
    }
}

void ui_background_reload(void)
{
    if (!s_ready) {
        return;
    }
    s_bg_key[0] = '\0';            /* the file may have changed on the card */
    screen_style(s_theme, &themes()[s_theme]);
    lv_obj_report_style_change(&g_st.screen);
    lv_obj_report_style_change(&g_st.sheet);
}

/* ----------------------------------------------------------------- Styles --- */

static void apply(int idx, const ui_theme_t *t)
{
    const ui_family_t fam = t->family;

    /* Screen background */
    screen_style(idx, t);

    /* Cards */
    st_reset(&g_st.card);
    lv_style_set_bg_color(&g_st.card, C(t->card));
    lv_style_set_bg_opa(&g_st.card, t->card_opa);
    lv_style_set_radius(&g_st.card, t->card_radius);
    lv_style_set_border_color(&g_st.card, C(t->card_border));
    lv_style_set_border_opa(&g_st.card, t->card_border_opa);
    lv_style_set_border_width(&g_st.card, t->card_border_w);
    lv_style_set_pad_all(&g_st.card, 22);
    lv_style_set_shadow_width(&g_st.card, t->shadow_w);
    if (t->shadow_w) {
        lv_style_set_shadow_color(&g_st.card, C(t->shadow_color));
        lv_style_set_shadow_opa(&g_st.card, t->shadow_opa);
        lv_style_set_shadow_offset_y(&g_st.card, 10);
    }

    /* Text */
    text_style(&g_st.title_big, ui_font(fam, UI_BOLD, 40), t->text);
    text_style(&g_st.heading, ui_font(fam, UI_BOLD, 21), t->muted);
    lv_style_set_text_letter_space(&g_st.heading, 3);
    text_style(&g_st.text, ui_font(fam, UI_REGULAR, 25), t->text);
    text_style(&g_st.text_strong, ui_font(fam, UI_BOLD, 25), t->text);
    text_style(&g_st.text_muted, ui_font(fam, UI_REGULAR, 21), t->muted);
    text_style(&g_st.small_muted, ui_font(fam, UI_REGULAR, 19), t->muted);
    text_style(&g_st.small_strong, ui_font(fam, UI_BOLD, 20), t->text);
    text_style(&g_st.accent_text, ui_font(fam, UI_REGULAR, 28), t->accent);
    text_style(&g_st.clock_date, ui_font(fam, UI_REGULAR, 34), t->text);
    text_style(&g_st.big_temp, ui_font(fam, fam == UI_SANS ? UI_LIGHT : UI_REGULAR, 100), t->text);
    text_style(&g_st.temp_unit, ui_font(fam, fam == UI_SANS ? UI_LIGHT : UI_REGULAR, 44), t->muted);
    text_style(&g_st.temp_small, ui_font(fam, UI_BOLD, 26), t->text);

    /* Icons */
    icon_style(&g_st.icon_ui_s, false, 30, t->accent);
    icon_style(&g_st.icon_ui_m, false, 44, t->accent);
    icon_style(&g_st.icon_ui_l, false, 60, t->accent);
    icon_style(&g_st.icon_muted_s, false, 28, t->muted);
    icon_style(&g_st.icon_wx_xl, true, 100, t->accent);
    icon_style(&g_st.icon_wx_m, true, 46, t->accent);
    icon_style(&g_st.icon_wx_s, true, 34, t->accent2);

    /* Flip clock */
    st_reset(&g_st.flap);
    lv_style_set_radius(&g_st.flap, t->flap_radius);
    lv_style_set_bg_color(&g_st.flap, C(t->flap));
    lv_style_set_bg_opa(&g_st.flap, LV_OPA_COVER);
    lv_style_set_clip_corner(&g_st.flap, true);
    lv_style_set_border_width(&g_st.flap, 0);
    lv_style_set_pad_all(&g_st.flap, 0);
    lv_style_set_shadow_width(&g_st.flap, t->dark ? 0 : 18);
    lv_style_set_shadow_color(&g_st.flap, C(0x000000));
    lv_style_set_shadow_opa(&g_st.flap, 70);
    lv_style_set_shadow_offset_y(&g_st.flap, 6);

    st_reset(&g_st.flap_top);
    lv_style_set_bg_color(&g_st.flap_top, lv_color_mix(lv_color_white(), C(t->flap), 22));
    lv_style_set_bg_opa(&g_st.flap_top, LV_OPA_COVER);
    st_reset(&g_st.flap_bottom);
    lv_style_set_bg_color(&g_st.flap_bottom, lv_color_mix(lv_color_black(), C(t->flap), 55));
    lv_style_set_bg_opa(&g_st.flap_bottom, LV_OPA_COVER);

    text_style(&g_st.flap_digit, ui_font(t->digits, UI_BOLD, t->digits == UI_SANS ? 168 : 156), t->flap_text);
    st_reset(&g_st.flap_split);
    lv_style_set_width(&g_st.flap_split, lv_pct(100));
    lv_style_set_height(&g_st.flap_split, t->flap_split_w);
    lv_style_set_bg_color(&g_st.flap_split, C(t->flap_split));
    lv_style_set_bg_opa(&g_st.flap_split, LV_OPA_COVER);
    st_reset(&g_st.flap_pin);
    lv_style_set_bg_color(&g_st.flap_pin, C(t->flap_split));
    lv_style_set_bg_opa(&g_st.flap_pin, LV_OPA_COVER);
    lv_style_set_radius(&g_st.flap_pin, 4);
    st_reset(&g_st.colon);
    lv_style_set_bg_color(&g_st.colon, C(t->accent));
    lv_style_set_bg_opa(&g_st.colon, LV_OPA_COVER);
    lv_style_set_radius(&g_st.colon, t->flap_radius > 8 ? LV_RADIUS_CIRCLE : 0);

    /* Misc */
    st_reset(&g_st.divider);
    lv_style_set_bg_color(&g_st.divider, C(t->divider));
    lv_style_set_bg_opa(&g_st.divider, LV_OPA_COVER);

    st_reset(&g_st.badge);
    lv_style_set_bg_color(&g_st.badge, C(t->accent));
    lv_style_set_bg_opa(&g_st.badge, LV_OPA_COVER);
    lv_style_set_radius(&g_st.badge, t->card_radius ? LV_RADIUS_CIRCLE : 0);
    lv_style_set_pad_hor(&g_st.badge, 16);
    lv_style_set_pad_ver(&g_st.badge, 4);
    text_style(&g_st.badge_text, ui_font(fam, UI_BOLD, 24), t->on_accent);

    st_reset(&g_st.dot);
    lv_style_set_bg_color(&g_st.dot, C(t->muted));
    lv_style_set_bg_opa(&g_st.dot, 110);
    lv_style_set_radius(&g_st.dot, t->card_radius ? LV_RADIUS_CIRCLE : 0);
    st_reset(&g_st.dot_on);
    lv_style_set_bg_color(&g_st.dot_on, C(t->accent));
    lv_style_set_bg_opa(&g_st.dot_on, LV_OPA_COVER);
    lv_style_set_radius(&g_st.dot_on, t->card_radius ? LV_RADIUS_CIRCLE : 0);

    st_reset(&g_st.bar_bg);
    lv_style_set_bg_color(&g_st.bar_bg, C(t->divider));
    lv_style_set_bg_opa(&g_st.bar_bg, LV_OPA_COVER);
    lv_style_set_radius(&g_st.bar_bg, t->card_radius ? LV_RADIUS_CIRCLE : 0);
    st_reset(&g_st.bar_ind);
    lv_style_set_bg_color(&g_st.bar_ind, C(t->accent));
    lv_style_set_bg_opa(&g_st.bar_ind, LV_OPA_COVER);
    lv_style_set_radius(&g_st.bar_ind, t->card_radius ? LV_RADIUS_CIRCLE : 0);

    st_reset(&g_st.btn);
    /* A tint of the text colour over the card: visible on every theme, whatever the divider colour is. */
    lv_style_set_bg_color(&g_st.btn, lv_color_mix(C(t->text), C(t->card), t->dark ? 36 : 28));
    lv_style_set_bg_opa(&g_st.btn, LV_OPA_COVER);
    lv_style_set_radius(&g_st.btn, t->card_radius ? LV_RADIUS_CIRCLE : 0);
    icon_style(&g_st.btn_icon, false, 44, t->text);
    st_reset(&g_st.btn_primary);
    lv_style_set_bg_color(&g_st.btn_primary, C(t->accent));
    lv_style_set_bg_opa(&g_st.btn_primary, LV_OPA_COVER);
    lv_style_set_radius(&g_st.btn_primary, t->card_radius ? LV_RADIUS_CIRCLE : 0);
    icon_style(&g_st.btn_primary_icon, false, 60, t->on_accent);

    st_reset(&g_st.art);
    lv_style_set_bg_color(&g_st.art, C(t->accent));
    lv_style_set_bg_grad_color(&g_st.art, C(t->accent2));
    lv_style_set_bg_grad_dir(&g_st.art, LV_GRAD_DIR_VER);
    lv_style_set_bg_opa(&g_st.art, LV_OPA_COVER);
    lv_style_set_radius(&g_st.art, t->card_radius ? t->card_radius * 2 / 3 : 0);
    icon_style(&g_st.art_icon, false, 120, t->on_accent);
    lv_style_set_text_opa(&g_st.art_icon, 150);
}

void ui_theme_init(int idx)
{
    s_theme = idx >= 0 && idx < THEME_COUNT ? idx : 0;
    themes_build();
    apply(s_theme, &THEMES[s_theme]);
    s_ready = true;
}

void ui_theme_apply(int idx)
{
    if (idx < 0 || idx >= THEME_COUNT) {
        return;
    }
    s_theme = idx;
    apply(idx, &themes()[idx]);
    lv_obj_report_style_change(NULL);
}
