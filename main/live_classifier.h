#pragma once
#include <stdbool.h>
#include "esp_err.h"
esp_err_t live_classifier_start(void);
void live_classifier_stop(void);
void live_classifier_status(void);
void live_classifier_poll(void);
bool live_classifier_active(void);
