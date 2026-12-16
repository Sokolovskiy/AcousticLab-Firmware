# Stage 18 — Continuous Audio Pipeline

Дата: 2026-12-16, Europe/Kyiv. Гілка: `codex/stage18-continuous-audio`.
Початкові `main` і HEAD: `f08c06d` (прийнятий Stage 17); перед створенням
гілки робоче дерево було чистим. Версія прошивки: **0.4.0-dev**.

## Результат

Додано окремий `audio_service`: Audio Capture → Gain ×16 + Limiter →
Processed PCM24 window → Audio Frontend під час **активного I²S**.
Безперервний `STREAM` не потребує завершення запису для отримання ознак.
Повні патчі 15600 samples обробляються з application hop8000; після
першого патча результати з'являються номінально кожні 500 ms.
Пам'ять фіксована, без збереження повного потоку. Output [96][64]
використовується для накопичувального CRC32 та перезаписується наступним
патчем. Діагностичний запис `START` / AUD5 / Raw+Processed WAV збережено.

Сервісом володіє один caller `app_main`. I²S/DMA працює, поки caller
синхронно виконує FFT; доступний DMA budget — номінально 512 ms.
Start/step/stop та власність FFT серіалізовані. Передбачено зупинку,
повторний старт, скидання limiter на новій сесії, cleanup після init/step
error та повтор cleanup після відмови stop/deinit. Новий запуск заборонено,
поки retained driver handle не звільнений. Стан, причини помилок,
лічильники capture, timing і heap integrity доступні у діагностиці.

Архітектура, відповідальність, API, UART і відтворення перевірок:
[audio-service.uk.md](audio-service.uk.md).

Наявні capture/processing/frontend/diagnostics, конфігурацію I²S, Gain Q8=4096,
ceiling1048576, block16, release4, Hann400/hop160/FFT512/64 mel/96 frames/
offset0.001 і коефіцієнти **не змінено**. Нових залежностей немає.
Нейромережу, локалізацію, передачу результатів мережею не інтегровано.
DSP-дослідження та вимірювання енергоспоживання не виконувалися.
Дослідницький репозиторій не читали й не змінювали; перенесень даних немає.

## Перевірки

| Перевірка | Результат |
| --- | --- |
| ESP-IDF 6.1.0, `idf.py build`, `idf.py size` | PASS, ESP32-S3 N16R8 / ESP-DSP 1.8.2 |
| Наявні Gain + Limiter host-тести | 10/10 PASS, фактичний C, MinGW GCC 13.1.0 |
| Наявні frontend host-тести | 5/5 PASS на frozen Stage 16 evidence |
| Наявні pipeline host-тести | 6/6 PASS на збереженому Stage 17 hardware evidence |
| Новий service host-harness | PASS: 3 × 512000 samples, 189 точних перекривних вікон, limiter state, без алокацій у step |
| Host fault injection | PASS: обидві PSRAM-алокації, frontend/capture init/start, read, invalid PCM processing, frontend, overflow до/під час FFT, stop/deinit, start+cleanup failure |
| Фізична ESP32-S3, COM42, фінальний production build | PASS: STREAM → STOP → WAV → STREAM → STOP → STREAM → STOP |
| UART status/heartbeat, повторний STOP та STATUS | PASS; патчі й лічильники зростають до зупинки |
| Heaps / integrity | PASS: незмінні active heaps, однакові released heaps, усі `heap_ok=1` |

Host-harness компілює фактичні service і processing із doubles для I²S,
frontend та heap. Кожен вхід frontend побітово порівнюється з відповідним
фрагментом незалежно підготовленого безперервного Processed PCM;
перевіряються межі всередині DMA-блоків і повторні старти. Це перевірка
оркестрації; числовий DSP уже покривають наявні регресії. Нового запуску
цифрових fixtures на ESP32 у Stage 18 не було — оригінальні host-тести
читають попередні локальні апаратні captures. Нова апаратна перевірка
стосується живого потоку та production WAV, а не повторних DSP-досліджень.

## Живий навколишній звук, COM42

Явний дозвіл на плату надано в завданні Stage 18. Ніяких спеціальних
акустичних сигналів не відтворювали. Остаточна серія:

| Цикл | Очікування host, s | Samples | Патчі | CRC32 ознак | Max FFT, µs | Max step, µs | STOP → ready, ms |
| --- | ---: | ---: | ---: | --- | ---: | ---: | ---: |
| 0 | 12 | 193792 | 23 | `e91376c0` | 55339 | 74773 | 14.64 |
| 1 | 35 | 561408 | 69 | `b57def49` | 55332 | 74779 | 12.20 |
| 2 | 12 | 193536 | 23 | `213f656a` | 55334 | 74766 | 14.51 |

Тривалість host очікування не є вимірюванням частоти мікрофонного clock:
serial timeout і момент STOP додають затримку. Кількість патчів точно
відповідає `1 + floor((samples-15600)/8000)`. У кожній сесії зафіксовано
ненульову кількість патчів ще у `state=running`, до STOP. 35-секундна
сесія перевищує наявний 10-секундний ліміт WAV-запису.

У всіх потоках: DMA overflow/read errors/clipped/rail codes — **0**,
статус сесії й cleanup — ESP_OK, panic/watchdog немає. Найбільший FFT
55.339 ms, step із read/processing/copy/CRC — 74.779 ms; вони не включають
окремий UART status/heartbeat. Виміряна host stop latency включає читання
фінальної діагностики, це не гарантована найгірша затримка для всіх відмов.

