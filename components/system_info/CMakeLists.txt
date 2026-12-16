idf_component_register(SRCS "system_info.c" INCLUDE_DIRS "include"
    REQUIRES esp_common
    PRIV_REQUIRES hardware_config esp_app_format esp_system esp_hw_support
                  esp_psram spi_flash heap log)
