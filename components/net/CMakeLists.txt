idf_component_register(
    SRCS "net.c" "net_settings.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common settings
    PRIV_REQUIRES
        esp_wifi
        esp_netif
        esp_event
        esp_timer
        esp_hw_support
        lwip
        espressif__esp_hosted
        espressif__esp_wifi_remote
)
