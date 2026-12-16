idf_component_register(SRCS "audio_frontend.c" INCLUDE_DIRS "include"
    REQUIRES audio_config
    PRIV_REQUIRES esp-dsp heap freertos)
