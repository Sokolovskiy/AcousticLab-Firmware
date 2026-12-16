# Stage 17 — Audio Pipeline Integration

Дата: 2026-12-16, Europe/Kyiv. Гілка: `codex/stage17-audio-pipeline`.
Початкові `main` і HEAD: `07f2f162c242906e0c4e241585df7ac026c346f8`;
робоче дерево перед створенням гілки було чистим.

## Результат і межі

В основній прошивці **0.3.0-dev** поєднано Audio Capture → Gain ×16 +
Limiter → Audio Frontend. `audio_diagnostics` залишається засобом контролю.
ESP32-S3 N16R8 / INMP441, GPIO4/5/6, 16 kHz, DMA 32 × 256,
ESP-IDF 6.1.0 та ESP-DSP 1.8.2 збережено. Нейромережі немає.

Це інтеграція в наявний сервіс запису: frontend створюється **до** capture,
співіснує з I²S/DMA та буферами запису, але виконує FFT **після** stop/deinit
I²S. Повні патчі 15600 samples із Processed PCM24 обробляються з application
hop 8000; хвіст не доповнюється нулями. Для 160000 samples це 19 патчів
і 400 невикористаних кінцевих samples. Для короткого запису патчів немає.
STOP/capture/processing error пропускає frontend. Ознаки використовуються
для перевірки та накопичувального CRC32 у логу, після чого output звільняється.
Це не scheduler безперервного захоплення чи inference.

## Сумісність інтерфейсів

| Межа | Контракт і результат |
| --- | --- |
| I²S → capture | Philips, stereo slots 32 bit; лівий slot bits 31:8 декодується у signed PCM24-in-int32; правий слот та low byte відкидаються як раніше |
| capture → processing | Mono 16 kHz, int32 у [-8388608,8388607], блоки 256; стан limiter зберігається, неповний дозволено останнім |
| processing → frontend | Додано `audio_frontend_process_pcm24`: рівно 15600 int32, явна нормалізація 1/8388608 у наявному internal workspace; усі 24 біти збережено |
| frontend → application | 6144 float32, row-major [96][64]; 24576 B output у PSRAM, без перекриття input/output |
| application → host | AUD5 v1 Raw/Processed PCM payload і CRC збережено; додано reason 4 для frontend error; ознаки не включаються в PCM payload |

Початковий frontend приймав тільки PCM16/float32; автоматичне PCM24 → PCM16
втрачало б молодші 8 бітів. Тому додано сумісний PCM24 API, що використовує
той самий `compute` без змін. Integer PCM24 та ділення на степінь двійки
точно подаються у FP32. Додатковий conversion buffer не потрібен.

Gain Q8=4096, ceiling=1048576, limiter block=16, release=4 Q8/block,
attack, floor division і saturation не змінено. Hann400, hop160, FFT512,
magnitude, 64 mel, 96 frames, offset 0.001 та всі коефіцієнти frontend
залишилися без змін. Application hop8000 вже описаний у контракті Stage 16.
Нових DSP-досліджень або підбору gain не проводили.

## Контрольні дані та перевірки

Використано наявні локальні 18 PCM16 fixtures Stage 16 (як PCM24 ×256) та
перші 15600 samples точного Stage 15 `final-ambient-10s/raw.wav`. SHA-256
повного WAV перевіряється генератором:
`27e1fb5d9ae8344268efab214c14a56b972550bbe3d7b956e99def0197f13a53`.
Нового перенесення даних із `../AcousticLab` немає; дослідницький репозиторій
не змінювали. Генератор читає лише артефакти цього firmware-репозиторію.
Цифрові fixtures подаються з Flash у тестовому застосунку; їх акустично
через мікрофон не відтворювали.

Команди відтворення та локальні prerequisites: [build.uk.md](build.uk.md).

| Перевірка | Результат |
| --- | --- |
| Основні `idf.py build`, `idf.py size` | PASS |
| Інтеграційна ESP-IDF збірка `tests/pipeline` | PASS |
| Наявні host-тести Gain + Limiter | 10/10 PASS, фактичний C через MinGW GCC 13.1.0 |
| Наявні frontend host-перевірки | 5/5 PASS на збереженому Stage 16 capture та references |
| Нові інтеграційні host-перевірки | 6/6 PASS на нових Stage 17 hardware evidence |
| Фізична ESP32-S3, COM42 | PASS: 3 lifecycle цикли, живе захоплення і 19 цифрових fixtures у кожному |
| Основна прошивка на COM42 | PASS: 160000 samples, 4099 samples, STOP після 19968 samples |

