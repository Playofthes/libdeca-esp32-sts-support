# TWR with STS - test project for two Makerfabs ESP32 UWB DW3000 boards
cmake_minimum_required(VERSION 3.16)

# libdeca is this repository (three levels above the sample). ESP-IDF names
# components after their directory, so the repository must be named "libdeca".
get_filename_component(LIBDECA_DIR "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

# decadriver: defaults to components/dw3000-decadriver-source in the sample,
# can be overridden with  -D DECADRIVER_DIR=...  or the environment variable.
# A valid path is stored in the CMake cache of the build directory, so the
# environment variable is only needed for the first configure.
if(DECADRIVER_DIR)
    set(_decadriver_dir "${DECADRIVER_DIR}")
elseif(DEFINED ENV{DECADRIVER_DIR})
    set(_decadriver_dir "$ENV{DECADRIVER_DIR}")
else()
    set(_decadriver_dir "${CMAKE_CURRENT_LIST_DIR}/components/dw3000-decadriver-source")
endif()

if(NOT EXISTS "${_decadriver_dir}/platform/esp-idf/decadriver/CMakeLists.txt")
    message(FATAL_ERROR "decadriver not found in ${_decadriver_dir} "
                        "(set DECADRIVER_DIR, see README.md)")
endif()

set(DECADRIVER_DIR "${_decadriver_dir}" CACHE PATH
    "Path to dw3000-decadriver-source" FORCE)

set(EXTRA_COMPONENT_DIRS
    "${DECADRIVER_DIR}/platform/esp-idf/decadriver"
    "${LIBDECA_DIR}")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(twr_sts)
