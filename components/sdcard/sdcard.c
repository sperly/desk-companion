/*
 * uSD card on SDMMC slot 0 (4-bit bus), mounted as FAT at SDCARD_MOUNT_POINT.
 *
 * Pins: D0 GPIO39, D1 GPIO40, D2 GPIO41, D3 GPIO42, CLK GPIO43, CMD GPIO44. Slot 0 uses
 * fixed IO MUX pins on the ESP32-P4, so they are not set in code. Checked against the
 * Guition JC-ESP32P4-M3 schematic (SD_DATA0..3, SD_CLK, SD_CMD). The IO voltage comes
 * from on-chip LDO channel 4 (LDO_VO4), as in Waveshare's ESP32-P4-NANO BSP. That part is
 * not verified on this board yet.
 */

#include "sdcard.h"

#include <string.h>

#include "driver/sdmmc_default_configs.h"
#include "driver/sdmmc_host.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"

static const char *TAG = "sdcard";

#define SD_LDO_CHAN        4        /* LDO_VO4 powers the uSD IO */
#define SD_BUS_WIDTH       4
#define SD_ALLOC_UNIT      (16 * 1024)   /* FAT cluster size; cached art is tens of KB */
#define SD_MAX_OPEN_FILES  5

static sdmmc_card_t *s_card;
static sd_pwr_ctrl_handle_t s_pwr;

bool sdcard_mounted(void)
{
    return s_card != NULL;
}

esp_err_t sdcard_mount(void)
{
    if (s_card) {
        return ESP_ERR_INVALID_STATE;
    }

    const sd_pwr_ctrl_ldo_config_t ldo = { .ldo_chan_id = SD_LDO_CHAN };
    ESP_RETURN_ON_ERROR(sd_pwr_ctrl_new_on_chip_ldo(&ldo, &s_pwr), TAG, "uSD power control failed");

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
    host.pwr_ctrl_handle = s_pwr;

    const sdmmc_slot_config_t slot = {
        .cd = SDMMC_SLOT_NO_CD,
        .wp = SDMMC_SLOT_NO_WP,
        .width = SD_BUS_WIDTH,
        .flags = 0,
    };
    const esp_vfs_fat_sdmmc_mount_config_t mount = {
        .format_if_mount_failed = false,      /* never reformat a card by accident */
        .max_files = SD_MAX_OPEN_FILES,
        .allocation_unit_size = SD_ALLOC_UNIT,
    };

    const esp_err_t err = esp_vfs_fat_sdmmc_mount(SDCARD_MOUNT_POINT, &host, &slot, &mount, &s_card);
    if (err != ESP_OK) {
        s_card = NULL;
        sd_pwr_ctrl_del_on_chip_ldo(s_pwr);
        s_pwr = NULL;
        return err;
    }
    ESP_LOGI(TAG, "mounted %s: card '%s', %llu MB", SDCARD_MOUNT_POINT, s_card->cid.name,
             (unsigned long long)((uint64_t)s_card->csd.capacity * s_card->csd.sector_size / (1024 * 1024)));
    return ESP_OK;
}

esp_err_t sdcard_unmount(void)
{
    if (!s_card) {
        return ESP_ERR_INVALID_STATE;
    }
    const esp_err_t err = esp_vfs_fat_sdcard_unmount(SDCARD_MOUNT_POINT, s_card);
    if (err == ESP_OK) {
        s_card = NULL;
        sd_pwr_ctrl_del_on_chip_ldo(s_pwr);
        s_pwr = NULL;
        ESP_LOGI(TAG, "unmounted");
    }
    return err;
}

esp_err_t sdcard_get_info(sdcard_info_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_card) {
        return ESP_ERR_INVALID_STATE;
    }
    memset(out, 0, sizeof(*out));
    snprintf(out->name, sizeof(out->name), "%s", s_card->cid.name);
    return esp_vfs_fat_info(SDCARD_MOUNT_POINT, &out->total_bytes, &out->free_bytes);
}