На 19 fixtures обробка блоками 256 із незмінним limiter state відповідає
CRC32 незалежного Python integer oracle у всіх трьох циклах. Для кожного
Processed патча PCM24 API та явне масштабування → float32 API дають
побітово однаковий output CRC. Перевірено також ±1 LSB та крайні PCM24 коди.
Знято 38 масивів [96][64]: Raw і Processed для кожного сигналу.

Raw frontend для 18 попередніх сигналів відповідає замороженому Stage 16
з **max abs 4.76837158203125e-7**, при незмінному порозі 2e-6.
Це не повна bit-exact тотожність між різними конфігураціями компіляції:
Stage 16 isolated test мав PERF/FFT max512; Stage 17 використовує основні
defaults DEBUG/FFT max4096, із незмінним фактичним FFT512. У тестовому
застосунку лише stack збільшено до 8192 B; основний stack — 3584 B.

Додатково виконано незалежний NumPy double FFT/magnitude/mel розрахунок
із точними збереженими коефіцієнтами. Max abs log-mel: Raw **0.020972738**,
Processed **0.003930776**; середні patch MAE: 0.000474199 / 0.000079008.
Відмінності біля спектральних нулів є вже у попередньому frontend: суворе
порівняння з Stage 16 проходить. Порівняння NumPy перевіряє `exp(logmel)`
(mel+offset) із rtol=atol=5e-5; максимальна `abs(delta)/(1+reference)`:
Raw **3.44423e-5**, Processed **4.30833e-6**. Bit-exact TensorFlow/NumPy
сумісність не є контрактом Stage 8/16.

У трьох сесіях основної прошивки AUD5 CRC і Processed PCM точно відповідають
host oracle, diagnostics Peak/RMS/gain/counters узгоджені, rail codes,
saturation, DMA overflow та read errors — **0**. Frontend: 19/0/0 патчів,
status ESP_OK; reason: 0/0/1 відповідно. Новий ambient-запис не є
відтворенням старого акустичного сигналу.

## Спільна SRAM / PSRAM

Capability masks: INTERNAL|8BIT та SPIRAM|8BIT. Усі значення — bytes.
Основна прошивка, остаточна 10-секундна сесія:

| Фаза | Free internal | Free PSRAM | Largest internal | Largest PSRAM |
| --- | ---: | ---: | ---: | ---: |
| До START | 386415 | 8383016 | 286720 | 8257536 |
| Capture + frontend + recording + output | 249211 | 7046864 | 176128 | 6946816 |
| Capture deinit, frontend ще існує | 317887 | 7047712 | 225280 | 6946816 |
| Frontend/output звільнено, recording утримується | 386391 | 7072292 | 286720 | 6946816 |
| DUMP/recording free | 386391 | 8383016 | 286720 | 8257536 |

Спостережена витрата frontend workspace+FFT tables — **68504 B internal**;
output — **24580 B PSRAM** з allocator overhead. Корисні Raw+Processed
масиви для 10 с — 1280000 B; фактичне зменшення heap recording — 1310724 B.
Capture/DMA: 68676 B internal та 848 B PSRAM у цьому циклі.
Загальна active різниця до START: −137204 B internal / −1336152 B PSRAM.
Boot low-water: **217180 B internal**, **7046864 B PSRAM**.

Після першого циклу залишаються одноразові **24 B internal**, як у Stage 15.
Джерело цих 24 B окремо не локалізовано. Після Partial і STOP free/largest
обох heaps точно дорівнюють першому released snapshot; повторюваної втрати
у цих трьох сесіях не спостерігалось.

