/*
 * Simulated uSD card: a FAT disk image mounted with FatFs (the same FAT driver ESP-IDF
 * uses on the device) and exposed at SDCARD_MOUNT_POINT through the sim_vfs.h shim.
 *
 * The image is chosen with sim_sdcard_set_image() (simulator "--sd <file>" or the
 * DESK_SD_IMAGE environment variable). It may be a bare FAT volume (mkfs.fat -C) or a
 * whole-card image with an MBR partition table (dd of a real card). Without an image
 * sdcard_mount() fails like an empty slot, and the album art cache stays off.
 *
 * All FatFs calls are serialised with one mutex, since the Spotify task and the UI
 * thread can touch the card at the same time.
 */
#include "sdcard.h"
#include "sim_sdcard.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* FatFs names its directory type DIR, like <dirent.h> does. Rename it on the way in. */
#define DIR FF_DIR
#include "diskio.h"
#include "ff.h"
#undef DIR
#include <dirent.h>

#include "esp_log.h"

static const char *TAG = "sdcard";

#define SECTOR 512
#define MOUNT_LEN (sizeof(SDCARD_MOUNT_POINT) - 1)

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static char *s_image;           /* path of the disk image, NULL = no card */
static int s_fd = -1;           /* open image while mounted */
static FATFS s_fs;
static bool s_mounted;

void sim_sdcard_set_image(const char *path)
{
    free(s_image);
    s_image = path && *path ? strdup(path) : NULL;
}

const char *sim_sdcard_image(void)
{
    return s_image;
}

/* ------------------------------------------------------------ Disk I/O --- */

DSTATUS disk_initialize(BYTE pdrv)
{
    return disk_status(pdrv);
}

DSTATUS disk_status(BYTE pdrv)
{
    return (pdrv == 0 && s_fd >= 0) ? 0 : STA_NOINIT;
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, DWORD sector, UINT count)
{
    const size_t len = (size_t)count * SECTOR;
    if (pdrv != 0 || s_fd < 0) {
        return RES_NOTRDY;
    }
    return pread(s_fd, buff, len, (off_t)sector * SECTOR) == (ssize_t)len ? RES_OK : RES_ERROR;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, DWORD sector, UINT count)
{
    const size_t len = (size_t)count * SECTOR;
    if (pdrv != 0 || s_fd < 0) {
        return RES_NOTRDY;
    }
    return pwrite(s_fd, buff, len, (off_t)sector * SECTOR) == (ssize_t)len ? RES_OK : RES_ERROR;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
    if (pdrv != 0 || s_fd < 0) {
        return RES_NOTRDY;
    }
    switch (cmd) {
    case CTRL_SYNC:
        return fsync(s_fd) == 0 ? RES_OK : RES_ERROR;
    case GET_SECTOR_COUNT: {
        struct stat st;
        if (fstat(s_fd, &st) != 0) {
            return RES_ERROR;
        }
        *(DWORD *)buff = (DWORD)(st.st_size / SECTOR);
        return RES_OK;
    }
    case GET_SECTOR_SIZE:
        *(WORD *)buff = SECTOR;
        return RES_OK;
    case GET_BLOCK_SIZE:
        *(DWORD *)buff = 1;
        return RES_OK;
    default:
        return RES_PARERR;
    }
}

DWORD get_fattime(void)
{
    const time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    return ((DWORD)(tm.tm_year - 80) << 25) | ((DWORD)(tm.tm_mon + 1) << 21) |
           ((DWORD)tm.tm_mday << 16) | ((DWORD)tm.tm_hour << 11) | ((DWORD)tm.tm_min << 5) |
           ((DWORD)tm.tm_sec >> 1);
}

/* ------------------------------------------------------- sdcard.h API --- */

static const char *fr_name(FRESULT fr)
{
    static const char *const names[] = {
        "ok", "disk error", "internal error", "not ready", "no file", "no path", "invalid name",
        "denied", "exists", "invalid object", "write protected", "invalid drive", "not enabled",
        "no FAT file system", "mkfs aborted", "timeout", "locked", "not enough core",
        "too many open files", "invalid parameter",
    };
    return (unsigned)fr < sizeof(names) / sizeof(names[0]) ? names[fr] : "?";
}

bool sdcard_mounted(void)
{
    return s_mounted;
}

esp_err_t sdcard_mount(void)
{
    pthread_mutex_lock(&s_lock);
    esp_err_t err = ESP_OK;
    if (s_mounted) {
        err = ESP_ERR_INVALID_STATE;
    } else if (!s_image) {
        err = ESP_ERR_NOT_FOUND;     /* empty slot */
    } else if ((s_fd = open(s_image, O_RDWR)) < 0) {
        ESP_LOGE(TAG, "cannot open image %s: %s", s_image, strerror(errno));
        err = ESP_ERR_NOT_FOUND;
    } else {
        const FRESULT fr = f_mount(&s_fs, "", 1);
        if (fr != FR_OK) {
            ESP_LOGE(TAG, "%s: %s (needs a FAT12/16/32 volume or an MBR card image)", s_image,
                     fr_name(fr));
            close(s_fd);
            s_fd = -1;
            err = ESP_FAIL;
        } else {
            s_mounted = true;
            ESP_LOGI(TAG, "mounted %s from image %s (FAT%s, %llu MB)", SDCARD_MOUNT_POINT, s_image,
                     s_fs.fs_type == FS_FAT32 ? "32" : s_fs.fs_type == FS_FAT16 ? "16" : "12",
                     (unsigned long long)((uint64_t)(s_fs.n_fatent - 2) * s_fs.csize * SECTOR >> 20));
        }
    }
    pthread_mutex_unlock(&s_lock);
    return err;
}

