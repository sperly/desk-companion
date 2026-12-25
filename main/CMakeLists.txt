# The core: start-up, the UI bridge, the serial console and the DESK.CFG import.
# It names no widget: widgets/<name>/ are components that register themselves.
idf_component_register(
    SRCS "main.c" "core_settings.c" "backlight.c" "schedule_sheet.c" "ui_bridge.c" "ui_test.c" "ui_bench.c" "ui_bench_prof.c" "console.c" "sd_config.c" "backgrounds.c" "stb_image_impl.c"
    INCLUDE_DIRS "."
    PRIV_INCLUDE_DIRS "../vendor/stb"
    REQUIRES board settings audio net location ui sdcard
    PRIV_REQUIRES lvgl__lvgl console esp_system esp_hw_support espressif__esp_new_jpeg esp_timer esp_mm esp_driver_ppa espressif__esp_lvgl_adapter lwip log espressif__cjson heap
)

# uibench's draw profiler: route LVGL's software draw functions through ui_bench_prof.c.
if(CONFIG_DESK_UIBENCH_PROFILE)
    foreach(fn lv_draw_sw_fill lv_draw_sw_border lv_draw_sw_box_shadow lv_draw_sw_label lv_draw_sw_image
               lv_draw_sw_layer lv_draw_sw_mask_rect lv_draw_sw_arc lv_draw_sw_line lv_draw_sw_triangle
               lv_draw_sw_blend lv_font_get_glyph_bitmap_internal lv_font_get_glyph_dsc_internal)
        target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${fn}")
    endforeach()
endif()
