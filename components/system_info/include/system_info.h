#pragma once

#include "esp_err.h"

/* Log build/hardware details and validate detected N16R8 memory sizes. */
esp_err_t system_info_log(void);
