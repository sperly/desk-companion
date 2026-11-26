idf_component_register(
    SRCS "mail.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common
    PRIV_REQUIRES settings webclient net desk_events audio esp_event esp-tls
)
