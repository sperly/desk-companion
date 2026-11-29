/*
 * uibench: how long the dashboard takes to draw on this chip, with no panel connected.
 *
 * The UI normally starts only when a display is found. Here a bare LVGL display of the
 * panel size is created, the real dashboard is built on it, and every frame LVGL renders
 * is timed between the RENDER_START and RENDER_READY events.
 *
 * The flush does what the display adapter (vendor/esp_lvgl_adapter, TRIPLE_PARTIAL with the
 * panel turned 90 degrees) does with each strip LVGL draws: write the strip back from the
 * cache, rotate it into a PSRAM frame buffer of the panel's native 480 x 1920 (with the
 * adapter's own CPU routine, or with the PPA), and after the last strip sync the whole
 * frame buffer. Only the DSI transfer is missing; the DMA does that, not the CPU.
 *
 * It runs:
 *   1. Full repaints of every page and every theme with the setup board.c configures
 *      (two PSRAM draw buffers of 160 rows, the PPA rotating one strip while LVGL draws
 *      the next, as the vendored adapter does), then every theme with a made-up
 *      background image (ui.backgrounds is put back afterwards).
 *   2. The same full repaints with other draw-buffer setups: internal RAM, 20 to 480 rows,
 *      CPU or PPA rotation, one buffer (the strip rotated before LVGL goes on) or "async"
 *      (two buffers; a frame's last strip is still rotated before the frame is done).
 *   3. A live run: the dashboard running normally for a few seconds per page, to see
 *      how busy the LVGL task is when nothing but the clock changes.
 *   4. The background images again with the adapter's PPA fills and blends.
 *
 * Every table is followed by where the time goes: the flush in its parts, and with
 * CONFIG_DESK_UIBENCH_PROFILE (ui_bench_prof.c) the drawing by kind of draw task.
 *
 * The host has no lock, so ui_lock() returns false and the services never touch LVGL
 * from their own tasks while the benchmark runs.
 */

#include "ui_bench.h"
#include "ui_bench_prof.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "core_settings.h"
#include "driver/ppa.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_lv_adapter_display.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "net.h"
#include "settings.h"
#include "ui.h"

#define BENCH_W          1920    /* logical, as the UI sees it */
#define BENCH_H          480
#define PHYS_W           480     /* the panel's native size */
#define PHYS_H           1920
#define BENCH_BPP        2       /* RGB565 */
#define ALIGN            128     /* cache line, for PPA and msync */
#define BENCH_TASK_STACK (20 * 1024)
#define FRAMES_PER_PAGE  20
#define FRAMES_PER_THEME 10
#define FRAMES_PER_SETUP 10      /* per page */
#define LIVE_MS_PER_PAGE 4000
#define MAX_PAGES_LIVE   8
#define MAX_ROWS         32

/* The adapter's CPU rotation (esp_lvgl_adapter, display_bridge_common.c). It is not in
 * a public header, but it is what the real flush runs, so it is timed here as it is. */
void display_rotate_copy_region(const void *src, void *dst_fb, uint16_t lv_x_start, uint16_t lv_y_start,
                                uint16_t lv_x_end, uint16_t lv_y_end, uint16_t src_stride_px, uint16_t hor_res,
                                uint16_t ver_res, esp_lv_adapter_rotation_t rotation, uint8_t color_bytes,
                                int block_size_small, int block_size_large, bool swap_rgb565);
/* The adapter's PPA fills and blends (enable_ppa_accel): hands large copies to the PPA. */
void lvgl_port_ppa_v9_init(lv_display_t *display);
#define BLOCK_SMALL 32           /* the adapter's defaults */
#define BLOCK_LARGE 256

/* ---------------------------------------------------------------- Setups --- */

typedef struct {
    const char *name;
    int rows;
    bool psram;
    bool ppa;
    bool async;      /* two draw buffers; the PPA rotates one strip while LVGL draws the next */
} setup_t;

