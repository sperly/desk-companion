/*
 * Board support for Guition JC-ESP32P4-M3-DEV + Waveshare 8.8-DSI-TOUCH-A.
 *
 * Panel: 480x1920 MIPI-DSI (OTA7290B), 2 lanes, touch GT9271 (GT911 protocol).
 * The panel is mounted sideways, so the LVGL adapter rotates it to a
 * 1920x480 landscape UI.
 *
 * Init order: the panel's controller at I2C 0x45 powers the panel up first (as in
 * Waveshare's driver), then the touch controller is reset, then the panel gets its
 * DCS commands over DSI and the video stream starts.
 *
 * The panel is brought up here rather than with Waveshare's esp_lcd_ota7290b driver:
 * that driver sends a software reset when there is no reset pin, which leaves the
 * panel dark with the backlight on (it no longer answered the ID read that follows),
 * and it opens I2C itself on fixed pins. The commands and timings are the driver's.
 */

#include "board.h"

#include <string.h>

#include "sdkconfig.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_ldo_regulator.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_commands.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_heap_caps.h"
#include "esp_lv_adapter.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "board";

#define DSI_PHY_LDO_CHAN       3    /* LDO_VO3 feeds VDD_MIPI_DPHY */
#define DSI_PHY_LDO_MV         2500
#define DSI_LANES              2
#define DSI_LANE_MBPS          1300
#define DPI_CLOCK_MHZ          75   /* 60 Hz with the porches below */

/* Registers of the panel's controller at CONFIG_DESK_BACKLIGHT_I2C_ADDR (Waveshare). */
#define PANEL_REG_POWER        0x95 /* written 0x11 then 0x17 to power the panel up */

#define BL_PWM_TIMER           LEDC_TIMER_0
#define BL_PWM_CHANNEL         LEDC_CHANNEL_0
#define BL_PWM_RES             LEDC_TIMER_10_BIT
#define BL_PWM_MAX_DUTY        ((1 << 10) - 1)

static i2c_master_bus_handle_t s_i2c;
static i2c_master_dev_handle_t s_bl_i2c_dev;
static bool s_bl_i2c_present;
static bool s_bl_pwm_ready;
static uint8_t s_brightness;
static lv_display_t *s_disp;

static esp_lv_adapter_rotation_t rotation_from_config(void)
{
    switch (CONFIG_DESK_DISPLAY_ROTATION_DEG) {
    case 90:  return ESP_LV_ADAPTER_ROTATE_90;
    case 180: return ESP_LV_ADAPTER_ROTATE_180;
    case 270: return ESP_LV_ADAPTER_ROTATE_270;
    default:  return ESP_LV_ADAPTER_ROTATE_0;
    }
}

/* ---------------------------------------------------------------- I2C --- */

static esp_err_t i2c_init(void)
{
    const i2c_master_bus_config_t cfg = {
        .i2c_port = I2C_NUM_1,
        .sda_io_num = CONFIG_DESK_I2C_SDA_GPIO,
        .scl_io_num = CONFIG_DESK_I2C_SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&cfg, &s_i2c), TAG, "I2C bus init failed");

    /* Diagnostic scan: handy while the pin mapping is still being verified. */
    ESP_LOGI(TAG, "I2C scan (SDA=%d SCL=%d):", CONFIG_DESK_I2C_SDA_GPIO, CONFIG_DESK_I2C_SCL_GPIO);
    int found = 0;
    for (uint8_t addr = 0x08; addr < 0x78; addr++) {
        if (i2c_master_probe(s_i2c, addr, 20) == ESP_OK) {
            ESP_LOGI(TAG, "  device at 0x%02x", addr);
            found++;
        }
    }
    if (!found) {
        ESP_LOGW(TAG, "  no I2C devices found");
    }
    return ESP_OK;
}

/* ---------------------------------------------------------- Backlight --- */

