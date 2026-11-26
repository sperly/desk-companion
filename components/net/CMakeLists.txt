idf_component_register(
    SRCS "net.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common
    PRIV_REQUIRES
        esp_wifi
        esp_netif
        esp_event
        esp_timer
        esp_hw_support
        lwip
        settings
        espressif__esp_hosted
        espressif__esp_wifi_remote
)
