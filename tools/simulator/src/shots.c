/*
 * Screenshot mode (simulator --shots <dir>): renders the real UI offscreen and writes
 * PNGs of every theme, page and settings sheet, plus a scripted drag-and-drop demo.
 *
 * Nothing touches the network or the real settings: NVS is kept in memory, the widgets'
 * services are not started, and each widget's preview.c supplies mock settings and data
 * (ui_widget.h, UI_PREVIEW_REGISTER). Time is simulated, so runs give the same result.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "backgrounds.h"
#include "board.h"
#include "lvgl.h"
#include "schedule_sheet.h"
#include "settings.h"
#include "ui.h"

#define W 1920
#define H 480

static uint8_t *s_fb;
static bool s_rgb565;               /* SIM_SHOTS_RGB565 set: drawn like on the device */
static uint32_t s_ms = 100000;
static struct { bool down; int32_t x, y; } s_touch;

static uint32_t tick_ms(void)
{
    return s_ms;
}

static void touch_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->point.x = s_touch.x;
    data->point.y = s_touch.y;
    data->state = s_touch.down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

/* Advance simulated time, letting LVGL read the touch every 10 ms. The main thread holds
 * the LVGL lock all along and lets go of it only between ticks, for the threads of the
 * sheets (the Wi-Fi scan, the place search) to show their results. */
static void run_ms(uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 10) {
        s_ms += 10;
        lv_timer_handler();
        board_lvgl_unlock();
        board_lvgl_lock(-1);
    }
}

/* Move the touch in small steps, like a finger. */
static void touch_move(int32_t x, int32_t y, uint32_t ms)
{
    const int32_t x0 = s_touch.x, y0 = s_touch.y;
    const int steps = (int)(ms / 10);
    for (int i = 1; i <= steps; i++) {
        s_touch.x = x0 + (x - x0) * i / steps;
        s_touch.y = y0 + (y - y0) * i / steps;
        run_ms(10);
    }
}

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    const int w = lv_area_get_width(a), h = lv_area_get_height(a);
    for (int y = 0; y < h; y++) {
        uint8_t *dst = s_fb + ((a->y1 + y) * W + a->x1) * 4;
        if (!s_rgb565) {
            memcpy(dst, px + y * w * 4, (size_t)w * 4);
            continue;
        }
        const uint16_t *src = (const uint16_t *)(px + y * lv_draw_buf_width_to_stride(w, LV_COLOR_FORMAT_RGB565));
        for (int x = 0; x < w; x++, dst += 4) {
            const uint16_t c = src[x];
            dst[0] = (uint8_t)((c & 0x1F) << 3);
            dst[1] = (uint8_t)(((c >> 5) & 0x3F) << 2);
            dst[2] = (uint8_t)((c >> 11) << 3);
            dst[3] = 0xFF;
        }
    }
    lv_display_flush_ready(d);
}

static void save_png(const char *path)
{
    char ppm[1024];
    snprintf(ppm, sizeof(ppm), "%s.ppm", path);
    FILE *f = fopen(ppm, "wb");
    if (!f) {
        fprintf(stderr, "cannot write %s\n", ppm);
        return;
    }
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        const uint8_t *p = s_fb + i * 4;
        fputc(p[2], f);
        fputc(p[1], f);
        fputc(p[0], f);
    }
    fclose(f);
    char cmd[3200];
    snprintf(cmd, sizeof(cmd), "convert '%s' '%s' && rm -f '%s'", ppm, path, ppm);
    if (system(cmd) != 0) {
        fprintf(stderr, "convert failed (is ImageMagick installed?)\n");
    }
}

/* <dir>/<theme>_<name>.png, all lower case. */
static void shot(lv_display_t *d, const char *dir, const char *theme, const char *name)
{
    lv_refr_now(d);
    lv_refr_now(d);
    char file[128], path[700];
    snprintf(file, sizeof(file), "%s%s%s", theme ? theme : "", theme ? "_" : "", name);
    for (char *c = file; *c; c++) {
        if (*c >= 'A' && *c <= 'Z') *c += 32;
    }
    snprintf(path, sizeof(path), "%s/%s.png", dir, file);
    save_png(path);
    printf("wrote %s\n", path);
}

