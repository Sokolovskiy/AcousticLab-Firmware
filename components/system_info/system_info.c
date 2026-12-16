#include "system_info.h"

#include <inttypes.h>

#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_psram.h"
#include "esp_system.h"
#include "hardware_config.h"

static const char *TAG = "system_info";

esp_err_t system_info_log(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    esp_chip_info_t chip;
    esp_chip_info(&chip);

    ESP_LOGI(TAG, "%s firmware %s; ESP-IDF %s", app->project_name,
             app->version, esp_get_idf_version());
    ESP_LOGI(TAG, "Board %s; chip revision %u; cores %u", ACOUSTICLAB_BOARD_NAME,
             (unsigned)chip.revision, (unsigned)chip.cores);

    uint32_t flash_bytes = 0;
    esp_err_t err = esp_flash_get_physical_size(NULL, &flash_bytes);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Flash size query failed: %s", esp_err_to_name(err));
        return err;
    }
    const size_t psram_bytes = esp_psram_is_initialized() ? esp_psram_get_size() : 0;
    ESP_LOGI(TAG, "Flash %" PRIu32 " bytes; PSRAM %zu bytes", flash_bytes, psram_bytes);
    if (flash_bytes != ACOUSTICLAB_FLASH_BYTES || psram_bytes != ACOUSTICLAB_PSRAM_BYTES) {
        ESP_LOGE(TAG, "Expected Flash %u bytes and PSRAM %u bytes",
                 ACOUSTICLAB_FLASH_BYTES, ACOUSTICLAB_PSRAM_BYTES);
        return ESP_ERR_INVALID_SIZE;
    }

    ESP_LOGI(TAG, "Free heap: internal %zu bytes; PSRAM %zu bytes",
             heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    ESP_LOGI(TAG, "Largest free block: internal %zu bytes; PSRAM %zu bytes",
             heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    return ESP_OK;
}
