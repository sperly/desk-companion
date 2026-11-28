# The core: start-up, the UI bridge, the serial console and the DESK.CFG import.
# It names no widget: widgets/<name>/ are components that register themselves.
idf_component_register(
    SRCS "main.c" "core_settings.c" "ui_bridge.c" "ui_test.c" "ui_bench.c" "console.c" "sd_config.c"
    INCLUDE_DIRS "."
    REQUIRES board settings audio net location ui sdcard
    PRIV_REQUIRES lvgl__lvgl console esp_system esp_timer esp_mm esp_driver_ppa espressif__esp_lvgl_adapter lwip log
)
