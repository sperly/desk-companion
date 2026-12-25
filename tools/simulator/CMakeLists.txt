# PC simulator: the real UI and data modules running in an SDL window. Part of the host build
# (top-level CMakeLists.txt):
#
#   cmake --build build --target simulator   build build/simulator
#   cmake --build build --target run         build and start it (needs a desktop session)
#   cmake --build build --target run-sd      the same, with the SD card image (target sdimage,
#                                            DESK_SD_IMAGE) as the uSD card
#   cmake --build build --target shots       render every screen of every theme to shots/
#                                            (offscreen, mock data; needs ImageMagick)
#   THEME=<name> cmake --build build --target shots            one theme only
#   SIM_SHOTS_RGB565=160 cmake --build build --target shots    the same drawn as on the device:
#                                                              RGB565 in strips of 160 rows
#
# The simulator runs in this folder and keeps its settings in sim_nvs.txt here. The card image
# is a raw FAT volume or a whole-card dump (dd of a real card works too). Edit it with mtools
# while the simulator is not running, e.g.  mcopy -i build/sd.img DESK.CFG ::
#
# Needs: a C compiler, python3, pkg-config, SDL2, libcurl, libcjson, OpenSSL, libjpeg
# (sdimage: dosfstools). The window shows the device layout (1920 x 480). Weather, news and
# mail use the internet, so mail needs the Gmail address and app password set in settings.

find_package(PkgConfig)
if(PKG_CONFIG_FOUND)
    pkg_check_modules(SIM_DEPS IMPORTED_TARGET sdl2 libcurl libcjson openssl libjpeg)
endif()
if(NOT SIM_DEPS_FOUND)
    message(WARNING "Simulator: left out, pkg-config cannot find all of sdl2 libcurl libcjson openssl libjpeg")
    return()
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(Threads REQUIRED)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)

set(root ${PROJECT_SOURCE_DIR})
set(comp ${root}/components)
set(lvgl ${root}/vendor/lvgl)
set(fatfs ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fatfs)
set(gen ${CMAKE_CURRENT_BINARY_DIR}/include)
file(MAKE_DIRECTORY ${gen})

# sdkconfig overrides sdkconfig.defaults, as in idf.py. Either may be missing; the globs make
# CMake configure again when one appears.
file(GLOB sdkconfigs CONFIGURE_DEPENDS ${root}/sdkconfig.defaults)
file(GLOB sdkconfig CONFIGURE_DEPENDS ${root}/sdkconfig)
list(APPEND sdkconfigs ${sdkconfig})
file(GLOB kconfigs CONFIGURE_DEPENDS ${comp}/*/Kconfig ${root}/widgets/*/Kconfig ${root}/main/Kconfig.projbuild)

