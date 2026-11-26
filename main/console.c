/*
 * Serial console: lets the device be configured and tested without a display.
 * Type "help" for the command list.
 */

#include "console.h"

#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include <errno.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "esp_console.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"

#include "art_cache.h"
#include "audio.h"
#include "board.h"
#include "mail.h"
#include "net.h"
#include "news.h"
#include "sdcard.h"
#include "spotify.h"
#include "weather.h"
#include "settings.h"
#include "ui.h"
#include "ui_test.h"

static const char *TAG = "console";

static bool parse_int(const char *s, int lo, int hi, int *out)
{
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end == s || *end != '\0' || v < lo || v > hi) {
        printf("expected a number between %d and %d\n", lo, hi);
        return false;
    }
    *out = (int)v;
    return true;
}

static int find_sound(const char *arg)
{
    for (int i = 0; i < SOUND_COUNT; i++) {
        if (strcasecmp(arg, audio_sound_name((sound_id_t)i)) == 0) {
            return i;
        }
    }
    int v;
    char *end = NULL;
    v = (int)strtol(arg, &end, 10);
    if (end != arg && *end == '\0' && v >= 0 && v < SOUND_COUNT) {
        return v;
    }
    return -1;
}

/* ------------------------------------------------------------- Commands --- */

static int cmd_status(int argc, char **argv)
{
    settings_t cfg;
    settings_get(&cfg);
    net_status_t ns;
    net_get_status(&ns);

    printf("display : %s\n", board_has_display() ? "present" : "none (headless)");
    printf("audio   : %s\n", audio_available() ? "ES8311 ready" : "not available");
    printf("wifi    : %s, ssid '%s'%s%s\n", ns.started ? (ns.connected ? "connected" : "disconnected") : "not started",
           ns.ssid, ns.connected ? ", ip " : "", ns.connected ? ns.ip : "");
    if (ns.connected) {
        printf("rssi    : %d dBm\n", ns.rssi);
    }
    printf("c6 fw   : %s\n", ns.cp_fw[0] ? ns.cp_fw : "unknown");
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char buf[48];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S %Z", &tm);
    printf("time    : %s (%s)\n", buf, ns.time_synced ? "synced" : "not synced");
    printf("tz      : %s\n", cfg.timezone);
    printf("ntp     : %s\n", cfg.ntp_server);
    printf("bright  : %u %%\n", cfg.brightness);
    printf("mail snd: %s, sound %s, volume %u %%\n", cfg.mail_sound_enabled ? "on" : "off",
           audio_sound_name((sound_id_t)cfg.mail_sound_id), cfg.mail_sound_volume);
    printf("heap    : %u KB internal free, %u KB PSRAM free\n",
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    return 0;
}

/* Short description of the allowed values of a setting. */
static void describe(const setting_info_t *si, char *out, size_t n)
{
    switch (si->type) {
    case SETTING_INT:
        snprintf(out, n, "%ld-%ld", (long)si->min, (long)si->max);
        break;
    case SETTING_BOOL:
        snprintf(out, n, "on|off");
        break;
    case SETTING_ENUM:
        out[0] = '\0';
        for (int32_t i = si->min; i <= si->max; i++) {
            if (i > si->min) {
                strlcat(out, "|", n);
            }
            strlcat(out, si->enum_names[i], n);
        }
        break;
    default:
        snprintf(out, n, "text, %s%ld chars max", si->min > 0 ? "required, " : "", (long)si->max);
        break;
    }
}

static void print_setting(const setting_info_t *si, bool reveal)
{
    char val[SETTINGS_FEEDS_MAX + 32];
    if (settings_get_value(si->key, val, sizeof(val), reveal) != ESP_OK) {
        snprintf(val, sizeof(val), "?");
    }
    printf("%-20s = %s\n", si->key, val);
}

static int cmd_list(int argc, char **argv)
{
    for (size_t i = 0; i < settings_key_count(); i++) {
        const setting_info_t *si = settings_key_info(i);
        char val[SETTINGS_FEEDS_MAX + 32], desc[96];
        settings_get_value(si->key, val, sizeof(val), false);
        describe(si, desc, sizeof(desc));
        printf("%-20s = %-24s %s [%s]\n", si->key, val, si->help, desc);
    }
    return 0;
}

static int cmd_get(int argc, char **argv)
{
    if (argc > 2) {
        printf("usage: get [key|prefix]\n");
        return 1;
    }
    if (argc == 2 && settings_find(argv[1])) {
        char val[SETTINGS_FEEDS_MAX + 32];
        settings_get_value(argv[1], val, sizeof(val), true);   /* exact key: show secrets */
        printf("%s\n", val);
        return 0;
    }
    const char *prefix = argc == 2 ? argv[1] : "";
    int shown = 0;
    for (size_t i = 0; i < settings_key_count(); i++) {
        const setting_info_t *si = settings_key_info(i);
        if (strncmp(si->key, prefix, strlen(prefix)) == 0) {
            print_setting(si, false);
            shown++;
        }
    }
    if (!shown) {
        printf("no setting matches '%s' (try 'list')\n", prefix);
        return 1;
    }
    return 0;
}

static int cmd_set(int argc, char **argv)
{
    if (argc != 3) {
        printf("usage: set <key> <value>   (quote values with spaces, \"\" for empty; 'list' shows keys)\n");
        return 1;
    }
    esp_err_t err = settings_set_value(argv[1], argv[2]);
    if (err == ESP_ERR_NOT_FOUND) {
        printf("unknown setting '%s' (try 'list')\n", argv[1]);
        return 1;
    }
    if (err == ESP_ERR_INVALID_ARG) {
        char desc[96];
        describe(settings_find(argv[1]), desc, sizeof(desc));
        printf("invalid value for %s, allowed: %s\n", argv[1], desc);
        return 1;
    }
    if (err != ESP_OK) {
        printf("failed: %s\n", esp_err_to_name(err));
        return 1;
    }
    print_setting(settings_find(argv[1]), false);
    if (strncmp(argv[1], "sound.mail.", 11) == 0) {
        audio_notify_mail();    /* audible preview of the new sound/volume */
    }
    return 0;
}

static int cmd_unset(int argc, char **argv)
{
    if (argc != 2) {
        printf("usage: unset <key>   (restore the default value)\n");
        return 1;
    }
    esp_err_t err = settings_unset(argv[1]);
    if (err == ESP_ERR_NOT_FOUND) {
        printf("unknown setting '%s' (try 'list')\n", argv[1]);
        return 1;
    }
    if (err != ESP_OK) {
        printf("failed: %s\n", esp_err_to_name(err));
        return 1;
    }
    print_setting(settings_find(argv[1]), false);
    return 0;
}

/* Convenience for the most common first-time setup step. */
static int cmd_wifi(int argc, char **argv)
{
    if (argc < 2 || argc > 3) {
        printf("usage: wifi <ssid> [password]   (shortcut for 'set wifi.ssid' + 'set wifi.pass')\n");
        return 1;
    }
    esp_err_t err = settings_set_value("wifi.ssid", argv[1]);
    if (err == ESP_OK) {
        err = settings_set_value("wifi.pass", argc == 3 ? argv[2] : "");
    }
    if (err != ESP_OK) {
        printf("failed: %s (ssid max 32 chars, password max 64)\n", esp_err_to_name(err));
        return 1;
    }
    printf("saved, connecting to '%s'\n", argv[1]);
    return 0;
}

static int cmd_sound(int argc, char **argv)
{
    settings_t cfg;
    settings_get(&cfg);
    if (argc == 1) {
        for (int i = 0; i < SOUND_COUNT; i++) {
            printf("%c %d  %s\n", i == cfg.mail_sound_id ? '*' : ' ', i, audio_sound_name((sound_id_t)i));
        }
        printf("usage: sound <id|name>   (* = current mail sound, same as 'set sound.mail.id')\n");
        return 0;
    }
    if (settings_set_value("sound.mail.id", argv[1]) != ESP_OK) {
        printf("unknown sound, run 'sound' for the list\n");
        return 1;
    }
    audio_notify_mail();
    return 0;
}

static int cmd_notify(int argc, char **argv)
{
    /* Same path the Gmail widget will use for a new unread message. */
    esp_err_t err = audio_notify_mail();
    printf("%s\n", err == ESP_OK ? "ok" : esp_err_to_name(err));
    return err == ESP_OK ? 0 : 1;
}

static int cmd_play(int argc, char **argv)
{
    int id, vol = 50;
    if (argc < 2 || (id = find_sound(argv[1])) < 0 || (argc == 3 && !parse_int(argv[2], 0, 100, &vol))) {
        printf("usage: play <id|name> [volume]\n");
        return 1;
    }
    esp_err_t err = audio_play((sound_id_t)id, (uint8_t)vol);
    printf("%s\n", err == ESP_OK ? "ok" : esp_err_to_name(err));
    return err == ESP_OK ? 0 : 1;
}

static int cmd_factory_reset(int argc, char **argv)
{
    settings_factory_reset();
    printf("settings erased, rebooting\n");
    esp_restart();
    return 0;
}

/* Diagnostics: DNS lookup, then a raw NTP request/response over UDP 123. */
static int cmd_netcheck(int argc, char **argv)
{
    const char *host = argc > 1 ? argv[1] : "pool.ntp.org";
    struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_DGRAM };
    struct addrinfo *res = NULL;
    int rc = getaddrinfo(host, "123", &hints, &res);
    if (rc != 0 || !res) {
        printf("dns: '%s' failed (rc=%d)\n", host, rc);
        return 1;
    }
    char ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &((struct sockaddr_in *)res->ai_addr)->sin_addr, ip, sizeof(ip));
    printf("dns: '%s' -> %s\n", host, ip);

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        printf("socket failed errno=%d\n", errno);
        freeaddrinfo(res);
        return 1;
    }
    struct timeval tv = { .tv_sec = 4 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    uint8_t pkt[48] = { 0x1b };   /* LI=0, VN=3, mode=3 (client) */
    ssize_t n = sendto(fd, pkt, sizeof(pkt), 0, res->ai_addr, res->ai_addrlen);
    if (n < 0) {
        printf("udp send failed errno=%d\n", errno);
    } else {
        n = recv(fd, pkt, sizeof(pkt), 0);
        if (n >= 48) {
            uint32_t secs = ((uint32_t)pkt[40] << 24) | ((uint32_t)pkt[41] << 16) | ((uint32_t)pkt[42] << 8) | pkt[43];
            printf("ntp: reply, server time unix %lld\n", (long long)secs - 2208988800LL);
        } else {
            printf("ntp: no reply (n=%d errno=%d)\n", (int)n, errno);
        }
    }
    close(fd);
    freeaddrinfo(res);
    return 0;
}


