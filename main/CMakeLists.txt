# The core: start-up, the UI bridge, the serial console and the DESK.CFG import.
# It names no widget: widgets/<name>/ are components that register themselves.
idf_component_register(
    SRCS "main.c" "core_settings.c" "ui_bridge.c" "ui_test.c" "console.c" "sd_config.c"
    INCLUDE_DIRS "."
    REQUIRES board settings audio net location ui sdcard
    PRIV_REQUIRES lvgl__lvgl console esp_system lwip log
)