static esp_err_t backlight_init(void)
{
#if !CONFIG_DESK_BACKLIGHT_PWM
    if (i2c_master_probe(s_i2c, CONFIG_DESK_BACKLIGHT_I2C_ADDR, 50) == ESP_OK) {
        const i2c_device_config_t dev_cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = CONFIG_DESK_BACKLIGHT_I2C_ADDR,
            .scl_speed_hz = 100000,
        };
        ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_i2c, &dev_cfg, &s_bl_i2c_dev), TAG, "BL I2C add failed");
        s_bl_i2c_present = true;
        ESP_LOGI(TAG, "Backlight: I2C controller at 0x%02x", CONFIG_DESK_BACKLIGHT_I2C_ADDR);
    } else {
        ESP_LOGW(TAG, "Backlight: no I2C controller at 0x%02x", CONFIG_DESK_BACKLIGHT_I2C_ADDR);
    }
#endif

#if !CONFIG_DESK_BACKLIGHT_I2C
    if (CONFIG_DESK_BACKLIGHT_PWM_GPIO >= 0) {
        const ledc_timer_config_t timer_cfg = {
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .duty_resolution = BL_PWM_RES,
            .timer_num = BL_PWM_TIMER,
            .freq_hz = CONFIG_DESK_BACKLIGHT_PWM_FREQ_HZ,
            .clk_cfg = LEDC_AUTO_CLK,
        };
        ESP_RETURN_ON_ERROR(ledc_timer_config(&timer_cfg), TAG, "LEDC timer failed");
        const ledc_channel_config_t ch_cfg = {
            .gpio_num = CONFIG_DESK_BACKLIGHT_PWM_GPIO,
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .channel = BL_PWM_CHANNEL,
            .timer_sel = BL_PWM_TIMER,
            .duty = 0,
            .hpoint = 0,
        };
        ESP_RETURN_ON_ERROR(ledc_channel_config(&ch_cfg), TAG, "LEDC channel failed");
        s_bl_pwm_ready = true;
        ESP_LOGI(TAG, "Backlight: PWM on GPIO%d @ %d Hz", CONFIG_DESK_BACKLIGHT_PWM_GPIO,
                 CONFIG_DESK_BACKLIGHT_PWM_FREQ_HZ);
    }
#endif

    if (!s_bl_i2c_present && !s_bl_pwm_ready) {
        ESP_LOGE(TAG, "No backlight control available");
        return ESP_ERR_NOT_FOUND;
    }
    return ESP_OK;
}

esp_err_t board_backlight_set(uint8_t percent)
{
    if (percent > 100) {
        percent = 100;
    }
    esp_err_t ret = ESP_OK;

    if (s_bl_i2c_present) {
        const uint8_t buf[2] = { CONFIG_DESK_BACKLIGHT_I2C_REG, (uint8_t)((percent * 255) / 100) };
        esp_err_t e = i2c_master_transmit(s_bl_i2c_dev, buf, sizeof(buf), 50);
        if (e != ESP_OK) {
            ESP_LOGW(TAG, "Backlight I2C write failed: %s", esp_err_to_name(e));
            ret = e;
        }
    }
    if (s_bl_pwm_ready) {
        const uint32_t duty = ((uint32_t)percent * BL_PWM_MAX_DUTY) / 100;
        ledc_set_duty(LEDC_LOW_SPEED_MODE, BL_PWM_CHANNEL, duty);
        ledc_update_duty(LEDC_LOW_SPEED_MODE, BL_PWM_CHANNEL);
    }
    s_brightness = percent;
    return ret;
}

uint8_t board_backlight_get(void)
{
    return s_brightness;
}

/* Power the panel up through its controller, as Waveshare's driver does, and give it
 * the second the driver waits before talking DSI. The backlight stays off. */
static void panel_power_up(void)
{
    if (!s_bl_i2c_present) {
        ESP_LOGW(TAG, "Panel: no controller at 0x%02x, skipping its power-up", CONFIG_DESK_BACKLIGHT_I2C_ADDR);
        return;
    }
    static const uint8_t seq[][2] = {
        { PANEL_REG_POWER, 0x11 },
        { PANEL_REG_POWER, 0x17 },
        { CONFIG_DESK_BACKLIGHT_I2C_REG, 0x00 },
    };
    for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) {
        const esp_err_t e = i2c_master_transmit(s_bl_i2c_dev, seq[i], 2, 50);
        if (e != ESP_OK) {
            ESP_LOGW(TAG, "Panel power-up: write 0x%02x failed: %s", seq[i][0], esp_err_to_name(e));
        }
    }
    vTaskDelay(pdMS_TO_TICKS(1100));
}

