/*
 * Design preview: renders the real UI code with LVGL on the PC and writes PNG
 * screenshots, so themes and layouts can be reviewed without the panel.
 *
 *   ./preview <out_dir> [theme_index|all] [page_index|all]
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "lvgl.h"
#include "ui.h"

#define W 1920
#define H 480

static uint8_t *s_fb;

static uint32_t tick_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    const int w = lv_area_get_width(a), h = lv_area_get_height(a);
    for (int y = 0; y < h; y++) {
        memcpy(s_fb + ((a->y1 + y) * W + a->x1) * 4, px + y * w * 4, (size_t)w * 4);
    }
    lv_display_flush_ready(d);
}

static void save_png(const char *path)
{
    char ppm[512];
    snprintf(ppm, sizeof(ppm), "%s.ppm", path);
    FILE *f = fopen(ppm, "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        const uint8_t *p = s_fb + i * 4;
        fputc(p[2], f);
        fputc(p[1], f);
        fputc(p[0], f);
    }
    fclose(f);
    char cmd[1200];
    snprintf(cmd, sizeof(cmd), "convert '%s' '%s' && rm -f '%s'", ppm, path, ppm);
    if (system(cmd) != 0) {
        fprintf(stderr, "convert failed\n");
    }
}

/* ------------------------------------------------------------- Mock data --- */

static void mock_data(void)
{
    const time_t now = time(NULL);

    struct tm tm = { 0 };
    tm.tm_year = 2026 - 1900; tm.tm_mon = 10; tm.tm_mday = 26; tm.tm_hour = 14; tm.tm_min = 32;
    tm.tm_wday = 4; tm.tm_yday = 329;
    ui_update_clock(&tm);

    weather_data_t w = { 0 };
    w.updated = now - 120;
    strcpy(w.place, "Stockholm, Sweden");
    w.temp = -0.4f; w.feels_like = -4.0f; w.wind = 2.1f; w.code = 3; w.is_day = true;
    const struct { const char *d; int code; float hi, lo; int pop; } days[WEATHER_DAYS] = {
        { "2026-11-26", 3, 0.4f, -4.2f, 0 },
        { "2026-11-27", 2, 0.8f, -3.3f, 10 },
        { "2026-11-28", 61, 2.2f, -0.6f, 70 },
        { "2026-11-29", 71, 3.3f, 0.2f, 40 },
    };
    for (int i = 0; i < WEATHER_DAYS; i++) {
        strcpy(w.day[i].date, days[i].d);
        w.day[i].code = days[i].code; w.day[i].tmax = days[i].hi; w.day[i].tmin = days[i].lo;
        w.day[i].precip_pct = days[i].pop;
    }
    ui_update_weather(&w);

    static mail_data_t m;
    m.state = MAIL_STATE_OK; m.updated = now; m.unread = 12; m.count = 5;
    const struct { const char *from, *subject; int ago; } mails[5] = {
        { "Björn Åkesson", "Välkommen till oss – här är din faktura för november", 8 },
        { "Skatteverket", "Din deklaration är klar att granska", 95 },
        { "GitHub", "[DeskCompanion] Run failed: build (push)", 190 },
        { "Anna Svensson", "Re: Middag på lördag?", 60 * 27 },
        { "SJ", "Din biljett till Göteborg den 3 december", 60 * 60 * 3 },
    };
    for (int i = 0; i < 5; i++) {
        m.items[i].uid = 100 - i;
        strcpy(m.items[i].from, mails[i].from);
        strcpy(m.items[i].subject, mails[i].subject);
        m.items[i].date = now - mails[i].ago * 60;
    }
    ui_update_mail(&m);

    static ui_spotify_t s;
    s.valid = true; s.playing = true;
    strcpy(s.title, "Dancing On My Own");
    strcpy(s.artist, "Robyn");
    strcpy(s.album, "Body Talk");
    s.pos_s = 83; s.len_s = 288;
    s.queue_n = 4;
    const char *qt[4] = { "Ghost", "Call Your Girlfriend", "Hang With Me", "Indestructible" };
    const char *qa[4] = { "Robyn", "Robyn", "Robyn", "Robyn" };
    for (int i = 0; i < 4; i++) {
        strcpy(s.queue[i].title, qt[i]);
        strcpy(s.queue[i].artist, qa[i]);
    }
    ui_update_spotify(&s);

    static news_data_t n;
    n.updated = now - 300; n.count = 6;
    const struct { const char *t, *s; int ago; } items[6] = {
        { "Bangkok: Flera kritiskt skadade efter oljeexplosion", "Göteborgs-Posten", 20 },
        { "Signalfel ger förseningar i tågtrafiken torsdag", "UNT", 95 },
        { "Norrköping visar vägen för de rödgröna – här styr S, V, C och MP", "Dagens Nyheter", 110 },
        { "DN Direkt – Allt fler dödas i Ukraina – systrar sörjer sin mamma", "Dagens Nyheter", 130 },
        { "Par rånades när de låg och sov – hotades av man med järnrör", "SVT Nyheter", 190 },
        { "EU-ledare bråkar i Bryssel: ”Det blir en batalj”", "Västerbottens-Kuriren", 230 },
    };
    for (int i = 0; i < 6; i++) {
        strcpy(n.items[i].title, items[i].t);
        strcpy(n.items[i].source, items[i].s);
        n.items[i].published = now - items[i].ago * 60;
    }
    ui_update_news(&n);

    ui_update_status(true, "Swedspot_Guest");
}