# Widgets: the ones switched on in the sdkconfig files (CONFIG_DESK_WIDGET_*), as in the
# firmware, minus those marked DEVICE_ONLY. Every .c file of the folder is built, including
# its preview.c (mock data for the shots), which the firmware leaves out.
execute_process(
    COMMAND ${Python3_EXECUTABLE} ${root}/widgets/enabled.py --sim ${sdkconfigs}
    OUTPUT_VARIABLE widgets OUTPUT_STRIP_TRAILING_WHITESPACE
    COMMAND_ERROR_IS_FATAL ANY
)
separate_arguments(widgets UNIX_COMMAND "${widgets}")
file(GLOB device_only CONFIGURE_DEPENDS ${root}/widgets/*/DEVICE_ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${sdkconfigs} ${kconfigs} ${root}/widgets/enabled.py)
message(STATUS "Simulator widgets: ${widgets}")

set(widget_src "")
foreach(widget IN LISTS widgets)
    file(GLOB src CONFIGURE_DEPENDS ${root}/widgets/${widget}/*.c)
    list(APPEND widget_src ${src})
endforeach()
file(GLOB shim_src CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.c)
file(GLOB core_src CONFIGURE_DEPENDS ${comp}/location/*.c ${comp}/ui/*.c)
list(APPEND core_src
    ${comp}/settings/settings.c ${comp}/net/net_settings.c ${comp}/net/net_zones.c
    ${comp}/net/net_wifi_sheet.c ${comp}/net/net_time_sheet.c ${comp}/net/preview.c ${comp}/audio/sounds.c
    ${root}/main/ui_bridge.c ${root}/main/core_settings.c ${root}/main/schedule_sheet.c ${root}/main/sd_config.c
    ${root}/main/backgrounds.c ${root}/main/stb_image_impl.c)

file(GLOB_RECURSE lvgl_src RELATIVE ${lvgl}/src ${lvgl}/src/*.c)
list(FILTER lvgl_src EXCLUDE REGEX "(^|/)(drivers|test)/")
list(TRANSFORM lvgl_src PREPEND ${lvgl}/src/)
file(GLOB lvgl_sdl_src ${lvgl}/src/drivers/sdl/*.c)

add_custom_command(
    OUTPUT ${gen}/sdkconfig.h
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/sdkconfig.py ${gen}/sdkconfig.h ${sdkconfigs}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/sdkconfig.py ${sdkconfigs} ${kconfigs}
    COMMENT "Generating the simulator's sdkconfig.h"
    VERBATIM
)
add_custom_command(
    OUTPUT ${gen}/lv_conf.h
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/lvconf.py ${lvgl}/lv_conf_template.h ${gen}/lv_conf.h sdl
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/lvconf.py ${lvgl}/lv_conf_template.h
    COMMENT "Generating the simulator's lv_conf.h"
    VERBATIM
)
add_custom_target(sim_headers DEPENDS ${gen}/sdkconfig.h ${gen}/lv_conf.h)

add_library(sim_common INTERFACE)
target_include_directories(sim_common INTERFACE
    ${gen} ${CMAKE_CURRENT_SOURCE_DIR}/include ${lvgl} ${lvgl}/include ${lvgl}/src
    ${comp}/settings/include ${comp}/net/include ${comp}/sdcard/include ${comp}/webclient/include
    ${comp}/board/include ${comp}/audio/include ${comp}/location/include ${comp}/ui/include
    ${comp}/ui ${root}/main ${root}/vendor/stb)
target_compile_definitions(sim_common INTERFACE _GNU_SOURCE LV_CONF_INCLUDE_SIMPLE)
target_link_libraries(sim_common INTERFACE PkgConfig::SIM_DEPS)
add_dependencies(sim_common sim_headers)

add_library(sim_lvgl OBJECT ${lvgl_src} ${lvgl_sdl_src})
target_link_libraries(sim_lvgl PRIVATE sim_common)
target_compile_options(sim_lvgl PRIVATE -O1 -w)

add_library(sim_fatfs OBJECT ${fatfs}/ff.c ${fatfs}/ffunicode.c)
target_include_directories(sim_fatfs PRIVATE ${fatfs} ${gen})
target_compile_options(sim_fatfs PRIVATE -O1 -g -w)
add_dependencies(sim_fatfs sim_headers)

# The firmware embeds the fonts with EMBED_FILES; here they are linked as binary blobs under
# the same _binary_<name>_ttf_start/_end symbols, so ld runs in the fonts folder.
set(fontdir ${comp}/ui/fonts)
file(GLOB fonts CONFIGURE_DEPENDS ${fontdir}/*.ttf)
set(font_names "")
foreach(font IN LISTS fonts)
    get_filename_component(name ${font} NAME)
    list(APPEND font_names ${name})
endforeach()
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/fonts.o
    COMMAND ${CMAKE_LINKER} -r -b binary -o ${CMAKE_CURRENT_BINARY_DIR}/fonts.o ${font_names}
    WORKING_DIRECTORY ${fontdir}
    DEPENDS ${fonts}
    COMMENT "Linking the fonts into the simulator"
    VERBATIM
)

add_executable(simulator ${shim_src} ${core_src} ${widget_src} ${CMAKE_CURRENT_BINARY_DIR}/fonts.o)
target_link_libraries(simulator PRIVATE sim_common sim_lvgl sim_fatfs Threads::Threads m)
target_compile_options(simulator PRIVATE -O1 -g -Wall -Wno-unused-parameter
    -Wno-missing-field-initializers -Wno-deprecated-declarations)
set_target_properties(simulator PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# Firmware code that uses /sdcard runs against the FAT image through the VFS shim.
set_source_files_properties(
    ${root}/widgets/spotify/art_cache.c ${root}/main/sd_config.c ${root}/main/backgrounds.c
    PROPERTIES COMPILE_OPTIONS "-include;${CMAKE_CURRENT_SOURCE_DIR}/include/sim_vfs.h")
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/src/sdcard_sim.c
    PROPERTIES INCLUDE_DIRECTORIES ${fatfs})

add_custom_target(run
    COMMAND simulator
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "Starting the simulator"
    USES_TERMINAL
    VERBATIM
)
add_custom_target(run-sd
    COMMAND simulator --sd ${DESK_SD_IMAGE}
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "Starting the simulator with ${DESK_SD_IMAGE} as the uSD card"
    USES_TERMINAL
    VERBATIM
)
add_dependencies(run-sd sdimage)
add_custom_target(shots
    COMMAND ${CMAKE_COMMAND} -DSIMULATOR=$<TARGET_FILE:simulator>
        -DSHOTS_DIR=${CMAKE_CURRENT_SOURCE_DIR}/shots -P ${CMAKE_CURRENT_SOURCE_DIR}/shots.cmake
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "Rendering the screenshots to ${CMAKE_CURRENT_SOURCE_DIR}/shots"
    USES_TERMINAL
    VERBATIM
)
add_dependencies(shots simulator)
