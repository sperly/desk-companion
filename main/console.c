/*
 * Serial console: lets the device be configured and tested without a display.
 * Type "help" for the command list. These are the core's commands; every widget
 * built in adds its own (ui_widget_t.console).
 */

#include "console.h"
#include "ui_bench.h"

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

#include "audio.h"
#include "backlight.h"
#include "board.h"
#include "core_settings.h"
#include "location.h"
#include "net.h"
#include "sd_config.h"
#include "sdcard.h"
#include "settings.h"
#include "ui.h"
#include "ui_test.h"

#define VALUE_MAX 420               /* longest setting value plus some slack */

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
    net_cfg_t cfg;
    net_settings(&cfg);
    core_cfg_t core;
    core_settings(&core);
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
    printf("bright  : %u %%\n", core.brightness);
    char screen[80];
    backlight_describe(screen, sizeof(screen));
    printf("screen  : %s\n", screen);
    printf("widgets : %d built in:", ui_widget_n());
    for (int i = 0; i < ui_widget_n(); i++) {
        printf(" %s", ui_widget_at(i)->name);
    }
    printf("\n");
    printf("heap    : %u KB internal free (lowest %u KB, DMA %u KB, largest DMA block %u KB), %u KB PSRAM free\n",
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    return 0;
}

/* Short description of the allowed values of a setting. */
static void describe(const setting_def_t *si, char *out, size_t n)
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

static void print_setting(const setting_def_t *si, bool reveal)
{
    char val[VALUE_MAX];
    if (settings_get_value(si->key, val, sizeof(val), reveal) != ESP_OK) {
        snprintf(val, sizeof(val), "?");
    }
    printf("%-20s = %s\n", si->key, val);
}

