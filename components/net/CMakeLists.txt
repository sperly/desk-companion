# Network: Wi-Fi through the C6, NTP and the timezone, the wifi.* and time.* settings,
# and their Settings cards (Wi-Fi, Time). WHOLE_ARCHIVE keeps the cards, which register
# themselves and are referred to by nothing.
idf_component_register(
    SRCS "net.c" "net_settings.c" "net_zones.c" "net_wifi_sheet.c" "net_time_sheet.c" "net_cp_ota.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common settings
    PRIV_REQUIRES
        ui
        lvgl__lvgl
        freertos
        esp_wifi
        esp_netif
        esp_event
        esp_timer
        esp_hw_support
        lwip
        espressif__esp_hosted
        espressif__esp_wifi_remote
        esp_http_client
        mbedtls
        bootloader_support
        esp_app_format
    WHOLE_ARCHIVE
)
