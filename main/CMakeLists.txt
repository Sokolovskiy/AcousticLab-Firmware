idf_component_register(SRCS "app_main.c" "live_classifier.c" PRIV_REQUIRES audio_service audio_frontend system_info log
    classifier_backend_espdl hardware_config audio_capture audio_processing audio_diagnostics esp_driver_uart esp_rom heap)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    get_filename_component(FIXTURES "${CMAKE_CURRENT_LIST_DIR}/../out/stage24/w16a16" ABSOLUTE)
    target_include_directories(${COMPONENT_LIB} PRIVATE "${FIXTURES}")
    configure_file(model.S.in "${CMAKE_CURRENT_BINARY_DIR}/model.S" @ONLY)
    target_sources(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/model.S")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/model.S" PROPERTIES OBJECT_DEPENDS "${FIXTURES}/model.espdl")
endif()