esp_err_t sdcard_unmount(void)
{
    pthread_mutex_lock(&s_lock);
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (s_mounted) {
        f_mount(NULL, "", 0);
        fsync(s_fd);
        close(s_fd);
        s_fd = -1;
        s_mounted = false;
        err = ESP_OK;
        ESP_LOGI(TAG, "unmounted");
    }
    pthread_mutex_unlock(&s_lock);
    return err;
}

esp_err_t sdcard_get_info(sdcard_info_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    pthread_mutex_lock(&s_lock);
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (s_mounted) {
        memset(out, 0, sizeof(*out));
        snprintf(out->name, sizeof(out->name), "SIMIMG");
        DWORD free_clust;
        FATFS *fs;
        const uint64_t clust = (uint64_t)s_fs.csize * SECTOR;
        out->total_bytes = (uint64_t)(s_fs.n_fatent - 2) * clust;
        err = f_getfree("", &free_clust, &fs) == FR_OK ? ESP_OK : ESP_FAIL;
        out->free_bytes = err == ESP_OK ? free_clust * clust : 0;
    }
    pthread_mutex_unlock(&s_lock);
    return err;
}

/* ----------------------------------------------------------- VFS shim --- */

/* The FatFs path for a path under the mount point, NULL for any other path. */
static const char *card_path(const char *path)
{
    if (!path || strncmp(path, SDCARD_MOUNT_POINT, MOUNT_LEN) != 0) {
        return NULL;
    }
    if (path[MOUNT_LEN] == '\0') {
        return "/";
    }
    return path[MOUNT_LEN] == '/' ? path + MOUNT_LEN : NULL;
}

/* errno for a FatFs result, as ESP-IDF's vfs_fat does it. */
static int fr_errno(FRESULT fr)
{
    switch (fr) {
    case FR_NO_FILE:
    case FR_NO_PATH:
        return ENOENT;
    case FR_EXIST:
        return EEXIST;
    case FR_DENIED:
        return EACCES;
    case FR_INVALID_NAME:
        return EINVAL;
    case FR_WRITE_PROTECTED:
        return EROFS;
    case FR_NOT_ENOUGH_CORE:
        return ENOMEM;
    case FR_TOO_MANY_OPEN_FILES:
        return ENFILE;
    case FR_NOT_READY:
    case FR_NOT_ENABLED:
    case FR_INVALID_DRIVE:
    case FR_NO_FILESYSTEM:
        return ENODEV;
    default:
        return EIO;
    }
}

/* Run a FatFs call under the lock; 0 on success, else -1 with errno set. */
#define FAT_CALL(expr)                                                       \
    ({                                                                       \
        pthread_mutex_lock(&s_lock);                                         \
        const FRESULT fr_ = s_mounted ? (expr) : FR_NOT_READY;               \
        pthread_mutex_unlock(&s_lock);                                       \
        if (fr_ != FR_OK) {                                                  \
            errno = s_mounted ? fr_errno(fr_) : ENOENT;                      \
        }                                                                    \
        fr_ == FR_OK ? 0 : -1;                                               \
    })

static ssize_t cookie_read(void *c, char *buf, size_t len)
{
    UINT got = 0;
    return FAT_CALL(f_read((FIL *)c, buf, (UINT)len, &got)) == 0 ? (ssize_t)got : -1;
}

static ssize_t cookie_write(void *c, const char *buf, size_t len)
{
    UINT put = 0;
    if (FAT_CALL(f_write((FIL *)c, buf, (UINT)len, &put)) != 0) {
        return -1;
    }
    if (put < len) {
        errno = ENOSPC;          /* volume full */
        return put ? (ssize_t)put : -1;
    }
    return (ssize_t)put;
}

static int cookie_seek(void *c, off64_t *pos, int whence)
{
    FIL *f = c;
    off64_t base = 0;
    if (whence == SEEK_CUR) {
        base = (off64_t)f_tell(f);
    } else if (whence == SEEK_END) {
        base = (off64_t)f_size(f);
    }
    const off64_t target = base + *pos;
    if (target < 0 || target > 0xFFFFFFFFLL) {
        errno = EINVAL;
        return -1;
    }
    if (FAT_CALL(f_lseek(f, (FSIZE_t)target)) != 0) {
        return -1;
    }
    *pos = (off64_t)f_tell(f);
    return 0;
}

