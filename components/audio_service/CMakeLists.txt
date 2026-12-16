idf_component_register(SRCS "audio_service.c" INCLUDE_DIRS "include"
    REQUIRES audio_capture audio_processing audio_frontend audio_diagnostics
    PRIV_REQUIRES hardware_config esp_timer esp_rom heap)