static const setup_t SETUPS[] = {
    { "int 50 cpu",   50, false, false, false },     /* the adapter's default */
    { "int 50 ppa",   50, false, true, false },
    { "int 20 cpu",   20, false, false, false },
    { "int 20 ppa",   20, false, true, false },
    { "psram 50 cpu", 50, true,  false, false },
    { "psram 50 ppa", 50, true,  true, false },
    { "psram 100 ppa", 100, true, true, false },
    { "psram 160 ppa", 160, true, true, false },   /* board.c without the second buffer */
    { "psram 240 ppa", 240, true, true, false },
    { "psram 480 ppa", 480, true, true, false },     /* the whole screen in one go */
    { "psram 50 async", 50, true, true, true },
    { "psram 100 async", 100, true, true, true },
    { "psram 80 async", 80, true, true, true },
    { "psram 160 async", 160, true, true, true },  /* what board.c sets up with the vendored adapter */
};
#define SETUP_N (int)(sizeof(SETUPS) / sizeof(SETUPS[0]))
#define SETUP_BOARD (&SETUPS[13])   /* psram 160 async: what board.c and the vendored adapter do */
#define SETUP_SYNC  (&SETUPS[7])    /* psram 160 ppa: the same without the second buffer */

static const setup_t *s_setup;
static uint8_t *s_buf;           /* the display's draw buffer now */
static size_t s_buf_bytes;
static uint8_t *s_psram_buf;     /* reused: one of each kind, taken at the start (PSRAM: 480 rows) */
static uint8_t *s_psram_buf2;    /* the second PSRAM buffer for the async setups (160 rows) */
static volatile bool s_async_busy;
static lv_display_t *s_disp;
static uint8_t *s_int_buf;       /* internal, before LVGL takes its share */
static int s_int_rows;
static uint8_t *s_fb;            /* the panel's frame buffer, 480 x 1920 */
static size_t s_fb_bytes;
static ppa_client_handle_t s_ppa;
static esp_lv_adapter_rotation_t s_rotation;
static uint32_t s_ppa_errors;

/* ---------------------------------------------------------------- Timing --- */

typedef struct {
    char     name[24];
    uint32_t frames;
    uint64_t total_us_sum;       /* render start to ready: draw + flush */
    uint64_t total_us_max;
    uint64_t flush_us_sum;
    uint64_t px_sum;             /* pixels flushed in all frames of the step */
    uint64_t switch_us;          /* wall time of the switch call, 0 for a plain repaint */
    uint64_t strip_sync_us;      /* the flush, in parts: strip cache writeback, */
    uint64_t rotate_us;          /* rotation into the frame buffer, */
    uint64_t fb_sync_us;         /* and the frame buffer sync after the last strip */
} step_t;

static step_t s_step;
static bool s_frame_open;
static int64_t s_frame_start_us;
static uint64_t s_frame_px, s_frame_flush_us;
static bool s_ran;

static uint32_t bench_tick_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static size_t align_up(size_t n)
{
    return (n + ALIGN - 1) & ~(size_t)(ALIGN - 1);
}

static void rotate_ppa(const uint8_t *src, const lv_area_t *a, uint32_t src_stride_px, lv_display_t *async_disp)
{
    const uint32_t w = lv_area_get_width(a), h = lv_area_get_height(a);
    ppa_srm_rotation_angle_t angle = PPA_SRM_ROTATION_ANGLE_0;
    uint32_t ox = 0, oy = 0;
    switch (s_rotation) {               /* as the adapter maps it */
    case ESP_LV_ADAPTER_ROTATE_90:
        angle = PPA_SRM_ROTATION_ANGLE_270;
        ox = PHYS_W - 1 - a->y2;
        oy = a->x1;
        break;
    case ESP_LV_ADAPTER_ROTATE_270:
        angle = PPA_SRM_ROTATION_ANGLE_90;
        ox = a->y1;
        oy = PHYS_H - 1 - a->x2;
        break;
    default:
        break;
    }
    const ppa_srm_oper_config_t op = {
        .in.buffer = src,
        .in.pic_w = src_stride_px,
        .in.pic_h = h,
        .in.block_w = w,
        .in.block_h = h,
        .in.srm_cm = PPA_SRM_COLOR_MODE_RGB565,
        .out.buffer = s_fb,
        .out.buffer_size = s_fb_bytes,
        .out.pic_w = PHYS_W,
        .out.pic_h = PHYS_H,
        .out.block_offset_x = ox,
        .out.block_offset_y = oy,
        .out.srm_cm = PPA_SRM_COLOR_MODE_RGB565,
        .rotation_angle = angle,
        .scale_x = 1.0f,
        .scale_y = 1.0f,
        .mode = async_disp ? PPA_TRANS_MODE_NON_BLOCKING : PPA_TRANS_MODE_BLOCKING,
        .user_data = async_disp,
    };
    if (async_disp) {
        s_async_busy = true;
    }
    if (ppa_do_scale_rotate_mirror(s_ppa, &op) != ESP_OK) {
        s_ppa_errors++;
        if (async_disp) {
            s_async_busy = false;
            lv_display_flush_ready(async_disp);
        }
    }
}

