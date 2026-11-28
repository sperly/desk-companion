#pragma once

/* uibench profiler (ui_bench_prof.c): CPU cycles in each kind of LVGL draw task. */

#include <stdint.h>

enum {
    PROF_FILL, PROF_BORDER, PROF_SHADOW, PROF_LABEL, PROF_IMAGE, PROF_LAYER, PROF_MASK, PROF_ARC,
    PROF_LINE, PROF_TRIANGLE, PROF_BLEND, PROF_GLYPH_BMP, PROF_GLYPH_DSC, PROF_N
};

typedef struct {
    uint64_t cycles[PROF_N];
    uint32_t calls[PROF_N];
} prof_t;

const char *prof_name(int i);
void prof_reset(void);
void prof_get(prof_t *out);
