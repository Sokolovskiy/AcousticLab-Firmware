idf_component_register(SRCS "classifier_backend_espdl.cpp" INCLUDE_DIRS "include"
    REQUIRES audio_classifier PRIV_REQUIRES esp-dl)
