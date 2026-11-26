/*
 * Fonts: TrueType data embedded in flash, rasterised on demand by LVGL's Tiny TTF.
 * Built-in LVGL fonts have no å/ä/ö and only a few sizes; this gives every size
 * and the full Latin range. Fonts are created on first use and cached.
 */

#include <stdint.h>

#include "ui_internal.h"

#define BLOB(name)                                                       \
    extern const uint8_t _binary_##name##_ttf_start[];                   \
    extern const uint8_t _binary_##name##_ttf_end[]

BLOB(sans_light);
BLOB(sans_regular);
BLOB(sans_bold);
BLOB(mono_regular);
BLOB(mono_bold);
BLOB(serif_regular);
BLOB(serif_bold);
BLOB(icons_ui);
BLOB(icons_weather);

#define SPAN(name) _binary_##name##_ttf_start, (size_t)(_binary_##name##_ttf_end - _binary_##name##_ttf_start)

typedef struct {
    const uint8_t *data;
    size_t         size;
    int            px;
    lv_font_t     *font;
} cache_entry_t;

/* Every (font file, pixel size) pair used by any theme gets one entry, so all themes together need
 * about 60 (the sheets add a few more). Overflow falls back to the default font, which is visibly wrong, so it is logged. */
#define CACHE_MAX 128
#define GLYPH_CACHE 192

static cache_entry_t s_cache[CACHE_MAX];

static const lv_font_t *get(const uint8_t *data, size_t size, int px)
{
    for (int i = 0; i < CACHE_MAX; i++) {
        if (s_cache[i].font && s_cache[i].data == data && s_cache[i].px == px) {
            return s_cache[i].font;
        }
    }
    for (int i = 0; i < CACHE_MAX; i++) {
        if (!s_cache[i].font) {
            lv_font_t *f = lv_tiny_ttf_create_data_ex(data, size, px, LV_FONT_KERNING_NORMAL, GLYPH_CACHE);
            if (!f) {
                break;
            }
            s_cache[i] = (cache_entry_t){ data, size, px, f };
            return f;
        }
    }
    LV_LOG_WARN("font cache full (%d entries), using default font for %d px", CACHE_MAX, px);
    return lv_font_get_default();
}

const lv_font_t *ui_font(ui_family_t family, ui_weight_t weight, int px)
{
    if (family == UI_MONO) {
        return weight == UI_BOLD ? get(SPAN(mono_bold), px) : get(SPAN(mono_regular), px);
    }
    if (family == UI_SERIF) {
        return weight == UI_BOLD ? get(SPAN(serif_bold), px) : get(SPAN(serif_regular), px);
    }
    switch (weight) {
    case UI_LIGHT: return get(SPAN(sans_light), px);
    case UI_BOLD:  return get(SPAN(sans_bold), px);
    default:       return get(SPAN(sans_regular), px);
    }
}

const lv_font_t *ui_icon_font(bool weather, int px)
{
    return weather ? get(SPAN(icons_weather), px) : get(SPAN(icons_ui), px);
}
