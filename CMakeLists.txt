cmake_minimum_required(VERSION 3.22)

# Dashboard widgets: every folder in widgets/ is a component that holds one whole widget
# (card, service, settings, console commands). See widgets/README.md.
set(EXTRA_COMPONENT_DIRS widgets)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(desk_companion)

# A persistent, writable card for simulator testing. Keep it out of build outputs
# so rebuilding or cleaning the firmware does not erase files added to the card.
set(DESK_SD_IMAGE "${CMAKE_BINARY_DIR}/sd.img" CACHE FILEPATH "Simulator SD card image")
set(DESK_SD_SIZE_MB 128 CACHE STRING "Size of a new simulator SD card image in MiB")
add_custom_target(sdimage
    COMMAND "${CMAKE_COMMAND}"
        "-DSD_IMAGE=${DESK_SD_IMAGE}"
        "-DSD_SIZE_MB=${DESK_SD_SIZE_MB}"
        -P "${CMAKE_SOURCE_DIR}/tools/create_sd_image.cmake"
    COMMENT "Preparing writable simulator SD card image"
    VERBATIM
)
