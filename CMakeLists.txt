cmake_minimum_required(VERSION 3.22)

# Dashboard widgets: every folder in widgets/ is a component that holds one whole widget
# (card, service, settings, console commands). See widgets/README.md.
set(EXTRA_COMPONENT_DIRS widgets)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(desk_companion)
