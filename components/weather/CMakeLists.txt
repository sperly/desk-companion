idf_component_register(
    SRCS "weather.c" "weather_text.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common
    PRIV_REQUIRES settings webclient net desk_events esp_event espressif__cjson
)
