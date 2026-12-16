# Stage 19 — фіналізація аудіопідсистеми

Дата: 2026-12-16, Europe/Kyiv. Початковий HEAD і прийнятий `main`:
`f64f45c800e107f813f3e72946e356e63af25cba` (Stage 18). Дерево було чистим;
гілка `codex/stage19-audio-finalization`. Версія **0.4.0-dev** незмінна.

## Архітектура та результат ревізії

Аудіопідсистема завершена в межах проведених перевірок. Функціональний код,
алгоритми, параметри Gain/Limiter, pinout та залежності не змінені.
Контракти узгоджені з headers компонентів, CMake та викликами main/service.

| Межа / компонент | Контракт і відповідальність |
| --- | --- |
| hardware_config / audio_config | Централізовані плата/pinout та 16000 Hz |
| system_info | Перевірка Flash/PSRAM, версія, стартова діагностика |
| audio_capture | Один власник I²S/DMA; PCM24 у int32, settling4096, counters; stop перед deinit |
| audio_processing | Переносимий stateful Gain ×16 + Limiter; block16, ceiling1048576, release Q8=4 |
| audio_frontend | Один власник глобального FFT ESP-DSP; PCM24 без усічення → [96][64] float32; без process allocations |
| audio_diagnostics | Peak/RMS, processing/capture counters та heap snapshots |
| audio_service | Один caller, start/step/stop; вікно15600, hop8000, CRC output; cleanup failure утримує ownership до retry |
| main | UART і взаємовиключні STREAM/START; STREAM виконує FFT при активному DMA, START — після зупинки capture |

Повний lifecycle, UART, відмови й пам'ять: [audio-service](audio-service.uk.md).
Формат PCM/AUD5: [audio](audio.uk.md); числовий контракт:
[audio-frontend](audio-frontend.uk.md). Дублювати API у цьому звіті не потрібно.

## Історичні результати Stage 13–18

Усі вимірювання цієї таблиці історичні, не нові вимірювання Stage 19.

| Етап / першоджерело | Підсумок |
| --- | --- |
| [13](stage13-report.uk.md) | Базова ESP-IDF 6.1.0 збірка, ESP32-S3 N16R8; CPU240 MHz, Flash16 MiB DIO80 MHz, PSRAM8 MiB octal80 MHz |
| [14](stage14-report.uk.md) | Boot memtest і 3 reset; free internal393887 B / PSRAM8386308 B, largest294912 / 8257536 B |
| [15](stage15-report.uk.md) | INMP441 GPIO4/5/6, mono16 kHz із stereo32 I²S; Gain/Limiter 10 host-тестів, Raw/Processed PCM24 і hardware capture checks |
| [16](stage16-report.uk.md) | 18 fixtures, 110592 FP32 значення побітово збігаються зі Stage 8; 5 host-тестів. PCM16 patch median42.235 ms, max42.552 ms; frontend internal heap delta68504 B |
| [17](stage17-report.uk.md) | PCM24 інтеграція: 6 host-перевірок, 3 hardware lifecycle ×19 fixtures; production160000/4099 samples і STOP. Capture/DMA delta68676 B internal /848 B PSRAM у виміряному циклі |
| [18](stage18-report.uk.md) | STREAM12/35/12 s + WAV між сесіями; 23/69/23 патчі, overflow/read errors/clipping/rails=0; heap integrity PASS |

Потоковий patch — 15600 samples (975 ms), hop8000 (500 ms), 96 frontend
frames, Hann400/hop160/FFT512/64 mel/log offset0.001. DMA32×256 дає
номінально512 ms запасу. Історичний max FFT55.339 ms, max step74.779 ms,
STOP→ready12.20–14.64 ms; UART status не входить у step timing, це не SLA.

Історична пам'ять STREAM: явні PSRAM payload62400+24576=86976 B;
статичні raw/processed блоки2048 B. Runtime delta першого start:
137204 B internal /87896 B PSRAM (включно з overhead).
Active free246971 /8295120 B, largest172032 /8257536 B.
Released free384151 /8383016 B, largest286720 /8257536 B.
Low-water після першого STREAM214940 /8295120 B; PSRAM після WAV8099536 B.
Ці метрики не взаємозамінні зі статичними linker sections.

## Нові перевірки Stage 19