/* -------------------------------------------------------------- Touch --- */

/* The touch controller reports the panel's native portrait coordinates, while LVGL draws
 * the rotated landscape screen (the adapter rotates only the pixels), so turn each point
 * the same way as the picture. */
static void touch_rotate(esp_lcd_touch_handle_t tp, uint16_t *x, uint16_t *y, uint16_t *strength,
                         uint8_t *point_num, uint8_t max_point_num)
{
    for (int i = 0; i < *point_num && i < max_point_num; i++) {
        const uint16_t nx = LV_MIN(x[i], BOARD_PANEL_NATIVE_W - 1);
        const uint16_t ny = LV_MIN(y[i], BOARD_PANEL_NATIVE_H - 1);
        switch (CONFIG_DESK_DISPLAY_ROTATION_DEG) {
        case 90:            /* checked on the panel */
            x[i] = ny;
            y[i] = BOARD_PANEL_NATIVE_W - 1 - nx;
            break;
        case 270:
            x[i] = BOARD_PANEL_NATIVE_H - 1 - ny;
            y[i] = nx;
            break;
        case 180:
            x[i] = BOARD_PANEL_NATIVE_W - 1 - nx;
            y[i] = BOARD_PANEL_NATIVE_H - 1 - ny;
            break;
        default:
            break;
        }
    }
}

static esp_err_t touch_init(esp_lcd_touch_handle_t *out)
{
    uint8_t addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS;
    if (i2c_master_probe(s_i2c, ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS, 50) == ESP_OK) {
        addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS;
    } else if (i2c_master_probe(s_i2c, ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP, 50) == ESP_OK) {
        addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP;
    } else {
        ESP_LOGW(TAG, "Touch: no response on 0x5D/0x14 before reset, assuming 0x5D");
    }
    ESP_LOGI(TAG, "Touch: GT9xx at 0x%02x (RST=%d INT=%d)", addr, CONFIG_DESK_TOUCH_RST_GPIO,
             CONFIG_DESK_TOUCH_INT_GPIO);

    esp_lcd_panel_io_i2c_config_t io_cfg = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
    io_cfg.dev_addr = addr;
    io_cfg.scl_speed_hz = CONFIG_DESK_I2C_FREQ_HZ;
    esp_lcd_panel_io_handle_t io = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(s_i2c, &io_cfg, &io), TAG, "Touch IO failed");

    /* Passed to the driver so it selects the I2C address during reset. */
    static esp_lcd_touch_io_gt911_config_t gt_cfg;
    gt_cfg.dev_addr = addr;

    const esp_lcd_touch_config_t cfg = {
        .x_max = BOARD_PANEL_NATIVE_W,
        .y_max = BOARD_PANEL_NATIVE_H,
        .rst_gpio_num = CONFIG_DESK_TOUCH_RST_GPIO,
        .int_gpio_num = CONFIG_DESK_TOUCH_INT_GPIO,
        .levels = { .reset = 0, .interrupt = 0 },
        .flags = { .swap_xy = 0, .mirror_x = 0, .mirror_y = 0 },
        .process_coordinates = touch_rotate,
        .driver_data = &gt_cfg,
    };
    return esp_lcd_touch_new_i2c_gt911(io, &cfg, out);
}

/* ------------------------------------------------------------ Display --- */

static esp_err_t display_init(esp_lv_adapter_rotation_t rotation, esp_lcd_panel_handle_t *out_panel,
                              esp_lcd_panel_io_handle_t *out_io)
{
    /* Power the MIPI DSI PHY. */
    static esp_ldo_channel_handle_t phy_ldo;
    const esp_ldo_channel_config_t ldo_cfg = {
        .chan_id = DSI_PHY_LDO_CHAN,
        .voltage_mv = DSI_PHY_LDO_MV,
    };
    ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&ldo_cfg, &phy_ldo), TAG, "DSI PHY LDO failed");

