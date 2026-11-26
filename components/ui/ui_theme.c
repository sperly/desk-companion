/*
 * Themes.
 *
 * A theme is a table of colours and shape parameters. Every widget uses the
 * shared styles in g_st, and applying a theme rewrites those styles in place,
 * so switching themes restyles the whole UI live without rebuilding anything.
 * The order here must match theme_id_t in settings.h.
 */

#include "ui_internal.h"

static const ui_theme_t THEMES[] = {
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
        .card = 0x7C70E8, .card_opa = 46, .card_border = 0xB5ACFF, .card_border_opa = 80, .card_border_w = 2,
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
        .bg_mode = UI_BG_FLAT, .bg = 0x000000, .bg2 = 0x000000,
        .card = 0x010D05, .card_opa = 255, .card_border = 0x0E5A22, .card_border_opa = 255, .card_border_w = 1,
        .card_radius = 0, .shadow_w = 0,
        .text = 0x3CFF6E, .muted = 0x1F9A45, .accent = 0x00FF41, .accent2 = 0x9CFF3A, .on_accent = 0x001A07,
        .divider = 0x0F4F22,
        .flap = 0x031A0A, .flap_text = 0x00FF41, .flap_split = 0x000000, .flap_radius = 0, .flap_split_w = 4,
    },
};

#define THEME_COUNT ((int)(sizeof(THEMES) / sizeof(THEMES[0])))

ui_styles_t g_st;
static int s_theme = 0;
static bool s_ready;

int ui_theme_count(void) { return THEME_COUNT; }
const char *ui_theme_name(int i) { return i >= 0 && i < THEME_COUNT ? THEMES[i].name : "?"; }
const char *ui_theme_description(int i) { return i >= 0 && i < THEME_COUNT ? THEMES[i].description : ""; }
int ui_get_theme(void) { return s_theme; }
const ui_theme_t *ui_theme_current(void) { return &THEMES[s_theme]; }
const ui_theme_t *ui_theme_at(int i) { return i >= 0 && i < THEME_COUNT ? &THEMES[i] : NULL; }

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

static void apply(const ui_theme_t *t)
{
    const ui_family_t fam = t->family;

    /* Screen background */
    st_reset(&g_st.screen);
    lv_style_set_bg_color(&g_st.screen, C(t->bg));
    lv_style_set_bg_opa(&g_st.screen, LV_OPA_COVER);
    if (t->bg_mode != UI_BG_FLAT) {
        lv_style_set_bg_grad_color(&g_st.screen, C(t->bg2));
        lv_style_set_bg_grad_dir(&g_st.screen, t->bg_mode == UI_BG_VERTICAL ? LV_GRAD_DIR_VER : LV_GRAD_DIR_HOR);
    }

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
    apply(&THEMES[s_theme]);
    s_ready = true;
}

void ui_theme_apply(int idx)
{
    if (idx < 0 || idx >= THEME_COUNT) {
        return;
    }
    s_theme = idx;
    apply(&THEMES[idx]);
    lv_obj_report_style_change(NULL);
}