static void print_age(time_t updated)
{
    const long age = (long)(time(NULL) - updated);
    printf("(updated %ld min %ld s ago)\n", age / 60, age % 60);
}

static weather_place_t s_found[WEATHER_SEARCH_MAX];
static size_t s_found_n;

static int weather_search_cmd(int argc, char **argv)
{
    /* "weather search Göteborg" or "weather search \"Ale kommun\"": join all words */
    char query[SETTINGS_LOCATION_MAX] = "";
    for (int i = 2; i < argc; i++) {
        if (i > 2) strlcat(query, " ", sizeof(query));
        strlcat(query, argv[i], sizeof(query));
    }
    s_found_n = 0;
    esp_err_t err = weather_search(query, s_found, WEATHER_SEARCH_MAX, &s_found_n);
    if (err == ESP_ERR_INVALID_ARG) {
        printf("usage: weather search <at least 2 letters>\n");
        return 1;
    }
    if (err != ESP_OK) {
        printf("search failed: %s (network ready? 'status')\n", esp_err_to_name(err));
        return 1;
    }
    settings_t cfg;
    settings_get(&cfg);
    if (s_found_n == 0) {
        printf("no places match '%s'%s%s\n", query, cfg.weather_country[0] ? " in country " : "",
               cfg.weather_country);
        printf("(country filter: weather.country; 'set weather.country \"\"' searches worldwide)\n");
        return 0;
    }
    for (size_t i = 0; i < s_found_n; i++) {
        const weather_place_t *p = &s_found[i];
        char label[64];
        weather_place_label(p, label, sizeof(label));
        printf("%2u  %-40s %8.4f %8.4f", (unsigned)i + 1, label, p->lat, p->lon);
        if (p->population) printf("  pop %u", (unsigned)p->population);
        printf("\n");
    }
    printf("use 'weather pick <number>'\n");
    return 0;
}