- Processing: **10/10 PASS**, actual C через MinGW GCC13.1.0.
- Frontend: **5/5 PASS**, повторна host-перевірка frozen Stage16 capture та Stage8 references.
- Pipeline: **6/6 PASS**, повторна host-перевірка збережених Stage17 hardware evidence.
- Service: **PASS**, 3 restart, 189 точних перекривних вікон, continuous limiter,
  відсутність step allocations; allocation/init/start/read/overflow/processing/
  frontend/stop/deinit та combined cleanup fault injection.

Це не новий запуск DSP на ESP32. Пристрій/serial не відкривали, апаратні
експерименти не повторювали. Наявні тести лише read-only читають потрібні
історичні references сусіднього AcousticLab; його файли й Git не змінювали.

## Правила роботи та артефакти

AGENTS.md: до **39 рядків /3436 bytes**, після **39 рядків /4565 bytes**.
Правила англійською згруповані у scope/context, implementation/embedded,
verification/artifacts, Git, reporting/navigation. Усунуто застарілий припис
про початкову структуру, збережено межі доступу, додано focused checks,
повторне використання evidence, заборону послаблення критеріїв і правила
етапів/fast-forward. Кількість байтів зросла через нові вимоги; скорочення
контексту забезпечується правилами вибіркового читання, а не заявою про
зменшення самого файла. Дублів секцій та суперечливих дозволів немає.

.gitignore покриває build/out, sdkconfig, managed_components, кеші, secrets,
WAV/UART та бінарні результати. Перевірка tracked paths не знайшла
bin/elf/wav/npz/npy/uart/zip/onnx/tflite/object/library артефактів.
Історичні компактні звіти й текстові докази збережено; нових research
матеріалів не переносили. Локальна чиста збірка — `out/stage19/`.

## Обмеження

- Стабільність доведена лише короткими історичними сесіями, не endurance.
- Невстановлене джерело одноразових24 B internal після першого capture;
  повторюваних втрат у перевірених циклах не було.
- Синхронний сервіс залежить від DMA budget; стороннє навантаження/UART може
  спричинити overflow, який завершує сесію. Автовідновлення немає.
- STOP очікує read (timeout1000 ms), FFT і cleanup; hard realtime SLA немає.
- Фізичні OOM/I²S/cleanup відмови перевіряли лише host doubles.
- Feature tensors і повний потік не зберігаються; inference/нейромережа,
  мережевий output, SPL, clock accuracy, energy та endurance не перевірені.
- Чистий checkout не містить frozen captures/fixtures/references. Передумови:
  [build](build.uk.md); повна автономна відтворюваність numerical tests не заявляється.

Змінені файли: AGENTS.md, README.md, docs/build.uk.md,
docs/audio-service.uk.md та цей звіт. Hash локального коміту наводиться
у фінальному повідомленні без self-reference. Merge/push/tags/releases не виконуються.

## Фінальна перевірка збірки та Git

Чиста основна збірка з нового `out/stage19/build` і окремого SDKCONFIG:
**PASS**, `idf.py size`: **PASS**. SDK HEAD точно
`fff9895c82d744c7237be8847347bdd1b07c6643`, версія6.1.0;
manifest ESP-DSP `==1.8.2`, lock і локальний `.component_hash` збігаються:
`ed9ac175b14e0414399a2b33c525579414b5bad19a2a67b12ea212def96f9a98`.
Lockfiles, SDK і залежності не оновлювали. Це перевірка відтворення збірки
з наявним SDK/Component Manager cache, не offline-install на іншій машині.

Image250925 B, bin251040 B, DIRAM60583 B (.text40343/.data13288/.bss6952),
як у Stage18. Новий bin SHA-256:
`c999f20e19d7ed473c37e1aceb45e6d06dbfa28ab8ea99df529cd7227dea217b`.
Побітову ідентичність історичному образу не заявлено: build metadata
може відрізнятися. Unicode-рамки size у PowerShell спотворені, числа читабельні.

Локальні Markdown-посилання перевірено на існування цілей: PASS.
Ignore conflicts для всіх tracked files і нового звіту: немає.
`git diff --check`, `git diff --cached --check` та перегляд staged diff виконані.
У staged diff лише п'ять документаційних файлів, жодних змін функціонального
коду/конфігурації. Історія збережена, `main` лишається на початковому HEAD.
