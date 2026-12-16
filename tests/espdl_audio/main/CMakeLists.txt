idf_component_register(SRCS "test_main.cpp"
    PRIV_REQUIRES classifier_backend_espdl audio_frontend audio_processing esp-dl esp_timer heap esp_driver_uart)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    get_filename_component(FIXTURES "${CMAKE_CURRENT_LIST_DIR}/../../../out/stage24/w16a16" ABSOLUTE)
    target_include_directories(${COMPONENT_LIB} PRIVATE "${FIXTURES}")
    configure_file(assets.S.in "${CMAKE_CURRENT_BINARY_DIR}/assets.S" @ONLY)
    target_sources(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/assets.S")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/assets.S" PROPERTIES
        OBJECT_DEPENDS "${FIXTURES}/model.espdl;${FIXTURES}/../wav/pcm.bin")
endif()