static int cmd_weather(int argc, char **argv)
{
    if (argc >= 2 && strcmp(argv[1], "search") == 0) {
        return weather_search_cmd(argc, argv);
    }
    if (argc >= 2 && strcmp(argv[1], "pick") == 0) {
        const int n = argc == 3 ? atoi(argv[2]) : 0;
        if (n < 1 || (size_t)n > s_found_n) {
            printf("usage: weather pick <number from the last 'weather search'>\n");
            return 1;
        }
        if (weather_select(&s_found[n - 1]) != ESP_OK) {
            printf("failed\n");
            return 1;
        }
        print_setting(settings_find("weather.location"), false);
        printf("fetching... run 'weather' in a few seconds\n");
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "refresh") == 0) {
        weather_refresh();
        printf("refreshing... run 'weather' again in a few seconds\n");
        return 0;
    }
    weather_data_t w;
    if (!weather_get(&w)) {
        printf("no weather data yet (network ready? 'status'; 'weather refresh')\n");
        return 1;
    }
    const char *tu = w.imperial ? "F" : "C", *wu = w.imperial ? "mph" : "m/s";
    printf("%s  ", w.place);
    print_age(w.updated);
    printf("Now: %.1f %s (feels %.1f), %s, wind %.1f %s, %s\n", w.temp, tu, w.feels_like, weather_code_text(w.code),
           w.wind, wu, w.is_day ? "day" : "night");
    for (int i = 0; i < WEATHER_DAYS; i++) {
        printf("  %s  %5.1f / %5.1f %s  rain %3d%%  %s\n", w.day[i].date, w.day[i].tmin, w.day[i].tmax, tu,
               w.day[i].precip_pct, weather_code_text(w.day[i].code));
    }
    return 0;
}