/* The PPA finished an async rotation: LVGL may reuse that draw buffer. */
static bool IRAM_ATTR ppa_done(ppa_client_handle_t client, ppa_event_data_t *event, void *user_data)
{
    (void)client;
    (void)event;
    if (user_data) {
        s_async_busy = false;
        lv_display_flush_ready((lv_display_t *)user_data);
    }
    return false;
}

static void bench_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    const int64_t t0 = esp_timer_get_time();
    int64_t t1, t2, t3;
    const uint32_t w = lv_area_get_width(area), h = lv_area_get_height(area);
    s_frame_px += (uint64_t)w * h;

    uint32_t stride = lv_display_get_buf_active(disp)->header.stride;
    if (stride % BENCH_BPP) {
        stride = w * BENCH_BPP;
    }
    esp_cache_msync(px_map, stride * h, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    t1 = esp_timer_get_time();

    if (s_setup->async && s_ppa && !lv_display_flush_is_last(disp)) {
        /* Start the rotation and return: ppa_done() releases the buffer. As in the
         * vendored adapter, a frame's last strip is rotated synchronously below. */
        rotate_ppa(px_map, area, stride / BENCH_BPP, disp);
        s_step.strip_sync_us += (uint64_t)(t1 - t0);
        s_frame_flush_us += (uint64_t)(esp_timer_get_time() - t0);
        return;
    }
    if (s_setup->ppa && s_ppa) {
        rotate_ppa(px_map, area, stride / BENCH_BPP, NULL);
    } else {
        display_rotate_copy_region(px_map, s_fb, area->x1, area->y1, area->x2, area->y2, stride / BENCH_BPP,
                                   PHYS_W, PHYS_H, s_rotation, BENCH_BPP, BLOCK_SMALL, BLOCK_LARGE, false);
    }
    t2 = esp_timer_get_time();
    if (lv_display_flush_is_last(disp)) {
        /* As the adapter does before handing the frame to the DSI. */
        esp_cache_msync(s_fb, s_fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
        esp_cache_msync(s_fb, s_fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
    }
    t3 = esp_timer_get_time();
    s_step.strip_sync_us += (uint64_t)(t1 - t0);
    s_step.rotate_us += (uint64_t)(t2 - t1);
    s_step.fb_sync_us += (uint64_t)(t3 - t2);
    s_frame_flush_us += (uint64_t)(t3 - t0);
    lv_display_flush_ready(disp);
}

static void on_render_start(lv_event_t *e)
{
    (void)e;
    s_frame_open = true;
    s_frame_px = 0;
    s_frame_flush_us = 0;
    s_frame_start_us = esp_timer_get_time();
}

static void on_render_ready(lv_event_t *e)
{
    (void)e;
    if (!s_frame_open) {
        return;
    }
    s_frame_open = false;
    if (s_setup->async) {
        /* LVGL does not wait for the last strip; the frame is done when the PPA is. */
        const int64_t w0 = esp_timer_get_time();
        while (s_async_busy) {
        }
        esp_cache_msync(s_fb, s_fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
        esp_cache_msync(s_fb, s_fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
        const int64_t w1 = esp_timer_get_time();
        s_step.rotate_us += (uint64_t)(w1 - w0);   /* the rotation not hidden behind drawing */
        s_frame_flush_us += (uint64_t)(w1 - w0);
    }
    const uint64_t us = (uint64_t)(esp_timer_get_time() - s_frame_start_us);
    s_step.frames++;
    s_step.total_us_sum += us;
    if (us > s_step.total_us_max) {
        s_step.total_us_max = us;
    }
    s_step.flush_us_sum += s_frame_flush_us;
    s_step.px_sum += s_frame_px;
}

/* Invalidate the whole screen and draw one frame now (flush is synchronous here). */
static void repaint_once(lv_display_t *disp)
{
    lv_obj_invalidate(lv_screen_active());
    lv_timer_ready(lv_display_get_refr_timer(disp));
    lv_timer_handler();
}

static void step_begin(const char *name)
{
    memset(&s_step, 0, sizeof(s_step));
    strlcpy(s_step.name, name, sizeof(s_step.name));
    prof_reset();
}

/* ---------------------------------------------------------------- Tables --- */

typedef struct {
    char     name[24];
    uint32_t frames;
    double   draw_ms, flush_ms, total_ms, max_ms;
    double   mpx;
    double   switch_ms;
    double   strip_sync_ms, rotate_ms, fb_sync_ms;  /* per frame */
    double   prof_ms[PROF_N];                       /* per frame, by draw task kind */
} row_t;

static row_t s_rows[MAX_ROWS];
static int s_row_count;

static row_t step_row(void)
{
    row_t r = { 0 };
    strlcpy(r.name, s_step.name, sizeof(r.name));
    r.frames = s_step.frames;
    r.switch_ms = s_step.switch_us / 1000.0;
    if (s_step.frames) {
        r.total_ms = s_step.total_us_sum / (double)s_step.frames / 1000.0;
        r.flush_ms = s_step.flush_us_sum / (double)s_step.frames / 1000.0;
        r.draw_ms = r.total_ms - r.flush_ms;
        r.max_ms = s_step.total_us_max / 1000.0;
        r.mpx = s_step.px_sum / (double)s_step.frames / 1e6;
        r.strip_sync_ms = s_step.strip_sync_us / (double)s_step.frames / 1000.0;
        r.rotate_ms = s_step.rotate_us / (double)s_step.frames / 1000.0;
        r.fb_sync_ms = s_step.fb_sync_us / (double)s_step.frames / 1000.0;
        prof_t p;
        prof_get(&p);
        const double hz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ * 1e6;
        for (int i = 0; i < PROF_N; i++) {
            r.prof_ms[i] = p.cycles[i] * 1000.0 / hz / s_step.frames;
        }
    }
    return r;
}

static void step_end(void)
{
    if (s_row_count < MAX_ROWS) {
        s_rows[s_row_count++] = step_row();
    }
}

static void print_header(const char *first)
{
    printf("%-14s %6s %8s %8s %8s %8s %6s %9s\n", first, "frames", "draw ms", "flush ms", "total ms",
           "max ms", "fps", "switch ms");
}

static void print_row(const row_t *r)
{
    if (r->frames == 0) {
        printf("%-14s %6u   no frames drawn\n", r->name, (unsigned)r->frames);
        return;
    }
    printf("%-14s %6u %8.1f %8.1f %8.1f %8.1f %6.1f ", r->name, (unsigned)r->frames, r->draw_ms, r->flush_ms,
           r->total_ms, r->max_ms, 1000.0 / r->total_ms);
    if (r->switch_ms > 0) {
        printf("%9.1f\n", r->switch_ms);
    } else {
        printf("%9s\n", "-");
    }
}

/* Where a frame's time goes: the flush in its parts, and the drawing by task kind
 * (inclusive: blending happens inside fills, borders and letters, glyphs inside labels). */
static void print_breakdown(const row_t *rows, int n)
{
    bool prof = false;
    for (int i = 0; i < n; i++) {
        for (int k = 0; k < PROF_N; k++) {
            prof |= rows[i].prof_ms[k] > 0;
        }
    }
    printf("\n%-14s %6s %6s %6s", "ms per frame", "strip", "rotate", "fbsync");
    if (prof) {
        printf(" | %6s %6s %6s %6s %6s %6s | %6s %6s %6s", "fill", "border", "shadow", "label", "image", "rest",
               "other", "blend", "glyph");
    }
    printf("\n");
    for (int i = 0; i < n; i++) {
        const row_t *r = &rows[i];
        if (!r->frames) {
            continue;
        }
        printf("%-14s %6.1f %6.1f %6.1f", r->name, r->strip_sync_ms, r->rotate_ms, r->fb_sync_ms);
        if (prof) {
            const double *m = r->prof_ms;
            const double rest = m[PROF_LAYER] + m[PROF_MASK] + m[PROF_ARC] + m[PROF_LINE] + m[PROF_TRIANGLE];
            const double tasks = m[PROF_FILL] + m[PROF_BORDER] + m[PROF_SHADOW] + m[PROF_LABEL] + m[PROF_IMAGE] + rest;
            printf(" | %6.1f %6.1f %6.1f %6.1f %6.1f %6.1f | %6.1f %6.1f %6.1f", m[PROF_FILL], m[PROF_BORDER],
                   m[PROF_SHADOW], m[PROF_LABEL], m[PROF_IMAGE], rest, r->draw_ms - tasks, m[PROF_BLEND],
                   m[PROF_GLYPH_BMP] + m[PROF_GLYPH_DSC]);
        }
        printf("\n");
    }
    if (prof) {
        printf("other: drawing time outside the draw tasks (layout, styles, LVGL's bookkeeping).\n");
        printf("blend and glyph are inside the columns before them.\n");
    }
}

static void print_heap(const char *when)
{
    printf("uibench: %s: internal free %u KB, largest block %u KB; PSRAM free %u KB\n", when,
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}

/* ---------------------------------------------------------------- Setups --- */

static size_t buf_bytes(int rows)
{
    return align_up((size_t)BENCH_W * rows * BENCH_BPP);
}

/* The draw buffers, taken before lv_init() as the adapter takes its buffer at boot:
 * PSRAM for 50 rows, and internal for the most rows (50 or 20) that fit in one block. */
static bool buffers_take(void)
{
    s_psram_buf = heap_caps_aligned_alloc(ALIGN, buf_bytes(480), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_psram_buf2 = heap_caps_aligned_alloc(ALIGN, buf_bytes(160), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT;
    printf("uibench: internal largest block %u KB; 50 rows need %u KB, 20 rows %u KB\n",
           (unsigned)(heap_caps_get_largest_free_block(caps) / 1024), (unsigned)(buf_bytes(50) / 1024),
           (unsigned)(buf_bytes(20) / 1024));
    for (int rows = 50; rows >= 20 && !s_int_buf; rows -= 30) {
        s_int_buf = heap_caps_aligned_alloc(ALIGN, buf_bytes(rows), caps);
        s_int_rows = s_int_buf ? rows : 0;
    }
    return s_psram_buf != NULL;
}

/* Give the display the draw buffer of `st`. False if there is none, with the reason. */
static bool setup_apply(lv_display_t *disp, const setup_t *st)
{
    uint8_t *buf = st->psram ? s_psram_buf : st->rows <= s_int_rows ? s_int_buf : NULL;
    if (!buf) {
        printf("%-14s no internal block of %u KB at the start: skipped\n", st->name,
               (unsigned)(buf_bytes(st->rows) / 1024));
        return false;
    }
    if (st->async && !s_psram_buf2) {
        printf("%-14s no second PSRAM buffer: skipped\n", st->name);
        return false;
    }
    if (st->ppa && !s_ppa) {
        printf("%-14s no PPA client: skipped\n", st->name);
        return false;
    }
    s_buf_bytes = buf_bytes(st->rows);
    lv_display_set_buffers(disp, buf, st->async ? s_psram_buf2 : NULL, s_buf_bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
    s_buf = buf;
    s_setup = st;
    return true;
}

/* ------------------------------------------------------------------ Runs --- */

/* A made-up background image for the bench (no uSD card needed): bands of colour. */
static int bench_bg_list(char (*names)[UI_BG_NAME_MAX], int max)
{
    if (max > 0) {
        strlcpy(names[0], "bench.jpg", UI_BG_NAME_MAX);
    }
    return max > 0 ? 1 : 0;
}

static bool bench_bg_load(const char *name, uint16_t *px, int w, int h, char *err, size_t err_size)
{
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            px[y * w + x] = (uint16_t)(((x >> 4) & 0x1F) << 11 | ((y >> 3) & 0x3F) << 5 | ((x + y) >> 6 & 0x1F));
        }
    }
    return true;
}

/* Each theme with the made-up background image: the image is copied, the theme's own
 * background is not drawn. The user's ui.backgrounds is put back afterwards. */
static void run_theme_images(lv_display_t *disp)
{
    char saved[400] = "";
    const bool had = settings_get_value("ui.backgrounds", saved, sizeof(saved), false) == ESP_OK && saved[0];
    const int themes = ui_theme_count();
    for (int t = 0; t < themes; t++) {
        char name[24], value[48];
        snprintf(name, sizeof(name), "%.14s+image", ui_theme_name(t));
        snprintf(value, sizeof(value), "%s=bench.jpg", ui_theme_name(t));
        settings_set_value("ui.backgrounds", value);
        step_begin(name);
        const int64_t t0 = esp_timer_get_time();
        ui_set_theme(t);
        repaint_once(disp);
        s_step.switch_us = (uint64_t)(esp_timer_get_time() - t0);
        for (int i = 1; i < FRAMES_PER_THEME; i++) {
            repaint_once(disp);
        }
        step_end();
    }
    if (had) {
        settings_set_value("ui.backgrounds", saved);
    } else {
        settings_unset("ui.backgrounds");
    }
    ui_background_reload();
}

static void run_pages_and_themes(lv_display_t *disp)
{
    const int pages = ui_page_count();
    for (int p = 0; p < pages; p++) {
        char name[24];
        snprintf(name, sizeof(name), "page %d", p + 1);
        step_begin(name);
        const int64_t t0 = esp_timer_get_time();
        ui_show_page(p);
        repaint_once(disp);
        s_step.switch_us = (uint64_t)(esp_timer_get_time() - t0);
        for (int i = 1; i < FRAMES_PER_PAGE; i++) {
            repaint_once(disp);
        }
        step_end();
    }
    ui_show_page(0);

    /* Each theme (restyles every widget), on the first page. */
    const int themes = ui_theme_count();
    for (int t = 0; t < themes; t++) {
        char name[24];
        snprintf(name, sizeof(name), "%s", ui_theme_name(t));
        step_begin(name);
        const int64_t t0 = esp_timer_get_time();
        ui_set_theme(t);
        repaint_once(disp);
        s_step.switch_us = (uint64_t)(esp_timer_get_time() - t0);
        for (int i = 1; i < FRAMES_PER_THEME; i++) {
            repaint_once(disp);
        }
        step_end();
    }
}

/* Full repaints of every page with one setup, as one row. */
static void run_setup(lv_display_t *disp, const setup_t *st, row_t *out)
{
    step_begin(st->name);
    const int pages = ui_page_count();
    for (int p = 0; p < pages; p++) {
        ui_show_page(p);
        for (int i = 0; i < FRAMES_PER_SETUP; i++) {
            repaint_once(disp);
        }
    }
    ui_show_page(0);
    *out = step_row();
}

/* The dashboard running as usual: the LVGL loop with its timers, for a while per page. */
static void run_live(lv_display_t *disp)
{
    printf("\n%-14s %8s %10s %10s %8s\n", "live", "frames/s", "Kpx/frame", "max ms", "busy %");
    const int pages = ui_page_count();
    row_t rows[MAX_PAGES_LIVE];
    int nrows = 0;
    for (int p = 0; p < pages; p++) {
        ui_show_page(p);
        repaint_once(disp);                     /* the switch itself is not the point here */
        step_begin("");
        uint64_t busy = 0;
        const int64_t start = esp_timer_get_time();
        while (esp_timer_get_time() - start < LIVE_MS_PER_PAGE * 1000LL) {
            const int64_t t0 = esp_timer_get_time();
            uint32_t next = lv_timer_handler();
            busy += (uint64_t)(esp_timer_get_time() - t0);
            next = next < 1 ? 1 : next > 30 ? 30 : next;
            vTaskDelay(pdMS_TO_TICKS(next) ? pdMS_TO_TICKS(next) : 1);
        }
        const double secs = (esp_timer_get_time() - start) / 1e6;
        char name[24];
        snprintf(name, sizeof(name), "page %d", p + 1);
        printf("%-14s %8.1f %10.1f %10.1f %8.1f\n", name, s_step.frames / secs,
               s_step.frames ? s_step.px_sum / (double)s_step.frames / 1000.0 : 0.0, s_step.total_us_max / 1000.0,
               100.0 * busy / ((esp_timer_get_time() - start)));
        if (nrows < MAX_PAGES_LIVE && s_step.frames) {
            strlcpy(s_step.name, name, sizeof(s_step.name));
            rows[nrows++] = step_row();
        }
    }
    print_breakdown(rows, nrows);
    ui_show_page(0);
}

/* ------------------------------------------------------------------ Task --- */

static TaskHandle_t s_waiter;

static void bench_task(void *arg)
{
    (void)arg;
    print_heap("start");

    switch (CONFIG_DESK_DISPLAY_ROTATION_DEG) {
    case 90:  s_rotation = ESP_LV_ADAPTER_ROTATE_90; break;
    case 180: s_rotation = ESP_LV_ADAPTER_ROTATE_180; break;
    case 270: s_rotation = ESP_LV_ADAPTER_ROTATE_270; break;
    default:  s_rotation = ESP_LV_ADAPTER_ROTATE_0; break;
    }
    s_fb_bytes = align_up((size_t)PHYS_W * PHYS_H * BENCH_BPP);
    s_fb = heap_caps_aligned_alloc(ALIGN, s_fb_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    if (!s_fb) {
        printf("uibench: out of PSRAM for the frame buffer\n");
        goto done;
    }
    const ppa_client_config_t pc = { .oper_type = PPA_OPERATION_SRM, .max_pending_trans_num = 1 };
    if (ppa_register_client(&pc, &s_ppa) != ESP_OK) {
        s_ppa = NULL;
    } else {
        const ppa_event_callbacks_t cbs = { .on_trans_done = ppa_done };
        ppa_client_register_event_callbacks(s_ppa, &cbs);
    }

    if (!buffers_take()) {
        printf("uibench: out of PSRAM for the draw buffer\n");
        goto done;
    }

    lv_init();
    lv_tick_set_cb(bench_tick_ms);
    lv_display_t *disp = lv_display_create(BENCH_W, BENCH_H);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_flush_cb(disp, bench_flush);
    lv_display_add_event_cb(disp, on_render_start, LV_EVENT_RENDER_START, NULL);
    lv_display_add_event_cb(disp, on_render_ready, LV_EVENT_RENDER_READY, NULL);

    /* The setup board.c uses, or the nearest that exists. */
    if (!setup_apply(disp, SETUP_BOARD)) {
        setup_apply(disp, SETUP_SYNC);
    }
    print_heap("after lv_init");

    core_cfg_t cfg;
    core_settings(&cfg);
    /* No lock: ui_lock() stays false, so the services leave LVGL alone (see the top). */
    static const ui_host_t host = { .bg_list = bench_bg_list, .bg_load = bench_bg_load };
    ui_set_host(&host);
    ui_init(cfg.theme);
    print_heap("after ui_init");
    const int original_theme = ui_get_theme();

    printf("uibench: %dx%d logical, rotated %d into a %dx%d PSRAM frame buffer, RGB565\n", BENCH_W, BENCH_H,
           CONFIG_DESK_DISPLAY_ROTATION_DEG, PHYS_W, PHYS_H);
    printf("uibench: %d draw threads, CPU %d MHz\n", LV_DRAW_SW_DRAW_UNIT_CNT, CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
    printf("network: %s (cards show what the services have fetched)\n",
           net_is_connected() ? "connected" : "not connected");

    /* Warm up: the first frames build the style and font caches. */
    step_begin("warm-up");
    for (int i = 0; i < 5; i++) {
        repaint_once(disp);
    }
    s_row_count = 0;

    /* 1. Pages and themes with the setup in use. */
    run_pages_and_themes(disp);
    run_theme_images(disp);
    ui_set_theme(original_theme);
    printf("\nFull repaints, %s (%u KB draw buffer):\n", s_setup->name, (unsigned)(s_buf_bytes / 1024));
    print_header("step");
    for (int i = 0; i < s_row_count; i++) {
        print_row(&s_rows[i]);
    }
    print_breakdown(s_rows, s_row_count);

    /* 2. Each draw-buffer setup, every page. */
    printf("\nFull repaints of every page, by draw buffer (rows, memory, rotation):\n");
    print_header("setup");
    row_t setup_rows[SETUP_N];
    int setup_n = 0;
    for (int i = 0; i < SETUP_N; i++) {
        if (!setup_apply(disp, &SETUPS[i])) {
            continue;
        }
        repaint_once(disp);                     /* settle after the switch */
        s_ppa_errors = 0;
        row_t *r = &setup_rows[setup_n++];
        run_setup(disp, &SETUPS[i], r);
        print_row(r);
        if (s_ppa_errors) {
            printf("%-14s %u PPA errors\n", "", (unsigned)s_ppa_errors);
        }
    }
    print_breakdown(setup_rows, setup_n);

    /* 3. Live, with the setup board.c uses. */
    if (setup_apply(disp, SETUP_BOARD) || setup_apply(disp, SETUP_SYNC)) {
        printf("\nLive, %s, %d s per page (draw + flush of what changed):", s_setup->name,
               LIVE_MS_PER_PAGE / 1000);
        run_live(disp);

        /* The theme with falling code behind the cards, which redraws the visible
         * background 20 times a second. */
        for (int t = 0; t < ui_theme_count(); t++) {
            if (ui_theme_at(t)->rain) {
                printf("\nLive, %s theme (falling code):", ui_theme_name(t));
                ui_set_theme(t);
                run_live(disp);
                ui_set_theme(original_theme);
                break;
            }
        }
    }

    /* 4. Background images with the adapter's PPA fills and blends, which copy large images
     *    with the PPA. Last: once installed, it stays. */
    if (setup_apply(disp, SETUP_BOARD)) {
        lvgl_port_ppa_v9_init(disp);
        s_row_count = 0;
        step_begin("Midnight");
        ui_set_theme(0);
        for (int i = 0; i < FRAMES_PER_THEME; i++) {
            repaint_once(disp);
        }
        step_end();
        run_theme_images(disp);
        ui_set_theme(original_theme);
        printf("\nWith PPA fills and blends (enable_ppa_accel), %s:\n", s_setup->name);
        print_header("step");
        for (int i = 0; i < s_row_count; i++) {
            print_row(&s_rows[i]);
        }
        print_breakdown(s_rows, s_row_count);
    }
    print_heap("end");

    printf("\nA 60 Hz panel refreshes 60 times a second, so a frame must take under 16.7 ms to keep up.\n");
    printf("Full repaints happen on a page or theme switch; usually only the changed parts are drawn.\n");

done:
    heap_caps_free(s_fb);
    heap_caps_free(s_psram_buf);
    heap_caps_free(s_psram_buf2);
    heap_caps_free(s_int_buf);
    if (s_ppa) {
        ppa_unregister_client(s_ppa);
    }
    xTaskNotifyGive(s_waiter);
    vTaskDelete(NULL);
}

int ui_bench_run(void)
{
    if (board_has_display()) {
        printf("a display is connected: the UI is already running on it\n");
        return 1;
    }
    if (s_ran) {
        printf("uibench already ran since boot; reboot to run it again\n");
        return 1;
    }
    s_ran = true;

    s_waiter = xTaskGetCurrentTaskHandle();
    if (xTaskCreate(bench_task, "uibench", BENCH_TASK_STACK, NULL, 5, NULL) != pdPASS) {
        printf("uibench: could not start the task\n");
        s_ran = false;
        return 1;
    }
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    return 0;
}
