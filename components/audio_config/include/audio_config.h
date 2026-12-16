#pragma once

/* Shared nominal PCM sample rate; spectral geometry lives in audio_frontend.h. */
#define ACOUSTICLAB_AUDIO_RATE_HZ 16000U

/* Live task placement and initial ESP-DL internal planner budget. */
#define ACOUSTICLAB_CAPTURE_CORE 0
#define ACOUSTICLAB_INFERENCE_CORE 1
#define ACOUSTICLAB_LIVE_STACK_BYTES 8192U
#define ACOUSTICLAB_CLASSIFIER_INTERNAL_BYTES (128U * 1024U)
