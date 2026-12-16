#pragma once

#include "sdkconfig.h"

#if !defined(CONFIG_IDF_TARGET_ESP32S3) || !defined(CONFIG_ESPTOOLPY_FLASHSIZE_16MB)
#error "AcousticLab requires ESP32-S3 with 16 MiB Flash"
#endif
#if !defined(CONFIG_ESPTOOLPY_FLASHMODE_DIO) || !defined(CONFIG_ESPTOOLPY_FLASHFREQ_80M)
#error "AcousticLab requires DIO Flash at 80 MHz"
#endif
#if !defined(CONFIG_SPIRAM) || !defined(CONFIG_SPIRAM_MODE_OCT) || !defined(CONFIG_SPIRAM_SPEED_80M)
#error "AcousticLab requires octal PSRAM at 80 MHz"
#endif
#if !defined(CONFIG_SPIRAM_BOOT_INIT) || !defined(CONFIG_SPIRAM_MEMTEST) || defined(CONFIG_SPIRAM_IGNORE_NOTFOUND)
#error "AcousticLab requires PSRAM boot initialization and memory test"
#endif

#define ACOUSTICLAB_BOARD_NAME "ESP32-S3 N16R8"
#define ACOUSTICLAB_FLASH_BYTES (16U * 1024U * 1024U)
#define ACOUSTICLAB_PSRAM_BYTES (8U * 1024U * 1024U)

/* Reserved pinout from Stage 11 documentation; no GPIO/I2S setup in Stage 13. */
#define ACOUSTICLAB_MIC_BCLK_GPIO 4
#define ACOUSTICLAB_MIC_WS_GPIO   5
#define ACOUSTICLAB_MIC_DATA_GPIO 6
