# Location: the device's place (name and coordinates), shared by every widget that needs
# one (weather, sun, moon). Owns the location.* settings, the place search (Open-Meteo
# geocoding), the Settings card with its search sheet and the "location" console command.
# preview.c is built only by the simulator.
idf_component_register(
    SRCS "location.c" "location_sheet.c" "location_console.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common
    PRIV_REQUIRES settings net webclient ui lvgl__lvgl console log freertos
    WHOLE_ARCHIVE
)
