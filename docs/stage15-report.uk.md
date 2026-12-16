# Stage 15 — Audio Capture + Gain & Limiter

Дата: 2026-12-16, Europe/Kyiv. Гілка: `codex/stage15-audio-capture`.
Початковий HEAD Stage 14: `0cea82e57808d7441121d37f4c8c8fa3e09d5f31`.
Початкове робоче дерево було чистим.

## Результат

Реалізовано три ESP-IDF components: `audio_capture`, `audio_processing` та
`audio_diagnostics`. Остаточна прошивка **0.2.0-dev** зібрана ESP-IDF 6.1.0,
прошита через **COM42** і перевірена на фізичній ESP32-S3 N16R8 з INMP441.
Після останнього STOP/DUMP на платі залишено цей образ у стані `Audio ready`.
Нейромережу, Audio Frontend, AGC та вимірювання живлення не додавали.

Контрольний запис — 10 с звичайного неконтрольованого навколишнього звуку,
160000 mono frames. Raw і Processed PCM одного запису збережені локально
в окремі PCM24 WAV. Цілісність CRC, відповідність обробки незалежному
integer oracle на ПК та діагностика пристрою підтверджені. DMA overflow,
I²S read errors, saturation і крайні PCM-коди — **0** в усіх трьох сесіях.
Усі **10 модульних тестів** фактичного C-компонента проходять.

## Джерела та адаптації

Дослідницький `../AcousticLab` прочитано без змін, HEAD
`9300c03599919457a8e04abeb361858b37f390c7`; після роботи його status порожній.
Дозволений обсяг перенесення — конфігурація захоплення Stage 9 та алгоритм
Gain + Limiter Stage 9.1. Шляхи нижче відносні до дослідницького репозиторію:

- `research/esp32s3_stage9_20261215/REPORT.uk.md` і `firmware/main/main.c` —
  I²S0 master RX Philips 16000 Hz, stereo 32-bit slots, DMA 32 × 256 frames,
  прогрів 4096 frames, корисні bits 31:8 лівого слота, UART 2 Mbaud.
- `research/esp32s3_stage9_1_20261215/ALGORITHM.uk.md`, `evaluate.py` та
  `REPORT.uk.md` — Q8 block peak limiter: 16 samples, ceiling 1048576,
  миттєвий attack, release +4 Q8/block, початковий requested gain, floor division.
  Для цього етапу зафіксовано досліджений Gain + Limiter ×16. Stage 9.1
  розглядав кілька gain; універсального оптимального gain він не встановлював.
- Pinout GPIO4/5/6 і L/R=GND уже зафіксовано в Stage 13/14; не змінено.

Створено власну C-реалізацію та компонентні інтерфейси за документованими
формулами; дослідницькі recorder, Python processing, аудіо й інші артефакти
не копіювалися. Параметри не підбиралися повторно. SHA-256 прочитаних джерел
зафіксовані в [results.json](stage15/results.json). Код стороннього TX,
на який посилається Stage 9.1, не переносили.

SDK commit: `fff9895c82d744c7237be8847347bdd1b07c6643`, Xtensa GCC 15.2.0;
CPU 240 MHz, Flash DIO 80 MHz 16 MiB, octal PSRAM 80 MHz 8 MiB.
Розмітка Flash й `sdkconfig.defaults` залишилися Stage 14. Версію застосунку
підвищено до 0.2.0-dev через нову функціональність; релізного тега немає.

## Реалізація

`audio_capture` інкапсулює створення каналу/DMA, init/start/read/stop/deinit,
обробку короткого читання/timeout і DMA queue overflow. Decoder відкидає
невизначений low byte, явно розширює знак PCM24 й відбирає лівий слот.
Callback лише оновлює counter у критичній ISR-секції; логів із callback немає.
Після deinit handle обнуляється. Raw PCM доступний окремо від Processed PCM.

`audio_processing` незалежний від capture та ESP-IDF. Контекст зберігає gain
між послідовними DMA-блоками. Множення через int64, явне floor division для
від'ємних значень і saturation захищають числовий тракт. Вхід перевіряється
перед змінами стану/виходу. Всі runtime-параметри алгоритму визначені в одному
заголовку; апаратні параметри — у `hardware_config`. Зафіксований ceiling
0,125 FS відповідає Stage 9.1; навіть requested ×1 за такого принципу може
обмежувати сильний сигнал. Основний вихід — Processed signed PCM24-in-int32.

`audio_diagnostics` рахує Peak/RMS до/після, фактичний RMS gain, min/mean/max
applied gain, активні limiter samples із release, saturation і rail codes,
capture counters, free/largest/minimum internal та PSRAM heap.
Метрики не віднімають DC та не є SPL/LUFS. Нульовий RMS позначається
`gain_defined=0`, оскільки коефіцієнт для тиші не визначений.

