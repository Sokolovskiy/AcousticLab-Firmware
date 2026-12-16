idf_component_register(SRCS "audio_diagnostics.c" INCLUDE_DIRS "include"
    REQUIRES audio_processing audio_capture PRIV_REQUIRES heap log)