/* Mock device services for the settings sheets. */
static int s_brightness = 70;
static char s_location[96] = "Stockholm, Sweden";

static void m_set_theme(int idx) { ui_set_theme(idx); }
static void m_set_brightness(int p) { s_brightness = p; }
static int m_get_brightness(void) { return s_brightness; }
static void m_get_location(char *out, size_t n) { snprintf(out, n, "%s", s_location); }
static void m_select(const weather_place_t *p) { snprintf(s_location, sizeof(s_location), "%s, %s", p->name, p->country); }

static void m_search(const char *query, ui_search_result_t done)
{
    (void)query;
    weather_place_t p[3];
    memset(p, 0, sizeof(p));
    snprintf(p[0].name, sizeof(p[0].name), "G\xc3\xb6teborg");
    snprintf(p[0].region, sizeof(p[0].region), "V\xc3\xa4stra G\xc3\xb6taland");
    snprintf(p[0].country, sizeof(p[0].country), "Sweden");
    snprintf(p[1].name, sizeof(p[1].name), "Gothenburg");
    snprintf(p[1].region, sizeof(p[1].region), "Nebraska");
    snprintf(p[1].country, sizeof(p[1].country), "United States");
    snprintf(p[2].name, sizeof(p[2].name), "G\xc3\xb6ttingen");
    snprintf(p[2].region, sizeof(p[2].region), "Lower Saxony");
    snprintf(p[2].country, sizeof(p[2].country), "Germany");
    done(true, p, 3);
}

static const ui_host_t s_host = {
    .set_theme = m_set_theme,
    .set_brightness = m_set_brightness,
    .get_brightness = m_get_brightness,
    .get_location = m_get_location,
    .search_places = m_search,
    .select_place = m_select,
};

int main(int argc, char **argv)
{
    const char *out = argc > 1 ? argv[1] : ".";
    const char *theme_arg = argc > 2 ? argv[2] : "all";
    const char *page_arg = argc > 3 ? argv[3] : "all";

    setenv("TZ", "Europe/Stockholm", 1);
    tzset();

    lv_init();
    lv_tick_set_cb(tick_ms);
    s_fb = malloc((size_t)W * H * 4);
    static uint8_t *buf;
    buf = malloc((size_t)W * H * 4);
    lv_display_t *d = lv_display_create(W, H);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_ARGB8888);
    lv_display_set_buffers(d, buf, NULL, (uint32_t)W * H * 4, LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(d, flush_cb);

    ui_set_host(&s_host);
    ui_init(0);
    mock_data();

    const int t0 = strcmp(theme_arg, "all") == 0 ? 0 : atoi(theme_arg);
    const int t1 = strcmp(theme_arg, "all") == 0 ? ui_theme_count() - 1 : t0;
    const int p0 = strcmp(page_arg, "all") == 0 ? 0 : atoi(page_arg);
    const int p1 = strcmp(page_arg, "all") == 0 ? ui_page_count() - 1 : p0;

    for (int t = t0; t <= t1; t++) {
        for (int p = p0; p <= p1; p++) {
            ui_set_theme(t);
            ui_show_page(p);
            mock_data();
            lv_refr_now(d);
            lv_refr_now(d);
            char path[600];
            snprintf(path, sizeof(path), "%s/%s_page%d.png", out, ui_theme_name(t), p + 1);
            for (char *c = path + strlen(out) + 1; *c; c++) {
                if (*c >= 'A' && *c <= 'Z') *c += 32;
            }
            save_png(path);
            printf("wrote %s\n", path);
        }

        /* Settings sheet and place picker (the picker with a search already run). */
        const char *names[2] = { "settings", "location" };
        for (int k = 0; k < 2; k++) {
            ui_set_theme(t);
            if (k == 0) {
                ui_settings_open();
            } else {
                ui_location_open("G\xc3\xb6teborg");
            }
            lv_refr_now(d);
            lv_refr_now(d);
            char path[600];
            snprintf(path, sizeof(path), "%s/%s_%s.png", out, ui_theme_name(t), names[k]);
            for (char *c = path + strlen(out) + 1; *c; c++) {
                if (*c >= 'A' && *c <= 'Z') *c += 32;
            }
            save_png(path);
            printf("wrote %s\n", path);
            ui_close_sheets();
        }
    }
    return 0;
}