#if CONFIG_DESK_LCD_RST_GPIO >= 0
    /* Hardware reset, if wired. Never a DCS software reset: it leaves this panel dark. */
    const gpio_config_t rst_cfg = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << CONFIG_DESK_LCD_RST_GPIO,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&rst_cfg), TAG, "LCD reset GPIO failed");
    gpio_set_level(CONFIG_DESK_LCD_RST_GPIO, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(CONFIG_DESK_LCD_RST_GPIO, 1);
    vTaskDelay(pdMS_TO_TICKS(120));
#endif

    esp_lcd_dsi_bus_handle_t dsi_bus = NULL;
    const esp_lcd_dsi_bus_config_t bus_cfg = {
        .bus_id = 0,
        .num_data_lanes = DSI_LANES,
        .lane_bit_rate_mbps = DSI_LANE_MBPS,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_dsi_bus(&bus_cfg, &dsi_bus), TAG, "DSI bus failed");

    esp_lcd_panel_io_handle_t io = NULL;
    const esp_lcd_dbi_io_config_t dbi_cfg = {
        .virtual_channel = 0,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_dbi(dsi_bus, &dbi_cfg, &io), TAG, "DBI IO failed");

    /* Frame buffer count depends on the tearing mode and rotation. */
    const uint8_t num_fbs = esp_lv_adapter_get_required_frame_buffer_count(
                                ESP_LV_ADAPTER_TEAR_AVOID_MODE_DEFAULT_MIPI_DSI, rotation);

    const esp_lcd_dpi_panel_config_t dpi_cfg = {
        .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT,
        .dpi_clock_freq_mhz = DPI_CLOCK_MHZ,
        .virtual_channel = 0,
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .num_fbs = num_fbs,
        .video_timing = {
            .h_size = BOARD_PANEL_NATIVE_W,
            .v_size = BOARD_PANEL_NATIVE_H,
            .hsync_back_porch = 50,
            .hsync_pulse_width = 50,
            .hsync_front_porch = 50,
            .vsync_back_porch = 20,
            .vsync_pulse_width = 20,
            .vsync_front_porch = 20,
        },
    };
    esp_lcd_panel_handle_t panel = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_dpi(dsi_bus, &dpi_cfg, &panel), TAG, "DPI panel failed");
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_enable_dma2d(panel), TAG, "DPI DMA2D failed");

    /* The panel's start-up commands (Waveshare's), then the video stream. */
    static const struct {
        uint8_t cmd, param;
        uint16_t delay_ms;
    } init_cmds[] = {
        { LCD_CMD_MADCTL, 0x00, 0 },    /* RGB order, no mirroring */
        { LCD_CMD_SLPOUT, 0x00, 120 },
        { LCD_CMD_DISPON, 0x00, 20 },
    };
    for (size_t i = 0; i < sizeof(init_cmds) / sizeof(init_cmds[0]); i++) {
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, init_cmds[i].cmd, &init_cmds[i].param, 1), TAG,
                            "panel command 0x%02x failed", init_cmds[i].cmd);
        vTaskDelay(pdMS_TO_TICKS(init_cmds[i].delay_ms));
    }
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "DPI start failed");

    ESP_LOGI(TAG, "Display: %dx%d native, %d frame buffers, rotation %d", BOARD_PANEL_NATIVE_W,
             BOARD_PANEL_NATIVE_H, num_fbs, CONFIG_DESK_DISPLAY_ROTATION_DEG);
    *out_panel = panel;
    *out_io = io;
    return ESP_OK;
}

/* -------------------------------------------------------------- Public --- */