static int cmd_news(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "refresh") == 0) {
        news_refresh();
        printf("refreshing... run 'news' again in a few seconds\n");
        return 0;
    }
    news_data_t *n = heap_caps_malloc(sizeof(*n), MALLOC_CAP_SPIRAM);
    if (!n) {
        return 1;
    }
    int rc = 0;
    if (!news_get(n)) {
        printf("no news yet (network ready? 'status'; 'news refresh')\n");
        rc = 1;
    } else {
        printf("%u headlines ", (unsigned)n->count);
        print_age(n->updated);
        for (size_t i = 0; i < n->count; i++) {
            struct tm tm;
            char when[20] = "          ?";
            if (n->items[i].published) {
                gmtime_r(&n->items[i].published, &tm);
                strftime(when, sizeof(when), "%m-%d %H:%MZ", &tm);
            }
            printf("%2u %s [%s] %s\n", (unsigned)i + 1, when, n->items[i].source[0] ? n->items[i].source : "-",
                   n->items[i].title);
        }
    }
    free(n);
    return rc;
}


static int cmd_mail(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "refresh") == 0) {
        mail_refresh();
        printf("checking... run 'mail' again in a few seconds\n");
        return 0;
    }
    mail_data_t *m = malloc(sizeof(*m));
    if (!m) {
        return 1;
    }
    const bool have = mail_get(m);
    printf("state: %s\n", mail_state_name(m->state));
    if (m->state == MAIL_STATE_NOT_CONFIGURED) {
        printf("set mail.user <address> and mail.pass <app password> (see 'list')\n");
    } else if (m->state == MAIL_STATE_AUTH_FAILED) {
        printf("Gmail rejected the login: use a Google app password (2-step verification required)\n");
    }
    if (have) {
        printf("%u unread, showing %u ", m->unread, (unsigned)m->count);
        print_age(m->updated);
        for (size_t i = 0; i < m->count; i++) {
            struct tm tm;
            char when[20] = "          ?";
            if (m->items[i].date) {
                gmtime_r(&m->items[i].date, &tm);
                strftime(when, sizeof(when), "%m-%d %H:%MZ", &tm);
            }
            printf("%2u %s  %-24s %s\n", (unsigned)i + 1, when, m->items[i].from, m->items[i].subject);
        }
    }
    free(m);
    return 0;
}