static int cookie_close(void *c)
{
    const int r = FAT_CALL(f_close((FIL *)c));
    free(c);
    return r;
}

FILE *sim_fopen(const char *path, const char *mode)
{
    const char *p = card_path(path);
    if (!p) {
        return fopen(path, mode);
    }
    const bool plus = strchr(mode, '+') != NULL;
    BYTE flags;
    switch (mode[0]) {
    case 'r':
        flags = FA_READ | (plus ? FA_WRITE : 0);
        break;
    case 'w':
        flags = FA_WRITE | (strchr(mode, 'x') ? FA_CREATE_NEW : FA_CREATE_ALWAYS) | (plus ? FA_READ : 0);
        break;
    case 'a':
        flags = FA_WRITE | FA_OPEN_APPEND | (plus ? FA_READ : 0);
        break;
    default:
        errno = EINVAL;
        return NULL;
    }
    FIL *f = calloc(1, sizeof(*f));
    if (!f) {
        errno = ENOMEM;
        return NULL;
    }
    if (FAT_CALL(f_open(f, p, flags)) != 0) {
        free(f);
        return NULL;
    }
    const cookie_io_functions_t io = {
        .read = cookie_read, .write = cookie_write, .seek = cookie_seek, .close = cookie_close,
    };
    FILE *fp = fopencookie(f, mode, io);
    if (!fp) {
        FAT_CALL(f_close(f));
        free(f);
    }
    return fp;
}

int sim_stat(const char *path, struct stat *st)
{
    const char *p = card_path(path);
    if (!p) {
        return stat(path, st);
    }
    memset(st, 0, sizeof(*st));
    if (strcmp(p, "/") == 0) {          /* FatFs cannot stat the root directory */
        if (!s_mounted) {
            errno = ENOENT;
            return -1;
        }
        st->st_mode = S_IFDIR | 0777;
        return 0;
    }
    FILINFO fi;
    if (FAT_CALL(f_stat(p, &fi)) != 0) {
        return -1;
    }
    st->st_size = (off_t)fi.fsize;
    st->st_mode = (fi.fattrib & AM_DIR) ? (S_IFDIR | 0777) : (S_IFREG | ((fi.fattrib & AM_RDO) ? 0444 : 0666));
    struct tm tm = {
        .tm_year = (fi.fdate >> 9) + 80, .tm_mon = ((fi.fdate >> 5) & 15) - 1, .tm_mday = fi.fdate & 31,
        .tm_hour = fi.ftime >> 11, .tm_min = (fi.ftime >> 5) & 63, .tm_sec = (fi.ftime & 31) * 2,
        .tm_isdst = -1,
    };
    st->st_mtime = st->st_atime = st->st_ctime = mktime(&tm);
    st->st_blksize = SECTOR;
    st->st_nlink = 1;
    return 0;
}

int sim_unlink(const char *path)
{
    const char *p = card_path(path);
    return p ? FAT_CALL(f_unlink(p)) : unlink(path);
}

int sim_rename(const char *from, const char *to)
{
    const char *a = card_path(from), *b = card_path(to);
    if (!a && !b) {
        return rename(from, to);
    }
    if (!a || !b) {
        errno = EXDEV;          /* between the card and the host */
        return -1;
    }
    return FAT_CALL(f_rename(a, b));   /* like ESP-IDF: fails with EEXIST if `to` exists */
}

int sim_mkdir(const char *path, mode_t mode)
{
    const char *p = card_path(path);
    return p ? FAT_CALL(f_mkdir(p)) : mkdir(path, mode);
}

/* DIR handed out by sim_opendir: either a host DIR or a FatFs directory. */
typedef struct {
    DIR *host;
    FF_DIR ff;
    struct dirent ent;
} sim_dir_t;

DIR *sim_opendir(const char *path)
{
    sim_dir_t *d = calloc(1, sizeof(*d));
    if (!d) {
        errno = ENOMEM;
        return NULL;
    }
    const char *p = card_path(path);
    if (!p) {
        d->host = opendir(path);
        if (!d->host) {
            free(d);
            return NULL;
        }
    } else if (FAT_CALL(f_opendir(&d->ff, p)) != 0) {
        free(d);
        return NULL;
    }
    return (DIR *)d;
}

struct dirent *sim_readdir(DIR *dir)
{
    sim_dir_t *d = (sim_dir_t *)dir;
    if (d->host) {
        return readdir(d->host);
    }
    FILINFO fi;
    if (FAT_CALL(f_readdir(&d->ff, &fi)) != 0 || fi.fname[0] == '\0') {
        return NULL;
    }
    memset(&d->ent, 0, sizeof(d->ent));
    snprintf(d->ent.d_name, sizeof(d->ent.d_name), "%s", fi.fname);
    d->ent.d_type = (fi.fattrib & AM_DIR) ? DT_DIR : DT_REG;
    return &d->ent;
}

int sim_closedir(DIR *dir)
{
    sim_dir_t *d = (sim_dir_t *)dir;
    const int r = d->host ? closedir(d->host) : FAT_CALL(f_closedir(&d->ff));
    free(d);
    return r;
}
