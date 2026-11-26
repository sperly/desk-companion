idf_component_register(
    SRCS "main.c" "ui_bridge.c" "ui_test.c" "console.c"
    INCLUDE_DIRS "."
    REQUIRES board settings audio net weather news mail spotify ui desk_events sdcard
    PRIV_REQUIRES lvgl__lvgl console esp_system lwip
)
