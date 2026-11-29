# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.22)

# Firmwareversie: GitHub Actions schrijft de tag (bijv. v1.2.0) naar version.txt.
# Lokale builds zonder version.txt krijgen 0.0.0-local, zodat ze via OTA
# vervangen worden door de nieuwste release.
if(NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/version.txt")
    set(PROJECT_VER "0.0.0-local")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(PresenceScreen)
