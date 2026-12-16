"""Run actual live orchestration with Windows threads and deterministic doubles."""
import os
from pathlib import Path
import subprocess
import tempfile
import re

ROOT = Path(__file__).resolve().parents[1]
headers = {
    'esp_err.h': '#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_FAIL -1\n#define ESP_ERR_INVALID_STATE 1\n#define ESP_ERR_NO_MEM 3\nconst char *esp_err_to_name(int);\n',
    'esp_heap_caps.h': '#include <stddef.h>\n#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\n#define MALLOC_CAP_INTERNAL 4\nvoid *heap_caps_malloc(size_t,int);\nvoid heap_caps_free(void*);\nsize_t heap_caps_get_free_size(int);\n',
    'esp_timer.h': '#include <stdint.h>\nint64_t esp_timer_get_time(void);\n',
    'freertos/FreeRTOS.h': '#pragma once\n#include <stdint.h>\n#define portMAX_DELAY 0xffffffffu\n#define pdMS_TO_TICKS(x) (x)\n#define pdPASS 1\n',
    'freertos/task.h': '#pragma once\ntypedef void *TaskHandle_t;\nint xTaskCreatePinnedToCore(void (*)(void*),const char*,unsigned,void*,unsigned,TaskHandle_t*,int);\nvoid vTaskDelay(unsigned);\nvoid vTaskDelete(void*);\nunsigned uxTaskGetStackHighWaterMark(void*);\n',
    'freertos/semphr.h': '#pragma once\ntypedef void *SemaphoreHandle_t;\nSemaphoreHandle_t xSemaphoreCreateMutex(void);\nSemaphoreHandle_t xSemaphoreCreateBinary(void);\nvoid xSemaphoreTake(SemaphoreHandle_t,unsigned);\nvoid xSemaphoreGive(SemaphoreHandle_t);\nvoid vSemaphoreDelete(SemaphoreHandle_t);\n',
}
with tempfile.TemporaryDirectory(prefix='live-classifier-') as tmp:
    tmp = Path(tmp)
    for name, text in headers.items():
        target = tmp/name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text)
    # Names do not affect ownership or scheduling tests.
    (tmp/'stage24_classes.h').write_text('static const char *const stage24_classes[522] = {'+','.join(['"class"']*522)+'};\n')
    cc = os.environ.get('AUDIO_TEST_CC', 'gcc')
    command = [cc, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-I'+str(tmp), '-I'+str(ROOT/'main')]
    for component in ['audio_service','audio_frontend','audio_config','audio_classifier','classifier_backend_espdl']:
        command += ['-I'+str(ROOT/'components'/component/'include')]
    command += [str(ROOT/'main/live_classifier.c'), str(ROOT/'tests/live_classifier_harness.c'), '-o',str(tmp/'test.exe')]
    subprocess.run(command,check=True)
    result = subprocess.run([str(tmp/'test.exe')],check=True,timeout=30,capture_output=True,text=True)
    print(result.stdout)
    assert len(re.findall(r'CLASSIFY STATUS active=1',result.stdout)) == 3
    assert all(int(n)>0 for n in re.findall(r'CLASSIFY STATUS[^\n]* replaced=(\d+)', result.stdout))
    assert re.findall(r'TOP5 rank=(\d) index=(\d)', result.stdout) == [(str(i+1),str(i)) for _ in range(3) for i in range(5)]
    for score,window in re.findall(r'TOP5 rank=1 .* score=([\d.]+) window=(\d+)',result.stdout):
        assert float(score)==int(window), 'Result metadata does not identify the processed feature buffer'
    for total in re.findall(r'CLASSIFY TOTAL windows=(\d+) inferred=(\d+) replaced=(\d+) cancelled=(\d+) failed=(\d+)',result.stdout):
        n,inferred,replaced,cancelled,failed = map(int,total)
        assert n == inferred+replaced+cancelled+failed
