idf_component_register(SRCS "app_main.c" PRIV_REQUIRES audio_service audio_frontend system_info log
    hardware_config audio_capture audio_processing audio_diagnostics esp_driver_uart esp_rom heap)