static int cmd_spotify(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "refresh") == 0) {
        spotify_refresh();
        printf("polling... run 'spotify' again in a few seconds\n");
        return 0;
    }
    if (argc == 2 && (strcmp(argv[1], "playpause") == 0 || strcmp(argv[1], "next") == 0 ||
                      strcmp(argv[1], "prev") == 0)) {
        const spotify_cmd_t cmd = strcmp(argv[1], "playpause") == 0 ? SPOTIFY_CMD_PLAY_PAUSE
                                : strcmp(argv[1], "next") == 0     ? SPOTIFY_CMD_NEXT
                                                                   : SPOTIFY_CMD_PREVIOUS;
        if (spotify_control(cmd) != ESP_OK) {
            printf("not set up: set spotify.client_id and spotify.refresh_token\n");
            return 1;
        }
        printf("sent; run 'spotify' again in a few seconds\n");
        return 0;
    }
    if (argc > 1) {
        printf("usage: spotify [refresh|playpause|next|prev]\n");
        return 1;
    }
    spotify_data_t *d = malloc(sizeof(*d));
    if (!d) {
        return 1;
    }
    spotify_get(d);
    printf("configured: %s, connected: %s\n", d->configured ? "yes" : "no", d->connected ? "yes" : "no");
    if (d->status[0]) {
        printf("status: %s\n", d->status);
    }
    if (d->updated) {
        print_age(d->updated);
    }
    if (d->has_track) {
        printf("%s %s - %s (%s) %u:%02u / %u:%02u\n", d->playing ? "playing:" : "paused:",
               d->now.artists, d->now.title, d->now.album,
               (unsigned)(d->position_s / 60), (unsigned)(d->position_s % 60),
               (unsigned)(d->length_s / 60), (unsigned)(d->length_s % 60));
        for (size_t i = 0; i < d->queue_n; i++) {
            printf("  next %u: %s - %s\n", (unsigned)i + 1, d->queue[i].artists, d->queue[i].title);
        }
    } else if (d->configured && d->connected) {
        printf("nothing playing\n");
    }
    printf("cover art: %s\n", d->art_id ? "loaded" : "none");
    free(d);
    return 0;
}

static int cmd_theme(int argc, char **argv)
{
    settings_t cfg;
    settings_get(&cfg);
    if (argc == 1) {
        for (int i = 0; i < ui_theme_count(); i++) {
            printf("%s %-9s %s\n", i == cfg.ui_theme ? "*" : " ", ui_theme_name(i), ui_theme_description(i));
        }
        printf("change with: theme <name>   (saved, applied immediately)\n");
        return 0;
    }
    char lower[16];
    strlcpy(lower, argv[1], sizeof(lower));
    for (char *c = lower; *c; c++) *c = (char)tolower((unsigned char)*c);
    if (settings_set_value("ui.theme", lower) != ESP_OK) {
        printf("unknown theme '%s' (try 'theme')\n", argv[1]);
        return 1;
    }
    printf("theme: %s%s\n", lower, board_has_display() ? "" : "  (no display connected, saved for later)");
    return 0;
}

static int cmd_uitest(int argc, char **argv)
{
    if (!board_has_display()) {
        printf("no display connected\n");
        return 1;
    }
    if (board_lvgl_lock(1000)) {
        ui_test_create();       /* colour bars, touch marker and brightness slider on top of the UI */
        board_lvgl_unlock();
    }
    printf("hardware test screen shown (reboot to leave)\n");
    return 0;
}

/* Write, read back and remove one cached image: proves the card and the cache work. */
static int sd_selftest(void)
{
    uint8_t pattern[4096];
    for (size_t i = 0; i < sizeof(pattern); i++) {
        pattern[i] = (uint8_t)(i * 31 + 7);
    }
    const char *key = "desk-companion-selftest";
    esp_err_t err = art_cache_put(key, pattern, sizeof(pattern));
    if (err != ESP_OK) {
        printf("write failed: %s\n", esp_err_to_name(err));
        return 1;
    }
    uint8_t *back = NULL;
    size_t len = 0;
    err = art_cache_get(key, &back, &len);
    const bool same = err == ESP_OK && len == sizeof(pattern) && memcmp(back, pattern, len) == 0;
    free(back);
    art_cache_remove(key);
    if (!same) {
        printf("test FAIL: read back %s\n", err == ESP_OK ? "different data" : esp_err_to_name(err));
        return 1;
    }
    printf("test PASS: wrote, read back and removed %u bytes\n", (unsigned)sizeof(pattern));
    return 0;
}

static int cmd_sd(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "mount") == 0) {
        const esp_err_t err = sdcard_mount();
        printf("mount: %s\n", err == ESP_ERR_INVALID_STATE ? "already mounted" : esp_err_to_name(err));
        return err == ESP_OK ? 0 : 1;
    }
    if (argc == 2 && strcmp(argv[1], "unmount") == 0) {
        const esp_err_t err = sdcard_unmount();
        printf("unmount: %s\n", esp_err_to_name(err));
        return err == ESP_OK ? 0 : 1;
    }
    if (argc == 2 && strcmp(argv[1], "test") == 0) {
        return sd_selftest();
    }
    if (argc != 1) {
        printf("usage: sd [mount|unmount|test]\n");
        return 1;
    }
    if (!sdcard_mounted()) {
        printf("no uSD card mounted (insert one, then 'sd mount')\n");
        return 1;
    }
    sdcard_info_t info;
    if (sdcard_get_info(&info) == ESP_OK) {
        printf("card '%s': %llu MB total, %llu MB free, mounted at %s\n", info.name,
               (unsigned long long)(info.total_bytes / (1024 * 1024)),
               (unsigned long long)(info.free_bytes / (1024 * 1024)), SDCARD_MOUNT_POINT);
    }
    size_t files = 0;
    uint64_t bytes = 0;
    if (art_cache_stats(&files, &bytes) == ESP_OK) {
        printf("album art cache: %u files, %llu KB (limit %llu MB) in %s\n", (unsigned)files,
               (unsigned long long)(bytes / 1024), (unsigned long long)(ART_CACHE_MAX_BYTES / (1024 * 1024)),
               ART_CACHE_DIR);
    }
    return 0;
}

