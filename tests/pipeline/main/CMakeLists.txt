idf_component_register(SRCS "test_main.c" INCLUDE_DIRS "." "../../../out/stage17"
    PRIV_REQUIRES audio_frontend audio_capture audio_processing audio_diagnostics
    hardware_config esp_timer esp_driver_uart heap esp_rom)
