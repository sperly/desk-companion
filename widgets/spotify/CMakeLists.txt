# Spotify widget. Its sources are compiled only when CONFIG_DESK_WIDGET_SPOTIFY is on; switched off,
# the component is empty and nothing of the widget ends up in the firmware. Its managed
# dependencies (idf_component.yml) carry the same condition, so they are not even downloaded.
# (Requirements cannot depend on Kconfig: ESP-IDF collects them before it reads the config.)
set(srcs)
if(CONFIG_DESK_WIDGET_SPOTIFY)
    set(srcs "spotify_card.c" "spotify.c" "art_cache.c" "spotify_settings.c" "spotify_console.c")
endif()

idf_component_register(
    SRCS ${srcs}
    PRIV_REQUIRES ui lvgl__lvgl settings net webclient sdcard console log freertos esp_timer fatfs
    WHOLE_ARCHIVE
)
