/*
 * ESP-IDF services on the PC: logging, error names, heap, timers, random,
 * the event loop (synchronous dispatch) and NVS (a text file in the working directory).
 */
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "esp_console.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"

/* ---------------------------------------------------------------- Logging -- */

static pthread_mutex_t s_log_lock = PTHREAD_MUTEX_INITIALIZER;

void sim_log(char level, const char *tag, const char *fmt, ...)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    const long ms = ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    pthread_mutex_lock(&s_log_lock);
    printf("%c (%ld) %s: ", level, ms, tag ? tag : "");
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    fflush(stdout);
    pthread_mutex_unlock(&s_log_lock);
}

void esp_log_level_set(const char *tag, esp_log_level_t level)
{
    (void)tag; (void)level;
}

const char *esp_err_to_name(esp_err_t code)
{
    switch (code) {
    case ESP_OK:                    return "ESP_OK";
    case ESP_FAIL:                  return "ESP_FAIL";
    case ESP_ERR_NO_MEM:            return "ESP_ERR_NO_MEM";
    case ESP_ERR_INVALID_ARG:       return "ESP_ERR_INVALID_ARG";
    case ESP_ERR_INVALID_STATE:     return "ESP_ERR_INVALID_STATE";
    case ESP_ERR_INVALID_SIZE:      return "ESP_ERR_INVALID_SIZE";
    case ESP_ERR_NOT_FOUND:         return "ESP_ERR_NOT_FOUND";
    case ESP_ERR_NOT_SUPPORTED:     return "ESP_ERR_NOT_SUPPORTED";
    case ESP_ERR_TIMEOUT:           return "ESP_ERR_TIMEOUT";
    case ESP_ERR_INVALID_RESPONSE:  return "ESP_ERR_INVALID_RESPONSE";
    case ESP_ERR_INVALID_CRC:       return "ESP_ERR_INVALID_CRC";
    case ESP_ERR_NVS_NOT_FOUND:     return "ESP_ERR_NVS_NOT_FOUND";
    case ESP_ERR_NVS_INVALID_LENGTH: return "ESP_ERR_NVS_INVALID_LENGTH";
    default:                        return "ESP_ERR_UNKNOWN";
    }
}

/* ------------------------------------------------------------- Heap, time -- */

void *heap_caps_malloc(size_t size, uint32_t caps)
{
    (void)caps;
    return malloc(size);
}

void *heap_caps_calloc(size_t n, size_t size, uint32_t caps)
{
    (void)caps;
    return calloc(n, size);
}

void *heap_caps_aligned_calloc(size_t alignment, size_t n, size_t size, uint32_t caps)
{
    (void)caps;
    void *p = NULL;
    if (posix_memalign(&p, alignment, n * size) != 0) {
        return NULL;
    }
    memset(p, 0, n * size);
    return p;
}

void *heap_caps_realloc(void *ptr, size_t size, uint32_t caps)
{
    (void)caps;
    return realloc(ptr, size);
}

size_t heap_caps_get_free_size(uint32_t caps)
{
    (void)caps;
    return (size_t)64 * 1024 * 1024;
}

