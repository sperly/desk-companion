idf_component_register(
    SRCS "spotify.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common
    PRIV_REQUIRES settings webclient net desk_events esp_event esp_timer sdcard
                  espressif__cjson espressif__esp_new_jpeg
)
