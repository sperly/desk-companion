/*
 * uibench profiler: where LVGL's drawing time goes, by kind of draw task.
 *
 * With CONFIG_DESK_UIBENCH_PROFILE the linker routes LVGL's software draw functions
 * through the __wrap_ functions below (-Wl,--wrap, see CMakeLists.txt), which count the
 * CPU cycles spent in each. LVGL itself is unchanged. Times are inclusive: a fill, a
 * border or a letter includes the blending it does, and a label includes its glyphs.
 * Without the option nothing is wrapped and prof_get() reports zeros.
 */

#include "ui_bench_prof.h"

#include <string.h>

#include "esp_cpu.h"
#include "lvgl.h"

static prof_t s_prof;

const char *prof_name(int i)
{
    static const char *const NAMES[PROF_N] = {
        "fill", "border", "shadow", "label", "image", "layer", "mask", "arc", "line", "triangle",
        "blend", "glyph bmp", "glyph dsc",
    };
    return i >= 0 && i < PROF_N ? NAMES[i] : "?";
}

void prof_reset(void)
{
    memset(&s_prof, 0, sizeof(s_prof));
}

void prof_get(prof_t *out)
{
    *out = s_prof;
}

#if CONFIG_DESK_UIBENCH_PROFILE

#include "draw/sw/lv_draw_sw.h"
#include "draw/sw/blend/lv_draw_sw_blend.h"

static inline uint32_t now(void)
{
    return esp_cpu_get_cycle_count();
}

static inline void add(int id, uint32_t start)
{
    s_prof.cycles[id] += (uint32_t)(now() - start);
    s_prof.calls[id]++;
}

#define WRAP_VOID(id, fn, params, args)       \
    void __real_##fn params;                  \
    void __wrap_##fn params;                  \
    void __wrap_##fn params                   \
    {                                         \
        const uint32_t t0 = now();            \
        __real_##fn args;                     \
        add(id, t0);                          \
    }

WRAP_VOID(PROF_FILL, lv_draw_sw_fill, (lv_draw_task_t *t, lv_draw_fill_dsc_t *d, const lv_area_t *c), (t, d, c))
WRAP_VOID(PROF_BORDER, lv_draw_sw_border, (lv_draw_task_t *t, const lv_draw_border_dsc_t *d, const lv_area_t *c),
          (t, d, c))
WRAP_VOID(PROF_SHADOW, lv_draw_sw_box_shadow,
          (lv_draw_task_t *t, const lv_draw_box_shadow_dsc_t *d, const lv_area_t *c), (t, d, c))
WRAP_VOID(PROF_LABEL, lv_draw_sw_label, (lv_draw_task_t *t, const lv_draw_label_dsc_t *d, const lv_area_t *c),
          (t, d, c))
WRAP_VOID(PROF_IMAGE, lv_draw_sw_image, (lv_draw_task_t *t, const lv_draw_image_dsc_t *d, const lv_area_t *c),
          (t, d, c))
WRAP_VOID(PROF_LAYER, lv_draw_sw_layer, (lv_draw_task_t *t, const lv_draw_image_dsc_t *d, const lv_area_t *c),
          (t, d, c))
WRAP_VOID(PROF_MASK, lv_draw_sw_mask_rect, (lv_draw_task_t *t, const lv_draw_mask_rect_dsc_t *d), (t, d))
WRAP_VOID(PROF_ARC, lv_draw_sw_arc, (lv_draw_task_t *t, const lv_draw_arc_dsc_t *d, const lv_area_t *c), (t, d, c))
WRAP_VOID(PROF_LINE, lv_draw_sw_line, (lv_draw_task_t *t, const lv_draw_line_dsc_t *d), (t, d))
WRAP_VOID(PROF_TRIANGLE, lv_draw_sw_triangle, (lv_draw_task_t *t, const lv_draw_triangle_dsc_t *d), (t, d))
WRAP_VOID(PROF_BLEND, lv_draw_sw_blend, (lv_draw_task_t *t, const lv_draw_sw_blend_dsc_t *d), (t, d))

const void *__real_lv_font_get_glyph_bitmap_internal(lv_font_glyph_dsc_t *g, lv_draw_buf_t *b);
const void *__wrap_lv_font_get_glyph_bitmap_internal(lv_font_glyph_dsc_t *g, lv_draw_buf_t *b);
const void *__wrap_lv_font_get_glyph_bitmap_internal(lv_font_glyph_dsc_t *g, lv_draw_buf_t *b)
{
    const uint32_t t0 = now();
    const void *r = __real_lv_font_get_glyph_bitmap_internal(g, b);
    add(PROF_GLYPH_BMP, t0);
    return r;
}

bool __real_lv_font_get_glyph_dsc_internal(const lv_font_t *f, lv_font_glyph_dsc_t *d, uint32_t l, uint32_t n);
bool __wrap_lv_font_get_glyph_dsc_internal(const lv_font_t *f, lv_font_glyph_dsc_t *d, uint32_t l, uint32_t n);
bool __wrap_lv_font_get_glyph_dsc_internal(const lv_font_t *f, lv_font_glyph_dsc_t *d, uint32_t l, uint32_t n)
{
    const uint32_t t0 = now();
    const bool r = __real_lv_font_get_glyph_dsc_internal(f, d, l, n);
    add(PROF_GLYPH_DSC, t0);
    return r;
}

#endif
