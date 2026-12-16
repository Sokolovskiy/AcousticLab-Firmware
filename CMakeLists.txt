cmake_minimum_required(VERSION 3.22)

set(IDF_TARGET "esp32s3" CACHE STRING "AcousticLab target")
if(NOT IDF_TARGET STREQUAL "esp32s3")
    message(FATAL_ERROR "AcousticLab requires IDF_TARGET=esp32s3")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
if(NOT IDF_VERSION_MAJOR EQUAL 6 OR NOT IDF_VERSION_MINOR EQUAL 1
   OR NOT IDF_VERSION_PATCH EQUAL 0)
    message(FATAL_ERROR "AcousticLab requires ESP-IDF 6.1.0; see docs/build.uk.md")
endif()
idf_build_set_property(MINIMAL_BUILD ON)
project(acousticlab_firmware)
