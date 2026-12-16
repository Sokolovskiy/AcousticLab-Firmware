cmake_minimum_required(VERSION 3.22)
set(IDF_TARGET esp32s3)
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../components/audio_classifier"
    "${CMAKE_CURRENT_LIST_DIR}/../../components/classifier_backend_espdl")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(classifier_espdl_full_test)