/* Bring up touch + panel + LVGL. Any failure leaves s_disp NULL. */
static esp_err_t display_stack_init(void)
{
    const esp_lv_adapter_rotation_t rotation = rotation_from_config();

    /* What internal RAM is left for the display stack (the draw buffer is in PSRAM). */
    ESP_LOGI(TAG, "Internal RAM before the display: %u KB free, largest block %u KB",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));

    ESP_RETURN_ON_ERROR(backlight_init(), TAG, "backlight");
    board_backlight_set(0);
    panel_power_up();

    /* Touch before the panel's DSI start: its reset line may be shared with the panel. */
    esp_lcd_touch_handle_t touch = NULL;
    esp_err_t touch_err = touch_init(&touch);
    if (touch_err != ESP_OK) {
        ESP_LOGE(TAG, "Touch init failed (%s), continuing without touch", esp_err_to_name(touch_err));
        touch = NULL;
    }

    esp_lcd_panel_handle_t panel = NULL;
    esp_lcd_panel_io_handle_t io = NULL;
    ESP_RETURN_ON_ERROR(display_init(rotation, &panel, &io), TAG, "display");

    esp_lv_adapter_config_t adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    adapter_cfg.task_stack_size = 20 * 1024;     /* TrueType glyph rendering and flex layout need more than the 8 KB default */
    ESP_RETURN_ON_ERROR(esp_lv_adapter_init(&adapter_cfg), TAG, "adapter init failed");

    esp_lv_adapter_display_config_t disp_cfg = ESP_LV_ADAPTER_DISPLAY_MIPI_DEFAULT_CONFIG(
            panel, io, BOARD_PANEL_NATIVE_W, BOARD_PANEL_NATIVE_H, rotation);
    /* Draw buffer in PSRAM, 160 rows of 1920 px (600 KB): internal RAM is needed by Wi-Fi
     * and the LVGL draw thread, and uibench measured taller strips faster: each strip is
     * rotated by the PPA in one go, and text crossing strips is laid out fewer times
     * (full repaint 81 ms with 50 rows, 72 ms with 160; more rows gain nothing). The
     * flush rotates with PPA on its own. enable_ppa_accel (PPA fills and blends) stays
     * off: uibench measured it 1-5 ms slower, since this UI is mostly text, shadows
     * and gradients. */
    disp_cfg.profile.use_psram = true;
    disp_cfg.profile.buffer_height = 160;
    lv_display_t *disp = esp_lv_adapter_register_display(&disp_cfg);
    ESP_RETURN_ON_FALSE(disp, ESP_FAIL, TAG, "register display failed");

    if (touch) {
        esp_lv_adapter_touch_config_t touch_cfg = ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(disp, touch);
        if (!esp_lv_adapter_register_touch(&touch_cfg)) {
            ESP_LOGE(TAG, "register touch failed, continuing without touch");
        }
    }

    ESP_RETURN_ON_ERROR(esp_lv_adapter_start(), TAG, "adapter start failed");
    s_disp = disp;
    ESP_LOGI(TAG, "Display ready, logical resolution %dx%d", (int)lv_display_get_horizontal_resolution(disp),
             (int)lv_display_get_vertical_resolution(disp));
    return ESP_OK;
}

esp_err_t board_init(void)
{
    /* The I2C bus is shared with the audio codec, so it is mandatory. */
    ESP_RETURN_ON_ERROR(i2c_init(), TAG, "");

#if CONFIG_DESK_DISPLAY_ENABLE
    esp_err_t err = display_stack_init();
    if (err != ESP_OK) {
        /* Headless operation: keep running without a UI. */
        ESP_LOGW(TAG, "Display not available (%s): running headless", esp_err_to_name(err));
        s_disp = NULL;
    }
#else
    ESP_LOGW(TAG, "Display disabled in config: running headless");
#endif
    return ESP_OK;
}

bool board_has_display(void)
{
    return s_disp != NULL;
}

i2c_master_bus_handle_t board_i2c_bus(void)
{
    return s_i2c;
}

lv_display_t *board_display(void)
{
    return s_disp;
}

bool board_lvgl_lock(int timeout_ms)
{
    if (!s_disp) {
        return false;
    }
    return esp_lv_adapter_lock(timeout_ms) == ESP_OK;
}

void board_lvgl_unlock(void)
{
    if (!s_disp) {
        return;
    }
    esp_lv_adapter_unlock();
}
