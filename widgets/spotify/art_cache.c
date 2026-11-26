/*
 * Album art cache on the uSD card. Each image is one file in ART_CACHE_DIR, named by a
 * 64-bit FNV-1a hash of its key. The key itself is not stored, so two keys with the same
 * hash would share an image. With 64 bits and a few hundred entries that is negligible.
 *
 * When a store goes over ART_CACHE_MAX_BYTES, the oldest files (by modification time) are
 * removed. FAT timestamps need the clock to be set (SNTP); before that the order is arbitrary.
 */

#include "art_cache.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "art";

#define HASH_HEX_LEN   16
#define FILE_EXT       ".art"
#define NAME_LEN       (HASH_HEX_LEN + sizeof(FILE_EXT))   /* "xxxxxxxxxxxxxxxx.art" + NUL */
#define PATH_LEN       (sizeof(ART_CACHE_DIR) + NAME_LEN + 2)
#define MAX_ENTRIES    2048        /* trimming considers this many files at most */

typedef struct {
    char name[NAME_LEN];
    uint64_t size;
    time_t mtime;
} entry_t;

static uint64_t fnv1a64(const char *s)
{
    uint64_t h = 14695981039346656037ULL;
    for (; *s; s++) {
        h ^= (uint8_t)*s;
        h *= 1099511628211ULL;
    }
    return h;
}

static void entry_name(char *out, const char *key)
{
    snprintf(out, NAME_LEN, "%016llx" FILE_EXT, (unsigned long long)fnv1a64(key));
}

static void entry_path(char *out, const char *name)
{
    snprintf(out, PATH_LEN, ART_CACHE_DIR "/%s", name);
}

static esp_err_t ensure_dir(void)
{
    if (mkdir(ART_CACHE_DIR, 0775) == 0 || errno == EEXIST) {
        return ESP_OK;
    }
    return ESP_FAIL;
}

/* Cache files only: 16 hex digits + ".art". Temporary files and anything else are skipped. */
static bool is_cache_file(const char *name)
{
    return strlen(name) == NAME_LEN - 1 && strcmp(name + HASH_HEX_LEN, FILE_EXT) == 0;
}

/* Lists up to `cap` entries; total covers all files, even those not listed. */
static esp_err_t scan(entry_t *list, size_t cap, size_t *count, uint64_t *total)
{
    *count = 0;
    *total = 0;
    DIR *dir = opendir(ART_CACHE_DIR);
    if (!dir) {
        return ESP_ERR_NOT_FOUND;
    }
    struct dirent *e;
    while ((e = readdir(dir)) != NULL) {
        if (!is_cache_file(e->d_name)) {
            continue;
        }
        char path[PATH_LEN];
        entry_path(path, e->d_name);
        struct stat st;
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
            continue;
        }
        *total += (uint64_t)st.st_size;
        if (*count < cap) {
            snprintf(list[*count].name, NAME_LEN, "%s", e->d_name);
            list[*count].size = (uint64_t)st.st_size;
            list[*count].mtime = st.st_mtime;
            (*count)++;
        }
    }
    closedir(dir);
    return ESP_OK;
}

static int by_age(const void *a, const void *b)
{
    const entry_t *x = a, *y = b;
    return (x->mtime > y->mtime) - (x->mtime < y->mtime);
}

/* Remove the oldest files until the cache fits in max_bytes. Never removes `keep`. */
static void trim(uint64_t max_bytes, const char *keep)
{
    entry_t *list = malloc(MAX_ENTRIES * sizeof(entry_t));
    if (!list) {
        return;
    }
    size_t count;
    uint64_t total;
    if (scan(list, MAX_ENTRIES, &count, &total) == ESP_OK && total > max_bytes) {
        qsort(list, count, sizeof(entry_t), by_age);
        for (size_t i = 0; i < count && total > max_bytes; i++) {
            if (strcmp(list[i].name, keep) == 0) {
                continue;
            }
            char path[PATH_LEN];
            entry_path(path, list[i].name);
            if (unlink(path) == 0) {
                total -= list[i].size;
                ESP_LOGI(TAG, "evicted %s (%llu bytes)", list[i].name, (unsigned long long)list[i].size);
            }
        }
    }
    free(list);
}

esp_err_t art_cache_put(const char *key, const void *data, size_t len)
{
    if (!key || !data || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!sdcard_mounted()) {
        return ESP_ERR_INVALID_STATE;
    }
    ESP_RETURN_ON_ERROR(ensure_dir(), TAG, "cannot create %s", ART_CACHE_DIR);

    char name[NAME_LEN];
    entry_name(name, key);
    char final_path[PATH_LEN], tmp_path[PATH_LEN + 4];
    entry_path(final_path, name);
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", final_path);

    /* Write to a temporary name first, so an interrupted write never leaves a partial image. */
    FILE *f = fopen(tmp_path, "wb");
    if (!f) {
        ESP_LOGE(TAG, "cannot create %s", tmp_path);
        return ESP_FAIL;
    }
    const size_t wrote = fwrite(data, 1, len, f);
    const int closed = fclose(f);
    if (wrote != len || closed != 0 || rename(tmp_path, final_path) != 0) {
        ESP_LOGE(TAG, "write failed for %s (%u of %u bytes)", name, (unsigned)wrote, (unsigned)len);
        unlink(tmp_path);
        return ESP_FAIL;
    }
    trim(ART_CACHE_MAX_BYTES, name);
    return ESP_OK;
}

esp_err_t art_cache_get(const char *key, uint8_t **data, size_t *len)
{
    if (!key || !data || !len) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!sdcard_mounted()) {
        return ESP_ERR_INVALID_STATE;
    }
    char name[NAME_LEN], path[PATH_LEN];
    entry_name(name, key);
    entry_path(path, name);

    FILE *f = fopen(path, "rb");
    if (!f) {
        return ESP_ERR_NOT_FOUND;
    }
    esp_err_t err = ESP_FAIL;
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    rewind(f);
    if (size > 0) {
        uint8_t *buf = heap_caps_malloc((size_t)size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!buf) {
            buf = heap_caps_malloc((size_t)size, MALLOC_CAP_8BIT);
        }
        if (!buf) {
            err = ESP_ERR_NO_MEM;
        } else if (fread(buf, 1, (size_t)size, f) != (size_t)size) {
            free(buf);
        } else {
            *data = buf;
            *len = (size_t)size;
            err = ESP_OK;
        }
    }
    fclose(f);
    return err;
}

esp_err_t art_cache_remove(const char *key)
{
    if (!key) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!sdcard_mounted()) {
        return ESP_ERR_INVALID_STATE;
    }
    char name[NAME_LEN], path[PATH_LEN];
    entry_name(name, key);
    entry_path(path, name);
    return unlink(path) == 0 ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t art_cache_stats(size_t *count, uint64_t *bytes)
{
    if (!count || !bytes) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!sdcard_mounted()) {
        return ESP_ERR_INVALID_STATE;
    }
    entry_t *list = malloc(MAX_ENTRIES * sizeof(entry_t));
    if (!list) {
        return ESP_ERR_NO_MEM;
    }
    size_t listed;
    uint64_t total;
    const esp_err_t err = scan(list, MAX_ENTRIES, &listed, &total);
    free(list);
    if (err == ESP_ERR_NOT_FOUND) {         /* no folder yet: an empty cache */
        *count = 0;
        *bytes = 0;
        return ESP_OK;
    }
    if (err != ESP_OK) {
        return err;
    }
    *count = listed;
    *bytes = total;
    return ESP_OK;
}