Main поєднує компоненти в сервіс контрольного запису: `START N`, `S`, `DUMP`.
PSRAM для Raw/Processed виділяється один раз до запису; дві робочі PCM-області
по 1024 B статичні. На кожному блоці алокацій немає. Після stop звільняється
I²S/DMA, потім передається CRC-пакет і звільняється PSRAM. Логів у payload немає.
Передавання й захоплення розділені в часі, тому швидкість UART не визначає
швидкість обробки. Детальні контракти й AUD5 v1 — [audio.uk.md](audio.uk.md).

## Перевірки

`idf.py build` та `idf.py size` — PASS. App `.bin`: **220976 B**;
`size`: **220861 B** без padding (Stage 14: 160657 B).
DIRAM у size: 58131 B (.text 40195, .data 13224, .bss 4712);
це статичний звіт linker, а не вимір вільного heap.
SHA-256 остаточного app:
`99e5475988dc5cea3aa57c54cbbdd680a517727124c51e2941084634518f0a73`.

`idf.py -p COM42 -b 921600 flash` — PASS, esptool підтвердив hashes записаних
образів. Після flash виконано EN/RTS reset зі збором boot log: PSRAM memory
test OK, Flash 16777216 B, PSRAM 8388608 B, версія 0.2.0-dev. Фізичного
від'єднання живлення не виконували; ROM-рядок POWERON не є свідченням cold test.

Host-тести використовували MinGW GCC 13.1.0 з `-std=c11 -O2 -Wall -Wextra
-Werror -shared` та Python ctypes, без доступу до пристрою. Перевірено:
PCM24 boundaries/low byte, усі 65536 PCM16-коди як PCM24, тишу, DC, negative
floor, тон 1 kHz, attack/release, deterministic random full-scale signal,
кінцевий неповний блок, стан через 256-sample межі, in-place/reset та
транзакційне відхилення некоректного input. [Лог 10/10](stage15/unit-tests.txt).
Тон синтетичний у тесті, акустичного відтворення тону не було.

Три сесії остаточного образу виконано послідовно без reset між записами:

| Сесія | Frames | Тривалість, с | Raw peak FS | Raw RMS FS | Processed peak FS | Processed RMS FS | RMS gain | Limiter active |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Ambient | 160000 | 10,0000000 | 0,022905707 | 0,002670199 | 0,124999404 | 0,029123065 | 10,906700 | 70656 / 44,16% |
| Partial final block | 4099 | 0,2561875 | 0,009252429 | 0,004262924 | 0,124979973 | 0,064780200 | 15,196190 | 2483 / 60,5758% |
| STOP | 19968 | 1,2480000 | 0,020118117 | 0,003333211 | 0,124997497 | 0,031553779 | 9,466483 | 13744 / 68,8301% |

STOP надіслано через 1,5 с від host START; прогрів не входить до PCM.
Причина завершення 1 очікувана, а не помилка незавершеної повної сесії.
У кожній сесії CRC правильний, всі Processed samples точно збігаються
з незалежним Stage 9.1 oracle на ПК, diagnostics counters і Peak/RMS/gain
відповідають повторному розрахунку. Saturation, raw/processed rails,
DMA overflow та read errors — 0; panic/watchdog/brownout не виявлено.
У Ambient applied gain min/mean/max: 5,457031 / 13,997090 / 16.

Свідчення остаточного образу:
[Ambient + boot](stage15/final-ambient-10s.txt),
[Partial](stage15/final-partial.txt), [STOP](stage15/final-stop.txt),
[точні метрики та hashes](stage15/results.json).
Текстові копії логів у Git нормалізовано до LF зі зняттям trailing whitespace;
hashes `device.txt` у results посилаються на початкові локальні файли в `out/`.
Команди відтворення — [build.uk.md](build.uk.md).

## Пам'ять відносно Stage 14

Masks: internal = `MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT`, PSRAM =
`MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT`, як у Stage 14. Усі значення — байти.

| Фаза | Free internal | Free PSRAM | Largest internal | Largest PSRAM |
| --- | ---: | ---: | ---: | ---: |
| Stage 14 system_info | 393887 | 8386308 | 294912 | 8257536 |
| Stage 15 system_info, до UART driver | 386607 | 8386308 | 286720 | 8257536 |
| Перед першим START | 386479 | 8383016 | 286720 | 8257536 |
| Active Ambient, record buffers + I²S | 317779 | 7071444 | 245760 | 6946816 |
| I²S deinit, перед DUMP | 386455 | 7072292 | 245760 | 6946816 |
| Після DUMP/free Ambient | 386455 | 8383016 | 245760 | 8257536 |
| Після Partial | 386455 | 8383016 | 245760 | 8257536 |
| Після STOP | 386455 | 8383016 | 245760 | 8257536 |