Окремий fixture harness також має три однакові released snapshots:
382791 / 8383016 B free internal/PSRAM, largest 286720 / 8257536 B.
Його baseline internal — 382815 B; та сама одноразова різниця 24 B.
Harness додатково утримує PSRAM PCM24 і float input для порівняння API;
ці алокації не належать основній прошивці. Обробка патча не змінює free
internal/PSRAM, guards output і `heap_caps_check_integrity_all(true)` проходять.

Linker size основної прошивки: **248289 B** image без padding,
**248400 B** `.bin`; DIRAM **58343 B** (.text 40343, .data 13272, .bss 4728).
Це статичні section sizes, а не runtime free SRAM. SHA-256 `.bin`:
`c925897e65cee61c9ba8aefe0834492be647608f477373f485a34b8755e6aac2`.

## Lifecycle, помилки та проблеми

Один caller серіалізує всі операції; frontend — єдиний власник ESP-DSP FFT.
Init виділяє recording/output/frontend перед capture; будь-яка init помилка
звільняє вже отримані application/frontend ресурси. Після capture stop/deinit
помилки/STOP не подають недійсний input у frontend. Frontend error дає
reason 4, звільняє frontend/output і зберігає PCM для діагностики.
Фатальний capture-deinit error завершує main без повторного захоплення
I²S; ця наявна поведінка не маскує відмову драйвера.

Апаратно перевірено rejected second frontend owner, read до start,
повторний start, некоректний count, NULL input/handle, неправильний input
розмір/output capacity, overlap, PCM24 поза діапазоном наприкінці input.
Відхилення PCM24 не змінює попередній output. Destroy обнуляє frontend
handle, повторний destroy безпечний; capture handle після deinit — NULL.
OOM і примусові відмови I²S/deinit не ін'єктували; cleanup цих гілок
переглянуто в коді, це не підтвердження всіх hardware fault scenarios.

Виявлені проблеми перевірки:

- Перший production host-запуск перервав друк логу через Windows cp1252
  після успішного запису. Restore у finally пройшов; повну серію повторено
  з `PYTHONUTF8=1`. Цю вимогу додано до команд відтворення.
- Початкове припущення max log error <0.002 до double FFT було надто
  строгим біля спектральних нулів і відхиляло вже заморожену реалізацію
  Stage 16. Збережено сувору Stage 16 регресію 2e-6 та додано окрему
  перевірку лінійної mel-шкали; DSP не змінювали.
- Відносний `-B` у першій команді isolated build визначив каталог поза
  workspace. Остаточну збірку й апаратний запуск виконано з абсолютними
  шляхами з посібника; попередній образ не використано для звіту.
  Автоматична перевірка відхилила очищення `C:\out\stage17\build`
  («blocked by policy»); цей зайвий build-каталог залишився поза репозиторієм.

Немає endurance/leak stress test, одночасного FFT під час active I²S,
вимірювання точності clock, акустичного калібрування, SPL або живлення.
Виміряний запас heap не доводить придатності майбутньої нейромережі.

## Свідчення та завершення

Компактні hashes, результати, числові метрики й memory snapshots:
[stage17-validation.json](stage17-validation.json). Повні локальні логи,
WAV, UART captures, flash backups/readbacks та build output залишаються
в ignored `out/stage17/`; до Git не включені. Exact fixtures і WAV не
відновлюються із чистого checkout без цих наявних локальних артефактів.

Обидва апаратні запуски зберігали всі перезаписані сектори й відновили
початковий вміст із точним readback SHA-256: production 315392 B,
fixture firmware 1499136 B. На платі залишено попередній образ, а не Stage 17.
Повного стирання Flash та запису eFuse не було.

Змінено `README.md`, `version.txt`, `.gitignore`, `main/app_main.c`, frontend
source/header, `tools/check_frontend_device.py`, документацію build/audio/frontend.
Додано `tests/pipeline/` (CMake, lock, partitions, defaults, test main),
`tests/test_audio_pipeline.py`, `tools/prepare_pipeline_test.py`, цей звіт
та компактний JSON. Код capture/processing/diagnostics і коефіцієнти не змінено.

Виконано `git diff --check`, `git diff --cached --check`, перегляд staged diff
та перевірку ignore для нових джерел. Hash окремого локального коміту
надається у фінальному повідомленні, щоб уникнути self-reference.
Merge у main, push, remote tags і публікацію релізу не виконували.