static bool host_lock(void)
{
    return board_lvgl_lock(-1);     /* a recursive mutex: the main thread holds it already */
}

static void host_unlock(void)
{
    board_lvgl_unlock();
}

static void host_import(char *msg, size_t n)
{
    snprintf(msg, n, "No DESK.CFG on the uSD card.");
}

/* Background images: the files on the uSD image when there is one (--sd), else two
 * made-up pictures, so the shots show the feature without any files. */
static bool s_bg_mock;

static int host_bg_list(char (*names)[UI_BG_NAME_MAX], int max)
{
    const int n = backgrounds_list(names, max);
    s_bg_mock = n == 0;
    if (!s_bg_mock) {
        return n;
    }
    static const char *const MOCK[] = { "sunset.jpg", "mountains.jpg" };
    for (int i = 0; i < 2 && i < max; i++) {
        snprintf(names[i], UI_BG_NAME_MAX, "%s", MOCK[i]);
    }
    return max < 2 ? max : 2;
}

static uint16_t rgb565(int r, int g, int b)
{
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

/* A sunset: sky gradient, a sun and two ridges of hills. */
static void mock_picture(uint16_t *px, int w, int h)
{
    for (int y = 0; y < h; y++) {
        const int t = y * 255 / (h - 1);
        for (int x = 0; x < w; x++) {
            int r = 40 + (230 - 40) * t / 255, g = 30 + (120 - 30) * t / 255, b = 90 - 50 * t / 255;
            const int dx = x - w * 7 / 10, dy = y - h * 55 / 100;
            if (dx * dx + dy * dy < 90 * 90) {
                r = 255, g = 210, b = 120;
            }
            const int hill1 = h * 70 / 100 + (int)(40 * __builtin_sin(x / 160.0));
            const int hill2 = h * 82 / 100 + (int)(30 * __builtin_sin(x / 90.0 + 1.3));
            if (y > hill2) {
                r = 25, g = 18, b = 40;
            } else if (y > hill1) {
                r = 70, g = 40, b = 70;
            }
            px[y * w + x] = rgb565(r, g, b);
        }
    }
}

static bool host_bg_load(const char *name, uint16_t *px, int w, int h, char *err, size_t err_size)
{
    if (!s_bg_mock) {
        return backgrounds_load(name, px, w, h, err, err_size);
    }
    mock_picture(px, w, h);
    return true;
}

static void hold_corner(int32_t x, int32_t y)
{
    s_touch.x = x;
    s_touch.y = y;
    s_touch.down = true;
    run_ms(1100);
}

/* The flip clock turning from 14:39 to 14:40: two flaps falling, landing, and at rest. */
static void flip_demo(lv_display_t *d, const char *dir)
{
    ui_set_theme(0);
    ui_set_layout("");                              /* the clock on page 1 */
    ui_show_page(0);
    ui_previews_run(UI_PREVIEW_DATA, NULL);         /* 14:32 */
    struct tm tm = { 0 };
    tm.tm_year = 2026 - 1900; tm.tm_mon = 10; tm.tm_mday = 26; tm.tm_hour = 14; tm.tm_min = 39;
    tm.tm_wday = 4; tm.tm_yday = 329;
    ui_publish("time", &tm);
    run_ms(1000);
    tm.tm_min = 40;
    ui_publish("time", &tm);
    run_ms(120);
    shot(d, dir, NULL, "flip_1_fall");              /* upper leaves halfway down */
    run_ms(100);
    shot(d, dir, NULL, "flip_2_land");              /* lower leaves on their way */
    run_ms(140);
    shot(d, dir, NULL, "flip_3_land");
    run_ms(300);
    shot(d, dir, NULL, "flip_4_done");
    ui_previews_run(UI_PREVIEW_DATA, NULL);         /* back to 14:32, at once */
}

/*
 * Rearranging by touch. The clock does not fit next to Spotify and News, so holding it at
 * the right edge opens page 3 for it. Then Mail is carried past full page 2 to join it.
 * Needs the default widgets; with others built in the shots still run but show other moves.
 */
static void drag_demo(lv_display_t *d, const char *dir)
{
    ui_set_theme(0);
    ui_set_layout("");
    ui_show_page(0);
    ui_previews_run(UI_PREVIEW_DATA, NULL);
    run_ms(50);

    s_touch.x = 650;                /* clock card: x 20-682, the grip is its top-right 84 px */
    s_touch.y = 50;
    s_touch.down = true;
    run_ms(600);
    shot(d, dir, NULL, "drag_1_hold");      /* ring partly filled */
    run_ms(500);
    touch_move(1250, 120, 400);
    shot(d, dir, NULL, "drag_2_move");      /* clock lifted, gap after weather */
    touch_move(1895, 120, 300);
    run_ms(700);
    shot(d, dir, NULL, "drag_3_newpage");   /* page 2 is full: a new page 3 */
    s_touch.down = false;
    run_ms(100);
    shot(d, dir, NULL, "drag_4_drop");

    ui_show_page(0);
    run_ms(50);
    hold_corner(1830, 50);          /* mail, now the right card on page 1 */
    touch_move(1895, 200, 300);
    run_ms(700);                    /* page 2 has no room: straight to page 3 */
    touch_move(300, 200, 500);      /* to the left of the clock */
    run_ms(100);
    shot(d, dir, NULL, "drag_5_skip");
    s_touch.down = false;
    run_ms(100);
    shot(d, dir, NULL, "drag_6_drop");

    /* A short tap on a corner must not pick the card up. */
    s_touch.x = 1860; s_touch.y = 50; s_touch.down = true;
    run_ms(300);
    s_touch.down = false;
    run_ms(100);
    shot(d, dir, NULL, "drag_7_tap");

    char saved[256] = "";
    settings_get_value("ui.layout", saved, sizeof(saved), false);
    printf("saved ui.layout = \"%s\"\n", saved);
    settings_unset("ui.layout");
    ui_set_layout("");
}

int sim_shots(const char *dir, const char *only_theme)
{
    board_lvgl_lock(-1);            /* held to the end; run_ms() lets other threads in */
    lv_init();
    lv_tick_set_cb(tick_ms);
    s_fb = malloc((size_t)W * H * 4);
    uint8_t *buf = malloc((size_t)W * H * 4);
    lv_display_t *d = lv_display_create(W, H);
    /* SIM_SHOTS_RGB565=<rows>: RGB565 in strips of that many rows, as on the device, to test
     * the 16-bit drawing code and the clipping at strip edges. Otherwise ARGB8888, whole. */
    const char *rows = getenv("SIM_SHOTS_RGB565");
    s_rgb565 = rows && atoi(rows) > 0;
    if (s_rgb565) {
        const uint32_t stride = lv_draw_buf_width_to_stride(W, LV_COLOR_FORMAT_RGB565);
        const int n = atoi(rows) < H ? atoi(rows) : H;
        lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
        lv_display_set_buffers(d, buf, NULL, stride * (uint32_t)n, LV_DISPLAY_RENDER_MODE_PARTIAL);
    } else {
        lv_display_set_color_format(d, LV_COLOR_FORMAT_ARGB8888);
        lv_display_set_buffers(d, buf, NULL, (uint32_t)W * H * 4, LV_DISPLAY_RENDER_MODE_FULL);
    }
    lv_display_set_flush_cb(d, flush_cb);

    if (settings_init() != ESP_OK) {
        return 1;
    }
    static const ui_host_t host = { .lock = host_lock, .unlock = host_unlock, .import_sd_config = host_import,
                                    .bg_list = host_bg_list, .bg_load = host_bg_load };
    ui_set_host(&host);
    schedule_sheet_register();
    ui_init(0);
    ui_previews_run(UI_PREVIEW_DATA, NULL);

    /* Every widget on the dashboard, also those that start switched off. */
    char all[512] = "";
    for (int i = 0; i < ui_widget_n(); i++) {
        strncat(all, i ? "," : "", sizeof(all) - strlen(all) - 1);
        strncat(all, ui_widget_at(i)->name, sizeof(all) - strlen(all) - 1);
    }
    ui_set_layout(all);
    ui_update_status(true, "Swedspot_Guest");

    lv_indev_t *touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touch, touch_read);
    lv_indev_set_display(touch, d);
    s_touch.x = 1800;
    s_touch.y = 300;

    for (int t = 0; t < ui_theme_count(); t++) {
        const char *theme = ui_theme_name(t);
        if (only_theme && strcasecmp(only_theme, theme) != 0) {
            continue;
        }
        ui_set_theme(t);
        for (int p = 0; p < ui_page_count(); p++) {
            ui_show_page(p);
            ui_previews_run(UI_PREVIEW_DATA, NULL);
            char name[16];
            snprintf(name, sizeof(name), "page%d", p + 1);
            shot(d, dir, theme, name);
        }
        ui_show_page(0);

        ui_settings_open();
        shot(d, dir, theme, "settings");
        if (t == 0) {
            /* Swipe the row of cards to the left, starting on a button: it scrolls, no click. */
            s_touch.x = 1500; s_touch.y = 410; s_touch.down = true;
            run_ms(50);
            touch_move(1000, 410, 500);
            s_touch.down = false;
            run_ms(800);
            shot(d, dir, NULL, "settings_scrolled");
            s_touch.x = 1800; s_touch.y = 300;
            ui_close_sheets();
            ui_settings_open();             /* ui_settings_open() leaves the scroll; reset it */
        }

        /* Every settings sheet (core pages and widgets'), filled in by its preview. */
        for (int i = 0; i < ui_settings_page_count(); i++) {
            const char *name = ui_settings_page_name(i);
            if (ui_settings_page_open(name)) {
                ui_previews_run(UI_PREVIEW_SHEET, name);
                shot(d, dir, theme, name);
            }
        }

        ui_widgets_open();
        shot(d, dir, theme, "widgets");
        ui_close_sheets();

        /* Aurora's sheet as designed, then with colours of its own. */
        if (strcasecmp(theme, "Aurora") == 0) {
            ui_aurora_open();
            shot(d, dir, theme, "aurora");
            static const char *const custom[][2] = {
                { "ui.aurora.bg", "#0B2A1E" }, { "ui.aurora.bg2", "#3A2A0C" }, { "ui.aurora.text", "#FFF4E0" },
                { "ui.aurora.card", "#2E6B5A" },
                { "ui.aurora.accent", "#FFA040" }, { "ui.aurora.accent2", "#45E08C" }, { "ui.aurora.glass", "60" },
            };
            for (size_t k = 0; k < sizeof(custom) / sizeof(custom[0]); k++) {
                settings_set_value(custom[k][0], custom[k][1]);
            }
            ui_aurora_reload();                 /* no settings listener here */
            shot(d, dir, theme, "aurora_custom");
            ui_close_sheets();
            ui_show_page(0);
            shot(d, dir, theme, "page1_custom");
            for (size_t k = 0; k < sizeof(custom) / sizeof(custom[0]); k++) {
                settings_unset(custom[k][0]);
            }
            ui_aurora_reload();
        }

        /* A background image on the first and on the glassy theme: the picker, then the pages. */
        if (t == 0 || strcasecmp(theme, "Aurora") == 0) {
            char names[2][UI_BG_NAME_MAX];
            if (host_bg_list(names, 2) > 0) {
                char value[UI_BG_NAME_MAX + 32];
                snprintf(value, sizeof(value), "%s=%s", theme, names[0]);
                settings_set_value("ui.backgrounds", value);
                ui_background_reload();
                ui_backgrounds_open();
                shot(d, dir, theme, "background");
                ui_close_sheets();
                ui_show_page(0);
                shot(d, dir, theme, "page1_background");
                settings_unset("ui.backgrounds");
                ui_background_reload();
            }
        }
    }
    if (!only_theme) {
        drag_demo(d, dir);
        flip_demo(d, dir);
    }
    return 0;
}
