"""Run actual service/processing C with deterministic host driver/FFT doubles."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HEADERS = {
    'esp_err.h': '''#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_INVALID_ARG 2
#define ESP_ERR_NO_MEM 3
const char *esp_err_to_name(int);
''',
    'hardware_config.h': '#define ACOUSTICLAB_AUDIO_FRAMES 256U\n',
    'esp_heap_caps.h': '''#include <stddef.h>
#include <stdbool.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
void *heap_caps_malloc(size_t, int);
void heap_caps_free(void *);
bool heap_caps_check_integrity_all(bool);
''',
    'esp_log.h': 'void host_log(const char *, const char *, ...) __attribute__((format(gnu_printf, 2, 3)));\n#define ESP_LOGI(tag, ...) host_log(tag, __VA_ARGS__)\n',
    'esp_timer.h': '#include <stdint.h>\nint64_t esp_timer_get_time(void);\n',
    'esp_rom_crc.h': '#include <stdint.h>\n#include <stddef.h>\nuint32_t esp_rom_crc32_le(uint32_t, const uint8_t *, size_t);\n',
}

with tempfile.TemporaryDirectory(prefix='audio-service-') as directory:
    directory = Path(directory)
    for name, text in HEADERS.items():
        (directory/name).write_text(text)
    command = [os.environ.get('AUDIO_TEST_CC', 'gcc'), '-std=c11', '-O2', '-Wall', '-Wextra',
               '-Werror', '-I'+str(directory)]
    for component in ('audio_service', 'audio_capture', 'audio_processing', 'audio_frontend', 'audio_diagnostics', 'audio_config'):
        command.append('-I'+str(ROOT/'components'/component/'include'))
    command += [str(ROOT/'components/audio_service/audio_service.c'),
                str(ROOT/'components/audio_processing/audio_processing.c'),
                str(ROOT/'tests/service_harness.c'), '-o', str(directory/'test.exe')]
    subprocess.run(command, check=True)
    subprocess.run([str(directory/'test.exe')], check=True)
