idf_component_register(
    SRCS "sdcard.c" "art_cache.c"
    INCLUDE_DIRS "include"
    REQUIRES fatfs
    PRIV_REQUIRES esp_driver_sdmmc sdmmc esp_common
)
