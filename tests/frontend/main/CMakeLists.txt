idf_component_register(SRCS "test_main.c" INCLUDE_DIRS "." "../../../out/stage16"
    PRIV_REQUIRES audio_frontend esp_timer esp_driver_uart heap esp_rom)