Порівнювана стартова різниця Stage 15/14: internal **−7280 B**, PSRAM **0 B**.
Active Ambient проти Stage 14: internal **−76108 B**, PSRAM **−1314864 B**;
проти власного pre-START: internal −68700 B, PSRAM −1311572 B.
Корисні Raw+Processed масиви займають 1280000 B; різниця з реальною витратою
heap включає allocator/SDK overhead. Після звільнення постійна різниця
від Stage 14: internal −7432 B, PSRAM −3292 B.
Low-water marks за boot: internal **285748 B**, PSRAM **7071444 B**.

Після першого I²S циклу залишилася одноразова різниця **24 B internal**
і largest internal зменшився 286720 → 245760 B. Причину цих 24 B/розміщення
heap окремо не локалізовано; подальші два цикли повертаються до точно тих
самих free та largest значень. Отже повторюваної втрати heap в цих трьох
циклах не спостерігалось, але тривалого leak/stress test не виконано.
Largest block може зменшитися після звільнення через розташування живих
алокацій; free heap не дорівнює повному фізичному обсягу SRAM.

## Локальні аудіоартефакти та проблеми

Основна пара (поза Git):
`C:\Projects\AcousticLab-Firmware\out\stage15\final-ambient-10s\raw.wav`
та `processed.wav`, кожен 480044 B, mono PCM24 / 16000 Hz / 160000 frames.

- Raw SHA-256: `27e1fb5d9ae8344268efab214c14a56b972550bbe3d7b956e99def0197f13a53`.
- Processed SHA-256: `4fb379c77642b1d90a3262ede46a85ecf11c91cfdba1e1ab98bcbb26f6eb1c51`.

Локально також залишені `capture.uart`, `results.json`, `device.txt` для
кожної сесії, попередня development-сесія `ambient-10s`, build/flash/size logs
в `out/`. Файли WAV/бінарні UART/образи до Git не додаються. Для відновлення
точних WAV потрібен збережений `capture.uart`; новий акустичний запис не
відтворить тих самих байтів. Незалежний backup цих артефактів не підтверджено.

Виявлені та виправлені проблеми реалізації/перевірки:

- Xtensa toolchain не гарантує lock-free `atomic_uint` (`ATOMIC_INT_LOCK_FREE`
  не дорівнює 2). Замінено counter на ISR-safe FreeRTOS critical section.
- Початкове очікування release в одному тесті було коротшим за необхідні
  1016 блоків від Q8=32 до 4096. Тест продовжено; алгоритм не змінювали.
- ESP clang тут підтримує embedded targets, а default Python не має
  pyserial. Для host C-тестів використано наявний MinGW із його bin у PATH,
  для serial — наявний ESP-IDF Python; залежностей проєкту не додавали.
- На межі 115200 → 2 Mbaud host може втратити початок `idle` memory-рядка.
  Boot/system_info та повні `before/active/stopped/released` збережені;
  порівняння використовує саме ці повні знімки.

Обмеження: перевірено сервіс записів до 10 с, а не безперервну streaming
систему; тиша/контрольоване мовлення/тон/SPL, точність sample clock,
сигнали логічним аналізатором, суб'єктивна якість limiter та тривала робота
не перевірялися. Відсутність rail codes і counters підтверджує спостережений
цифровий тракт, але не виключає всі акустичні дефекти або saturation ADC.
Процесинг вимагає кратних 16 проміжних блоків; неповний дозволено останнім.
Повне стирання Flash та зміни eFuse не виконувалися.

## Файли та завершення

Змінено `README.md`, `docs/build.uk.md`, `version.txt`, `.gitignore`,
`main/app_main.c`, `main/CMakeLists.txt`, `hardware_config.h`.
Додано три компоненти з CMake/headers, `tests/pcm_decode.c`,
`tests/test_audio_processing.py`, `tools/capture_audio.py`, `docs/audio.uk.md`,
цей звіт та компактні текстові/JSON-свідчення `docs/stage15/`.

Виконано `git diff --check`, `git diff --cached --check`, перегляд staged diff
та перевірку, що вихідні файли не ігноруються, а аудіо/образи не staged.
Створено окремий локальний коміт Stage 15; його hash надано у фінальному
повідомленні та доступний через `git log -1 --format=%H` на цій гілці.
Push, віддалених тегів і публікації релізу не було.