int64_t esp_timer_get_time(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

uint32_t esp_random(void)
{
    static int seeded;
    if (!seeded) {
        srandom((unsigned)time(NULL) ^ (unsigned)getpid());
        seeded = 1;
    }
    return ((uint32_t)random() << 16) ^ (uint32_t)random();
}

/* ----------------------------------------------------------- Event loop -- */

#define MAX_HANDLERS 32

typedef struct {
    esp_event_base_t base;
    int32_t id;
    esp_event_handler_t fn;
    void *arg;
} handler_t;

static handler_t s_handlers[MAX_HANDLERS];
static int s_handler_count;
static pthread_mutex_t s_event_lock = PTHREAD_MUTEX_INITIALIZER;

esp_err_t esp_event_handler_register(esp_event_base_t base, int32_t id, esp_event_handler_t fn, void *arg)
{
    pthread_mutex_lock(&s_event_lock);
    esp_err_t err = ESP_OK;
    if (s_handler_count >= MAX_HANDLERS) {
        err = ESP_ERR_NO_MEM;
    } else {
        s_handlers[s_handler_count++] = (handler_t){ base, id, fn, arg };
    }
    pthread_mutex_unlock(&s_event_lock);
    return err;
}

esp_err_t esp_event_post(esp_event_base_t base, int32_t id, void *data, size_t data_size, TickType_t ticks)
{
    (void)data_size; (void)ticks;
    /* Copy the matching handlers first, so a handler may register or post without deadlocking. */
    handler_t call[MAX_HANDLERS];
    int n = 0;
    pthread_mutex_lock(&s_event_lock);
    for (int i = 0; i < s_handler_count; i++) {
        if (strcmp(s_handlers[i].base, base) == 0 && (s_handlers[i].id == ESP_EVENT_ANY_ID || s_handlers[i].id == id)) {
            call[n++] = s_handlers[i];
        }
    }
    pthread_mutex_unlock(&s_event_lock);
    for (int i = 0; i < n; i++) {
        call[i].fn(call[i].arg, base, id, data);
    }
    return ESP_OK;
}

/* ------------------------------------------------------------------- NVS -- */

#define NVS_FILE       "sim_nvs.txt"     /* default; sim_nvs_set_file() changes it */
#define NVS_MAX_ITEMS  256
#define NVS_MAX_DATA   256
#define NVS_MAX_OPEN   8

/* type: 's' string (with NUL), '1' u8, '2' u16, '4' i32 */
typedef struct {
    char ns[16];
    char key[16];
    char type;
    uint16_t len;
    uint8_t data[NVS_MAX_DATA];
} nvs_item_t;

static nvs_item_t s_items[NVS_MAX_ITEMS];
static int s_item_count;
static bool s_nvs_loaded;
static pthread_mutex_t s_nvs_lock = PTHREAD_MUTEX_INITIALIZER;

typedef struct {
    bool used;
    bool readonly;
    char ns[16];
} open_t;

static open_t s_open[NVS_MAX_OPEN];
static const char *s_nvs_file = NVS_FILE;

/* Where NVS is kept. NULL: in memory only (the screenshot mode must not touch real settings). */
void sim_nvs_set_file(const char *path)
{
    s_nvs_file = path;
}

static void nvs_load_file(void)
{
    if (s_nvs_loaded) {
        return;
    }
    s_nvs_loaded = true;
    FILE *f = s_nvs_file ? fopen(s_nvs_file, "r") : NULL;
    if (!f) {
        return;
    }
    char line[1024];
    while (fgets(line, sizeof(line), f) && s_item_count < NVS_MAX_ITEMS) {
        nvs_item_t it = { 0 };
        char hex[NVS_MAX_DATA * 2 + 1] = { 0 };
        if (sscanf(line, "%15s %15s %c %511s", it.ns, it.key, &it.type, hex) != 4) {
            continue;
        }
        size_t n = strlen(hex) / 2;
        if (n > NVS_MAX_DATA) {
            continue;
        }
        for (size_t i = 0; i < n; i++) {
            unsigned v;
            sscanf(hex + 2 * i, "%2x", &v);
            it.data[i] = (uint8_t)v;
        }
        it.len = (uint16_t)n;
        s_items[s_item_count++] = it;
    }
    fclose(f);
}

static void nvs_save_file(void)
{
    FILE *f = s_nvs_file ? fopen(s_nvs_file, "w") : NULL;
    if (!f) {
        return;
    }
    for (int i = 0; i < s_item_count; i++) {
        fprintf(f, "%s %s %c ", s_items[i].ns, s_items[i].key, s_items[i].type);
        for (int k = 0; k < s_items[i].len; k++) {
            fprintf(f, "%02x", s_items[i].data[k]);
        }
        fprintf(f, "\n");
    }
    fclose(f);
}

static int find_item(const char *ns, const char *key)
{
    for (int i = 0; i < s_item_count; i++) {
        if (strcmp(s_items[i].ns, ns) == 0 && strcmp(s_items[i].key, key) == 0) {
            return i;
        }
    }
    return -1;
}

static open_t *handle_of(nvs_handle_t h)
{
    return (h >= 1 && h <= NVS_MAX_OPEN && s_open[h - 1].used) ? &s_open[h - 1] : NULL;
}

esp_err_t nvs_flash_init(void)
{
    pthread_mutex_lock(&s_nvs_lock);
    nvs_load_file();
    pthread_mutex_unlock(&s_nvs_lock);
    return ESP_OK;
}

esp_err_t nvs_flash_erase(void)
{
    pthread_mutex_lock(&s_nvs_lock);
    s_item_count = 0;
    s_nvs_loaded = true;
    nvs_save_file();
    pthread_mutex_unlock(&s_nvs_lock);
    return ESP_OK;
}

esp_err_t nvs_open(const char *name, nvs_open_mode_t mode, nvs_handle_t *out)
{
    pthread_mutex_lock(&s_nvs_lock);
    nvs_load_file();
    esp_err_t err = ESP_ERR_NO_MEM;
    for (int i = 0; i < NVS_MAX_OPEN; i++) {
        if (!s_open[i].used) {
            s_open[i].used = true;
            s_open[i].readonly = mode == NVS_READONLY;
            snprintf(s_open[i].ns, sizeof(s_open[i].ns), "%s", name);
            *out = (nvs_handle_t)(i + 1);
            err = ESP_OK;
            break;
        }
    }
    pthread_mutex_unlock(&s_nvs_lock);
    return err;
}

void nvs_close(nvs_handle_t h)
{
    pthread_mutex_lock(&s_nvs_lock);
    if (handle_of(h)) {
        handle_of(h)->used = false;
    }
    pthread_mutex_unlock(&s_nvs_lock);
}

esp_err_t nvs_commit(nvs_handle_t h)
{
    pthread_mutex_lock(&s_nvs_lock);
    esp_err_t err = handle_of(h) ? ESP_OK : ESP_ERR_INVALID_ARG;
    if (err == ESP_OK) {
        nvs_save_file();
    }
    pthread_mutex_unlock(&s_nvs_lock);
    return err;
}

/* Store one item (replacing an existing one). Caller holds the lock. */
static esp_err_t put(nvs_handle_t h, const char *key, char type, const void *data, size_t len)
{
    open_t *o = handle_of(h);
    if (!o || o->readonly || len > NVS_MAX_DATA) {
        return ESP_ERR_INVALID_ARG;
    }
    int i = find_item(o->ns, key);
    if (i < 0) {
        if (s_item_count >= NVS_MAX_ITEMS) {
            return ESP_ERR_NO_MEM;
        }
        i = s_item_count++;
        memset(&s_items[i], 0, sizeof(s_items[i]));
        snprintf(s_items[i].ns, sizeof(s_items[i].ns), "%s", o->ns);
        snprintf(s_items[i].key, sizeof(s_items[i].key), "%s", key);
    }
    s_items[i].type = type;
    s_items[i].len = (uint16_t)len;
    memcpy(s_items[i].data, data, len);
    return ESP_OK;
}

/* Fetch one item of the given type. Caller holds the lock. */
static esp_err_t get(nvs_handle_t h, const char *key, char type, void *out, size_t out_len)
{
    open_t *o = handle_of(h);
    if (!o) {
        return ESP_ERR_INVALID_ARG;
    }
    const int i = find_item(o->ns, key);
    if (i < 0 || s_items[i].type != type) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    if (out_len < s_items[i].len) {
        return ESP_ERR_NVS_INVALID_LENGTH;
    }
    memcpy(out, s_items[i].data, s_items[i].len);
    return ESP_OK;
}

esp_err_t nvs_get_str(nvs_handle_t h, const char *key, char *out, size_t *length)
{
    pthread_mutex_lock(&s_nvs_lock);
    esp_err_t err;
    int i = handle_of(h) ? find_item(handle_of(h)->ns, key) : -1;
    if (i < 0 || s_items[i].type != 's') {
        err = ESP_ERR_NVS_NOT_FOUND;
    } else if (!out) {
        *length = s_items[i].len;
        err = ESP_OK;
    } else if (*length < s_items[i].len) {
        err = ESP_ERR_NVS_INVALID_LENGTH;
    } else {
        memcpy(out, s_items[i].data, s_items[i].len);
        *length = s_items[i].len;
        err = ESP_OK;
    }
    pthread_mutex_unlock(&s_nvs_lock);
    return err;
}

esp_err_t nvs_set_str(nvs_handle_t h, const char *key, const char *value)
{
    pthread_mutex_lock(&s_nvs_lock);
    esp_err_t err = put(h, key, 's', value, strlen(value) + 1);
    pthread_mutex_unlock(&s_nvs_lock);
    return err;
}

esp_err_t nvs_get_u8(nvs_handle_t h, const char *key, uint8_t *out)
{
    pthread_mutex_lock(&s_nvs_lock);
    esp_err_t err = get(h, key, '1', out, 1);
    pthread_mutex_unlock(&s_nvs_lock);
    return err;
}

esp_err_t nvs_get_u16(nvs_handle_t h, const char *key, uint16_t *out)
{
    pthread_mutex_lock(&s_nvs_lock);
    esp_err_t err = get(h, key, '2', out, 2);
    pthread_mutex_unlock(&s_nvs_lock);
    return err;
}

esp_err_t nvs_get_i32(nvs_handle_t h, const char *key, int32_t *out)
{
    pthread_mutex_lock(&s_nvs_lock);
    esp_err_t err = get(h, key, '4', out, 4);
    pthread_mutex_unlock(&s_nvs_lock);
    return err;
}

esp_err_t nvs_set_u8(nvs_handle_t h, const char *key, uint8_t value)
{
    pthread_mutex_lock(&s_nvs_lock);
    esp_err_t err = put(h, key, '1', &value, 1);
    pthread_mutex_unlock(&s_nvs_lock);
    return err;
}

esp_err_t nvs_set_u16(nvs_handle_t h, const char *key, uint16_t value)
{
    pthread_mutex_lock(&s_nvs_lock);
    esp_err_t err = put(h, key, '2', &value, 2);
    pthread_mutex_unlock(&s_nvs_lock);
    return err;
}

esp_err_t nvs_set_i32(nvs_handle_t h, const char *key, int32_t value)
{
    pthread_mutex_lock(&s_nvs_lock);
    esp_err_t err = put(h, key, '4', &value, 4);
    pthread_mutex_unlock(&s_nvs_lock);
    return err;
}

esp_err_t nvs_erase_key(nvs_handle_t h, const char *key)
{
    pthread_mutex_lock(&s_nvs_lock);
    esp_err_t err = ESP_ERR_NVS_NOT_FOUND;
    open_t *o = handle_of(h);
    int i = o ? find_item(o->ns, key) : -1;
    if (i >= 0) {
        s_items[i] = s_items[--s_item_count];
        err = ESP_OK;
    }
    pthread_mutex_unlock(&s_nvs_lock);
    return err;
}

esp_err_t nvs_erase_all(nvs_handle_t h)
{
    pthread_mutex_lock(&s_nvs_lock);
    open_t *o = handle_of(h);
    if (o) {
        for (int i = 0; i < s_item_count;) {
            if (strcmp(s_items[i].ns, o->ns) == 0) {
                s_items[i] = s_items[--s_item_count];
            } else {
                i++;
            }
        }
    }
    pthread_mutex_unlock(&s_nvs_lock);
    return o ? ESP_OK : ESP_ERR_INVALID_ARG;
}

/* ---------------------------------------------------------------- Console -- */

/* The simulator has no serial console: commands are accepted and never run. */
esp_err_t esp_console_cmd_register(const esp_console_cmd_t *cmd)
{
    (void)cmd;
    return ESP_OK;
}
