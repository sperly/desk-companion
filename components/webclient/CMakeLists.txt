idf_component_register(
    SRCS "web.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common
    PRIV_REQUIRES esp_http_client esp-tls mbedtls
)
