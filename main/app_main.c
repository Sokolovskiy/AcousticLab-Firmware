#include "esp_log.h"
#include "system_info.h"

void app_main(void)
{
    if (system_info_log() != ESP_OK) {
        ESP_LOGE("app", "Hardware validation failed; startup stopped");
        return;
    }

    ESP_LOGI("app", "AcousticLab foundation ready");
}
