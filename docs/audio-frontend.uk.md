# Компонент audio_frontend — Stage 16/17

Незалежний ESP-IDF компонент. Залежності: `audio_config` (спільна частота
PCM), ESP-DSP **1.8.2**, ESP-IDF heap і FreeRTOS. Із Stage 17 основний застосунок
викликає frontend після зупинки I²S для Processed PCM24. Залежностей від
мікрофона, `audio_capture`, Gain + Limiter і нейромережі немає.

## Контракт Stage 8

Розміри оголошені в `audio_frontend.h`; частота визначена один раз
у `audio_config.h`, доступна також через `hardware_config.h`.
Точні FP32 коефіцієнти Hann/mel збережено в `coefficients.h`.

- Mono 16 kHz, рівно 15600 відліків: PCM16 або finite float32 у [-1,1].
  PCM16 масштабується на 1/32768. `audio_frontend_process_pcm24` приймає
  signed PCM24-in-int32 у [-8388608,8388607] та масштабує на 1/8388608
  у наявному internal workspace. Усі PCM24 integer точно подаються у FP32;
  перетворення не відкидає молодші 8 бітів. Компонент захоплення не змінюється.
- Periodic Hann 400; hop 160; 96 frames. Complex FFT512 без нормалізації,
  112 нулів праворуч; 257 позитивних bins разом із DC/Nyquist.
- Magnitude `sqrt(re²+im²)`; 64 mel-смуги 125–7500 Hz, mel scale
  `1127*ln(1+f/700)`, без area normalization; нульові DC weights.
- Усі 461 ненульові FP32 mel weights; bins у сумі впорядковані за зростанням.
- Вихід `ln(mel + 0.001)`, float32 row-major `[96][64]`, 6144 значення.
- Немає resampling, автоматичного waveform padding, centering, DC removal,
  pre-emphasis, power spectrum, gain або накопичення потоку.
  Application hop 8000 samples / internal patch hop 48 frames зі Stage 8
  належать плануванню викликача, а не one-patch API.

```c
audio_frontend_t *frontend = NULL;
ESP_ERROR_CHECK(audio_frontend_create(&frontend));
/* Allocate pcm and output once; both buffers belong to the caller. */
ESP_ERROR_CHECK(audio_frontend_process_pcm16(frontend, pcm,
    AUDIO_FRONTEND_INPUT_SAMPLES, output, AUDIO_FRONTEND_OUTPUT_VALUES));
audio_frontend_destroy(&frontend);
```

## Ресурси та помилки

Create виділяє вирівняний на 16 bytes workspace в internal SRAM:
normalized input, complex FFT і magnitude. ESP-DSP створює таблиці один раз.
Output (24576 bytes) належить викликачу. Компонент не виділяє PSRAM;
викликач може розмістити власні входи/виходи в PSRAM. Process не робить malloc/free.

ESP-DSP FFT має глобальний стан: підтримується один власник frontend.
Другий create або вже ініціалізований стороннім кодом FFT повертає
`ESP_ERR_INVALID_STATE`. Зовнішній код не має використовувати FFT global state,
поки frontend існує. Усі lifecycle/process виклики треба серіалізувати у викликача.
Critical section захищає створення двох frontend, але не замінює цю вимогу.

`*out` перед create має бути NULL. Некоректні аргументи, розміри, overlap
input/output, NaN/Inf і float поза [-1,1] повертають `ESP_ERR_INVALID_ARG`.
Немає truncation/clamping. Помилки ESP-DSP передаються викликачу;
нескінченний magnitude/log-mel повертає `ESP_FAIL`.
Output після помилки вважається невизначеним. OOM очищає часткові ресурси.
Destroy звільняє workspace і DSP tables, обнуляє handle;
NULL і повторний destroy безпечні.

Для допустимого входу `|FFT bin| <= 400`, квадрат magnitude <= 320000,
mel — обмежена сума невід’ємних ваг. FP32 overflow не очікується;
розміри перевіряються перед індексацією.

## Джерело й адаптації

Дослідницький репозиторій лише прочитано, HEAD
`9300c03599919457a8e04abeb361858b37f390c7`.
Джерела в `research/esp32s3_stage8_20261215/`:
`firmware/main/main.c` (FFT/magnitude/sparse mel/log), `prepare.py` (контракт),
`prepared/fixture.h` (лише Hann, mel offsets/bins/values).
Перенесення обмежене цими операціями та коефіцієнтами; синтетичні fixtures
генеруються тільки локально для тесту. Моделі, датасети й аудіозаписи не переносилися.
Ліцензія коефіцієнтів: `components/audio_frontend/LICENSE.coefficients` (Apache 2.0).
ESP-DSP отримується Component Manager; version/content hash зафіксовані в lock files.

Адаптації: lifecycle з поверненням помилок замість abort; попередньо виділений
workspace замість benchmark globals; API PCM16 і float32; перевірки finite,
bounds і overlap; ownership і deinit. Послідовність DSP операцій і біти
коефіцієнтів збережено. Контрольні fixtures залишаються лише у тестових
застосунках `tests/frontend` і `tests/pipeline`, поза основною прошивкою.

Відтворення та фактичні метрики: [звіт Stage 16](stage16-report.uk.md).
PCM24 API та спільний lifecycle: [звіт Stage 17](stage17-report.uk.md).