static int cmd_loglevel(int argc, char **argv)
{
    static const char *names[] = { "none", "error", "warn", "info", "debug", "verbose" };
    if (argc != 3) {
        printf("usage: loglevel <tag|*> <none|error|warn|info|debug|verbose>\n");
        return 1;
    }
    for (int lvl = 0; lvl <= ESP_LOG_VERBOSE; lvl++) {
        if (strcasecmp(argv[2], names[lvl]) == 0) {
            esp_log_level_set(argv[1], (esp_log_level_t)lvl);
            printf("log level for '%s' set to %s\n", argv[1], names[lvl]);
            return 0;
        }
    }
    printf("unknown level\n");
    return 1;
}

static int cmd_reboot(int argc, char **argv)
{
    esp_restart();
    return 0;
}

static void reg(const char *name, const char *help, const char *hint, esp_console_cmd_func_t fn)
{
    const esp_console_cmd_t cmd = { .command = name, .help = help, .hint = hint, .func = fn };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd));
}

esp_err_t desk_console_start(void)
{
    esp_console_repl_t *repl = NULL;
    esp_console_repl_config_t repl_cfg = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    repl_cfg.prompt = "desk> ";
    repl_cfg.max_cmdline_length = 512;
    repl_cfg.task_stack_size = 8192;

    esp_console_dev_usb_serial_jtag_config_t dev_cfg = ESP_CONSOLE_DEV_USB_SERIAL_JTAG_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_console_new_repl_usb_serial_jtag(&dev_cfg, &repl_cfg, &repl));

    esp_console_register_help_command();
    reg("status", "Show device, network, time and settings status", NULL, cmd_status);
    reg("list", "List all settings with values and allowed ranges", NULL, cmd_list);
    reg("get", "Show a setting (or all settings with a prefix)", "[key|prefix]", cmd_get);
    reg("set", "Change and persist a setting", "<key> <value>", cmd_set);
    reg("unset", "Restore a setting's default", "<key>", cmd_unset);
    reg("wifi", "Shortcut: set Wi-Fi credentials", "<ssid> [password]", cmd_wifi);
    reg("sound", "List sounds / select the mail sound", "[id|name]", cmd_sound);
    reg("notify", "Play the configured mail notification", NULL, cmd_notify);
    reg("play", "Play a sound (not saved)", "<id|name> [volume]", cmd_play);
    reg("factory_reset", "Erase all settings and reboot", NULL, cmd_factory_reset);
    reg("weather", "Show weather; refresh | search <text> | pick <n>", "[refresh|search <text>|pick <n>]", cmd_weather);
    reg("mail", "Show Gmail unread list, or check now", "[refresh]", cmd_mail);
    reg("news", "Show news headlines, or force a refetch", "[refresh]", cmd_news);
    reg("netcheck", "DNS + raw NTP query from the device (diagnostics)", "[host]", cmd_netcheck);
    reg("theme", "List themes or switch the look of the UI", "[name]", cmd_theme);
    reg("uitest", "Show the display/touch hardware test screen", NULL, cmd_uitest);
    reg("sd", "uSD card status; mount, unmount or test the art cache", "[mount|unmount|test]", cmd_sd);
    reg("spotify", "Now playing and queue; refresh | playpause | next | prev", "[refresh|playpause|next|prev]", cmd_spotify);
    reg("loglevel", "Change log level of a tag (diagnostics)", "<tag|*> <level>", cmd_loglevel);
    reg("reboot", "Restart the device", NULL, cmd_reboot);

    ESP_ERROR_CHECK(esp_console_start_repl(repl));
    ESP_LOGI(TAG, "Console ready, type 'help'");
    return ESP_OK;
}