Між циклами 0 і 1 виконано WAV-запис 32000 samples (2 s), 3 batch frontend
патчі. AUD5 CRC правильний; Processed PCM побітово збігається з незалежним
Python integer oracle; всі **10 checks PASS**. Raw RMS=0.0007449672 FS,
Processed RMS=0.0119194756 FS, RMS gain=16, clipping/capture errors=0.
Перед фінальною серією була успішна попередня серія 12/35/12 s + WAV;
після уточнення діагностичної назви retained heap перевірку повторено
на остаточному образі. Дані таблиці належать саме остаточному образу.

## SRAM, PSRAM та heap

Capability masks: INTERNAL|8BIT та SPIRAM|8BIT; усі значення у bytes.

| Фаза | Free internal | Free PSRAM | Largest internal | Largest PSRAM |
| --- | ---: | ---: | ---: | ---: |
| До першого STREAM | 384175 | 8383016 | 286720 | 8257536 |
| STREAM active, усі snapshots трьох сесій | 246971 | 8295120 | 172032 | 8257536 |
| Після кожного STREAM stop | 384151 | 8383016 | 286720 | 8257536 |
| WAV active між потоками | 246971 | 8099536 | 172032 | 7995392 |
| Після WAV DUMP/free | 384151 | 8383016 | 286720 | 8257536 |

Active streaming delta першого запуску: **137204 B internal / 87896 B PSRAM**;
після одноразової ініціалізації — 137180 B internal. Явні service PSRAM
буфери: 62400 B PCM + 24576 B output, разом **86976 B** корисних даних;
delta включає також capture та allocator overhead. Статичні блоки сервісу —
2048 B. Frontend зберігає попередній internal workspace, його API не змінено.
Пам'ять не залежить від тривалості сесії. Неповний хвіст при STOP звільняється.

Global low-water після першого STREAM: internal **214940 B**, PSRAM
**8295120 B**. Після WAV PSRAM low-water стає **8099536 B** і зберігається
в наступних STREAM snapshots; це історичний мінімум, а не поточна витрата
потоку. Integrity проходить в active і released станах.

Зберігається одноразова різниця **24 B internal** після першого capture,
як у Stage 15/17. Її джерело окремо не локалізовано. Після цього всі
released free/largest heaps точно однакові, включно з WAV між потоками;
повторюваної втрати в цих сесіях не спостерігалось.

Linker: image **250925 B**, `.bin` **251040 B**, DIRAM **60583 B**
(.text40343, .data13288, .bss6952). Це section sizes, а не runtime free SRAM.
SHA-256 остаточного `.bin`:
`09b42cf94e0b575142c20aff05f29323eeb6efd3103779723a375b605ec4559e`.

## Виявлені проблеми та обмеження

- Початковий host parser читав лише десятковий префікс hex CRC. Виправлено:
  CRC зберігається окремим восьмизначним hex string; фінальну серію виконано
  з виправленим parser. PCM/ознаки прошивки ця помилка не змінювала.
- У строгій host-перевірці формату MinGW `format(printf)` трактував `%zu`
  як MSVCRT-формат. Для test double встановлено `format(gnu_printf)`;
  повторна компіляція `-Wall -Wextra -Werror` і всі assertions пройшли.
- ESP-IDF виводить наявні Kconfig deprecation notices; збірка успішна.
  Unicode-рамки `idf.py size` у цьому PowerShell відображалися некоректно;
  числові section sizes прочитані й наведені вище.
- Це перевірка коротких сесій, не endurance test. Фізичні OOM, несправність
  I²S і cleanup failure не ін'єктували — їхню оркестрацію перевірено host
  doubles. Не вимірювали clock accuracy, акустичну точність, SPL або живлення.
- Сервіс синхронний; довгі сторонні задачі чи надмірний UART status traffic
  можуть вичерпати DMA budget. Overflow припиняє сесію, автоматичного
  відновлення через розрив немає. STOP чекає поточного read/FFT/cleanup;
  read timeout — 1000 ms, hard realtime SLA немає.
- Повний потік та feature tensors не зберігаються. Точні попередні DSP
  фікстури та hardware captures лишаються локальними ignored artifacts;
  чистий checkout сам по собі не відтворює старі numerical evidence tests.

## Артефакти й завершення

Компактні результати, memory snapshots, checks і hashes:
[stage18-validation.json](stage18-validation.json). Повні UART logs, WAV,
flash backups/readbacks і тестові результати — у ignored `out/stage18/`.
Для фінального апаратного тесту збережено й відновлено **319488 B** Flash;
before/after SHA-256 збігаються. На платі відновлено початкову прошивку.
Повного стирання Flash або зміни eFuse не було.

Змінені файли: `main/app_main.c`, `main/CMakeLists.txt`, `version.txt`,
`README.md`, `tools/check_frontend_device.py`, `docs/build.uk.md`,
`docs/audio.uk.md`. Додано `components/audio_service/` (CMake, header, source),
`tests/test_audio_service.py`, `tests/service_harness.c`,
`tools/check_stream_device.py`, `docs/audio-service.uk.md`, цей звіт і JSON.

Виконано `git diff --check`, `git diff --cached --check`, перегляд staged
diff та перевірку ignore для нових джерел. Hash окремого локального коміту
надається у фінальному повідомленні, щоб уникнути self-reference.
Merge у main, push, tags і публікацію релізу не виконували.