static int cmd_list(int argc, char **argv)
{
    for (size_t g = 0; g < settings_group_count(); g++) {
        const settings_group_t *grp = settings_group_at(g);
        printf("%s%s\n", g ? "\n" : "", grp->title);
        for (size_t i = 0; i < grp->count; i++) {
            const setting_def_t *si = &grp->defs[i];
            char val[VALUE_MAX], desc[96];
            settings_get_value(si->key, val, sizeof(val), false);
            describe(si, desc, sizeof(desc));
            printf("  %-20s = %-24s %s [%s]\n", si->key, val, si->help ? si->help : "", desc);
        }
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
        char val[VALUE_MAX];
        settings_get_value(argv[1], val, sizeof(val), true);   /* exact key: show secrets */
        printf("%s\n", val);
        return 0;
    }
    const char *prefix = argc == 2 ? argv[1] : "";
    int shown = 0;
    for (size_t i = 0; i < settings_key_count(); i++) {
        const setting_def_t *si = settings_key_info(i);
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


static int cmd_theme(int argc, char **argv)
{
    core_cfg_t cfg;
    core_settings(&cfg);
    if (argc == 1) {
        for (int i = 0; i < ui_theme_count(); i++) {
            printf("%s %-9s %s\n", i == cfg.theme ? "*" : " ", ui_theme_name(i), ui_theme_description(i));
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

static int cmd_swipe(int argc, char **argv)
{
    const int dir = argc > 1 && strcmp(argv[1], "right") == 0 ? -1 : 1;
    if (!board_has_display() || !board_lvgl_lock(1000)) {
        printf("no display\n");
        return 1;
    }
    ui_swipe(dir);
    board_lvgl_unlock();
    return 0;
}

static int cmd_uibench(int argc, char **argv)
{
    return ui_bench_run();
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

/* Write, read back and remove a file: proves the card works. */
static int sd_selftest(void)
{
    static const char *path = SDCARD_MOUNT_POINT "/DESKTEST.BIN";
    static uint8_t pattern[4096], back[4096];
    for (size_t i = 0; i < sizeof(pattern); i++) {
        pattern[i] = (uint8_t)(i * 31 + 7);
    }
    if (!sdcard_mounted()) {
        printf("no uSD card mounted (insert one, then 'sd mount')\n");
        return 1;
    }
    FILE *f = fopen(path, "wb");
    const bool written = f && fwrite(pattern, 1, sizeof(pattern), f) == sizeof(pattern);
    if (f) {
        fclose(f);
    }
    if (!written) {
        printf("test FAIL: could not write %s (errno %d)\n", path, errno);
        unlink(path);
        return 1;
    }
    f = fopen(path, "rb");
    const bool same = f && fread(back, 1, sizeof(back), f) == sizeof(back) &&
                      memcmp(back, pattern, sizeof(back)) == 0;
    if (f) {
        fclose(f);
    }
    unlink(path);
    if (!same) {
        printf("test FAIL: the data read back differs\n");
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
    if (argc == 2 && strcmp(argv[1], "import") == 0) {
        int applied, failed;
        if (!sdcard_mounted() && sdcard_mount() != ESP_OK) {
            printf("no uSD card found (insert one and try again)\n");
            return 1;
        }
        const esp_err_t err = sd_config_import(&applied, &failed);
        if (err == ESP_ERR_NOT_FOUND) {
            printf("no %s on the card\n", SD_CONFIG_PATH);
        } else if (err != ESP_OK) {
            printf("import: %s\n", esp_err_to_name(err));
        } else {
            printf("imported %d setting(s), %d failed; %s\n", applied, failed,
                   failed ? "file renamed to " SD_CONFIG_ERR_PATH : "file deleted");
        }
        return err == ESP_OK && failed == 0 ? 0 : 1;
    }
    if (argc != 1) {
        printf("usage: sd [mount|unmount|test|import]\n");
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
    return 0;
}

static int cmd_c6ota(int argc, char **argv)
{
    if (argc != 2) {
        printf("usage: c6ota <http(s)://.../file.bin | /sdcard/file.bin>\n");
        return 1;
    }
    if (strncmp(argv[1], SDCARD_MOUNT_POINT "/", strlen(SDCARD_MOUNT_POINT) + 1) == 0 && !sdcard_mounted() &&
        sdcard_mount() != ESP_OK) {
        printf("no uSD card found\n");
        return 1;
    }
    const esp_err_t err = net_cp_update(argv[1]);     /* restarts the device when it works */
    printf("C6 update: %s (the C6 keeps its current firmware)\n", esp_err_to_name(err));
    return 1;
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
    reg("play", "Play a sound (not saved)", "<id|name> [volume]", cmd_play);
    reg("factory_reset", "Erase all settings and reboot", NULL, cmd_factory_reset);
    reg("netcheck", "DNS + raw NTP query from the device (diagnostics)", "[host]", cmd_netcheck);
    reg("theme", "List themes or switch the look of the UI", "[name]", cmd_theme);
    reg("uitest", "Show the display/touch hardware test screen", NULL, cmd_uitest);
    reg("swipe", "Slide to the next page, as a swipe to the left (right: the previous page)", "[left|right]", cmd_swipe);
    reg("uibench", "Time how long the dashboard takes to draw, without a panel (once per boot)", NULL, cmd_uibench);
    reg("sd", "uSD card status; mount, unmount, test (write and read a file), or import DESK.CFG settings", "[mount|unmount|test|import]", cmd_sd);
    location_console();
    ui_widgets_console();           /* each widget built in adds its own commands */
    reg("c6ota", "Update the ESP32-C6's firmware from a URL or a file, then restart", "<url|/sdcard/file.bin>",
        cmd_c6ota);
    reg("loglevel", "Change log level of a tag (diagnostics)", "<tag|*> <level>", cmd_loglevel);
    reg("reboot", "Restart the device", NULL, cmd_reboot);

    ESP_ERROR_CHECK(esp_console_start_repl(repl));
    ESP_LOGI(TAG, "Console ready, type 'help'");
    return ESP_OK;
}
