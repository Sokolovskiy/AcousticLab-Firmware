# Аудіотракт Stage 15

## Інтерфейси та дані

`audio_capture` володіє I²S0 RX та внутрішнім stereo-буфером 256 × 2 × 4 B.
`audio_capture_init(&handle)` створює канал і DMA; початковий handle має бути
NULL. `start` обнуляє counters, вмикає канал і відкидає 16 блоків прогріву
(4096 frames / 256 мс). `read(handle, pcm24, count)` читає 1…256 frames
із timeout 1000 мс; помилковий або короткий read не повертає придатного блока.
`stop` вимикає канал, `deinit(&handle)` також зупиняє активний канал,
звільняє DMA, канал і контекст та обнуляє handle після успіху.
Виклики одного handle належать одному task; counters знімати після stop.
DMA overflow рахується у callback під ISR-критичною секцією FreeRTOS.
Capture-компонент не логує й не залежить від processing-компонента.

У DMA — Philips stereo, два little-endian 32-bit слова на frame. INMP441
L/R=GND: використовується ліве слово. `audio_pcm24_decode()` витягує bits 31:8
і явно розширює знак; молодший байт не перевіряється на нуль. На виході —
signed PCM24 у `int32_t`, діапазон [−8388608; 8388607]. Правий слот відкидається.

`audio_processing` — переносимий C без залежності від ESP-IDF. Перед новим
потоком викликати `audio_processing_reset()`, а між блоками зберігати контекст.
`audio_processing_process()` читає Raw PCM і формує основний вихід Processed PCM.
Допускається обробка in-place; застосунок використовує окремі буфери для
діагностики. Помилкові вхідні PCM/аргументи відхиляються до зміни стану й виходу.
Алокацій немає. Параметри визначені лише в `audio_processing.h`:

- Requested gain ×16 = 4096 Q8.
- Peak-блок — 16 відліків, ceiling 1048576 = 0,125 FS ≈ −18,0618 dBFS.
- Target = min(4096, floor(1048576 × 256 / peak)); для тиші — 4096.
- Attack негайний; release +4 Q8 на блок до target.
- Вихід = floor(input × applied_gain_q8 / 256), далі PCM24 saturation.

Проміжне множення й модуль виконуються через `int64_t`; від'ємне ділення
явно округляється донизу без implementation-defined signed shift.
Кожен виклик завершує limiter-блок: усі проміжні виклики потоку повинні мати
довжину, кратну 16; лише останній може бути неповним. Застосунок читає блоки
256 та фактичний кінцевий залишок. Довільні фрагменти транспортного потоку
потрібно попередньо зібрати до цих меж. Затримка peak detector — до 1 мс.

`audio_diagnostics` агрегує Peak/RMS без видалення DC, RMS gain,
min/mean/max applied gain, кількість активних limiter-відліків (з release),
кількість saturation та точних rail codes до/після, DMA overflow/read errors.
Для нульового input RMS друкується `gain_defined=0`, `rms_gain=0` як placeholder.
Energy накопичується у double у нормалізованих одиницях FS; counts — uint64.
Memory snapshots містять free/largest/minimum internal та PSRAM heap за
capability masks Stage 14. Minimum — low-water mark від boot, не окремої сесії.

## Діагностичний застосунок і протокол

UART0: boot/system_info 115200, після останнього memory-рядка — 2 Mbaud, 8N1.
`START N\n`, де N=1…160000, запускає запис (максимум 10 с). До захоплення
один раз виділяється `N × 8 B` у PSRAM для синхронних Raw та Processed масивів.
На кожному аудіоблоці динамічних алокацій немає. DMA — 32 × 256 stereo frames
(65536 B payload); драйвер виділяє їх під час init. Main task зберігає два
статичні PCM-буфери по 256 int32. `S` під час запису зупиняє його на межі read.
Це сервіс контрольного запису, а не безперервний streaming transport.

Із Stage 17 до I²S init також створюється frontend (internal workspace і
ESP-DSP tables), вихідний патч 24576 B у PSRAM. Після stop/deinit frontend
читає Processed PCM24 із запису: повні патчі 15600 samples, application hop
8000 samples. Короткий запис не доповнюється нулями; STOP/error пропускає
frontend. Лог `Frontend patches=... hop=8000 crc=... status=...` містить
накопичувальний CRC32 усіх log-mel патчів, без передачі ознак через AUD5.
Потім frontend і output звільняються (`frontend_released`), друкується
`Capture complete ...`. Обробка не виконує FFT під час I²S read.
`DUMP\n` передає бінарний пакет; інша команда, наприклад `DISCARD\n`,
звільняє запис без передавання. Без команди буфер звільняється приблизно
через 30 секунд (за відсутності вхідних байтів). Після цього — `Audio ready`.
I²S не працює під час DUMP. Логування діагностики виконується перед бінарним
пакетом або після нього; всередині payload тексту немає.

Формат AUD5 v1: 8 × uint32 little-endian header:

| Word | Значення |
| --- | --- |
| 0 | Magic `0x35445541` (`AUD5`) |
| 1 | Version 1 |
| 2 | Фактично записані frames |
| 3 | Номінальна sample rate із hardware_config |
| 4 | DMA queue overflows |
| 5 | Read errors, включно з прогрівом |
| 6 | Reason: 0 complete, 1 STOP, 2 capture error, 3 processing error, 4 frontend error |
| 7 | Запитані frames |

Далі `frames` Raw int32 LE, `frames` Processed int32 LE і uint32 LE CRC32
(сумісний з Python zlib) від header + payload. Header фіксованого розміру
і count визначають межі; пошук magic усередині payload не потрібен.
STOP передає лише фактично записані синхронні масиви. Скрипт не приховує
CRC/count/метричні помилки й завершується nonzero при провалі перевірки.

Raw/Processed WAV одного запису мають однакові frames/rate та точні PCM24;
WAV не містить неактивного правого слота або невизначеного молодшого байта I²S.
ADC saturation мікрофона не можна довести лише відсутністю цифрових rail codes.
Counters не замінюють незалежне вимірювання такту/ліній або тривалий stress test.

## Потоковий режим Stage 18

Із версії 0.4.0-dev додано окремий `STREAM` → `S` режим безперервного
аналізу з фіксованою пам'яттю. Наявний протокол діагностичного запису вище
збережено. Відповідальність компонентів, команди та lifecycle описано в
[audio-service.uk.md](audio-service.uk.md); перевірки — у
[звіті Stage 18](stage18-report.uk.md).
