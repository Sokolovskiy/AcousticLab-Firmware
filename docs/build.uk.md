# Збірка прошивки — Stage 22

## Обладнання та інструменти

- Ціль: ESP32-S3 N16R8, `IDF_TARGET=esp32s3`, CPU 240 MHz.
- Flash: 16 MiB, DIO, 80 MHz.
- PSRAM: 8 MiB, octal, 80 MHz; автоматичне визначення типу, boot init
  та memory test. Відсутність PSRAM є помилкою; застосунок також перевіряє
  точний обсяг Flash/PSRAM перед повідомленням про готовність.
- ESP-IDF **6.1.0**, коміт `fff9895c82d744c7237be8847347bdd1b07c6643`.
  CMake перевіряє версію 6.1.0; для відтворення використовуйте цей коміт SDK.
- Python, CMake, Ninja та Xtensa toolchain встановлюються засобами ESP-IDF.
  ESP-DSP **1.8.2** завантажується через ESP-IDF Component Manager;
  manifests і `dependencies.lock` фіксують версію та content hash.
- Консоль: UART0, стандартні GPIO43 TX / GPIO44 RX, 8N1.
  Boot та `system_info` — 115200 baud; аудіозастосунок перемикає UART
  на 2 000 000 baud після останнього рядка `Largest free block`.
  Другу консоль вимкнено. Рівень логування застосунку та bootloader — INFO.

Централізована конфігурація — `components/hardware_config/include/hardware_config.h`
(назва плати, очікувані обсяги пам'яті, pinout) і `sdkconfig.defaults`
(параметри SDK). Заголовок перевіряє критичні параметри під час компіляції.
Згенерований `sdkconfig` локальний та не входить у Git.

| Підключення INMP441 | Контакт плати |
| --- | --- |
| VDD / GND | 3V3 / GND |
| SCK (BCLK) | GPIO4 |
| WS | GPIO5 |
| SD (DIN для ESP32) | GPIO6 |
| L/R | GND (лівий канал) |

Stage 15 використовує цей pinout для I²S master RX Philips: 16 kHz,
stereo 32-bit slots, DMA 32 × 256 frames. LED і кнопки не призначено, оскільки
точну ревізію dev board не визначено. GPIO пам'яті не використовуються
як прикладні. Електричну схему перед апаратною перевіркою треба звірити з платою.

## Структура

```text
CMakeLists.txt                 # target, перевірка SDK, мінімальна збірка
version.txt                    # незалежна версія прошивки
sdkconfig.defaults             # відтворювані параметри SDK
partitions.csv                 # NVS, PHY, один factory app
main/                          # app_main: запис, обробка, діагностичні команди
components/
  audio_classifier/           # незалежний API, без production inference backend
  classifier_backend_espdl/   # окремий ESP-DL 3.3.17 backend, лише isolated test
  audio_service/              # безперервний режим, вікна, lifecycle, стан
  audio_config/               # спільна номінальна частота PCM
  audio_frontend/             # незалежні FFT512/magnitude/mel/log-mel
  hardware_config/             # спільні константи та перевірки конфігурації
  system_info/                 # логування версії, чипа, пам'яті; перевірка N16R8
  audio_capture/               # lifecycle I²S/DMA та декодування PCM24
  audio_processing/            # переносима C-реалізація Gain + Limiter
  audio_diagnostics/           # Peak/RMS/gain/limiter/errors/heap
tests/                         # host-тести фактичного C-компонента
tools/capture_audio.py          # явний запис через serial; Raw/Processed WAV
docs/                          # документація та звіт перевірки
```

`main` поєднує `system_info`, діагностичний запис і потоковий `audio_service`.
`audio_capture`
і `audio_processing` незалежні один від одного; `audio_diagnostics` читає їхню
статистику. Конфігурація апаратури міститься у `hardware_config`, алгоритму —
у `audio_processing.h`. `audio_frontend` має незалежний API та окремі
тестові застосунки; основний застосунок обробляє Processed PCM24 після
зупинки I²S. Параметри
спектральної обробки містяться в `audio_frontend.h`, точні коефіцієнти —
в `coefficients.h`. Частоту PCM винесено з `hardware_config.h` у
`audio_config.h` зі збереженням назви константи й значення 16000 Hz.
`app_main` друкує версію з `esp_app_desc`, версію SDK, ревізію чипа,
фактичні обсяги Flash/PSRAM, вільний internal/PSRAM heap та largest free block
для обох типів пам'яті (додано у Stage 14). При помилці
друкує ERROR і завершує старт; при успіху встановлює UART driver та очікує
`START <frames>`. I²S запускається лише для запису. Основний цикл блоковано
на UART з timeout 100 мс. Після запису й передавання всі ресурси I²S та
PSRAM-буфер запису звільняються; UART driver залишається для наступної команди.
Із Stage 17 frontend існує одночасно з capture/DMA; повні патчі 15600 samples
обробляються після stop/deinit з hop 8000, без padding. Його workspace та
PSRAM output звільняються перед очікуванням DUMP; AUD5 PCM payload збережено.

Із Stage 18 команда `STREAM` запускає аналіз під час активного I²S без
накопичення запису; `S` зупиняє, `?` показує стан. Потоки й `START` є
взаємовиключними, ними володіє один `app_main`. У стані очікування також
доступні `STATUS` та `STOP`. API, пам'ять, lifecycle і команда апаратної
перевірки: [audio-service.uk.md](audio-service.uk.md).

Додаткова host-регресія Stage 18 (із MinGW у PATH та `AUDIO_TEST_CC`):
`python tests/test_audio_service.py`. Результати: [звіт Stage 18](stage18-report.uk.md).

Розмітка: partition table `0x8000`, NVS `0x9000` / `0x6000`, PHY
`0xF000` / `0x1000`, factory `0x10000` / `0xFF0000` (до кінця 16 MiB).
OTA та файлову систему не передбачено; розмітку потрібно переглянути перед
їх додаванням. NVS не ініціалізується застосунком на цьому етапі.

## Збірка без пристрою

Виконуйте з кореня цього репозиторію в PowerShell після встановлення SDK.
Шлях активації нижче відповідає локальному ESP-IDF 6.1; на іншій машині
використовуйте власний activation script / `export.ps1`.

```powershell
. C:/Espressif/tools/Microsoft.v6.1.PowerShell_profile.ps1
python "$env:IDF_PATH/tools/idf.py" --version
python "$env:IDF_PATH/tools/idf.py" set-target esp32s3
python "$env:IDF_PATH/tools/idf.py" build
python "$env:IDF_PATH/tools/idf.py" size
git diff --check
```

Target також заданий у CMake: для чистого checkout достатньо `build`.
`set-target` регенерує локальну конфігурацію; після змін `sdkconfig.defaults`
перегенеруйте `sdkconfig` через `set-target esp32s3`, щоб попередні локальні
значення не перекрили defaults. `build/`, `sdkconfig` та `sdkconfig.old`
ігноруються Git. Результати: `build/acousticlab_firmware.elf`, `.bin`, `.map`,
bootloader і partition table. Усі команди вище працюють без serial port.

Версія береться ESP-IDF з `version.txt` і потрапляє в образ та стартовий лог.
Початкове значення `0.1.0-dev` не є релізом; змінюйте його за правилами
SemVer у README. Тегів і автоматичної публікації збірка не створює.

Прошивання, serial monitor, апаратні тести та будь-який доступ до ESP32
потребують окремого дозволу. Користувач явно дозволив COM42-перевірку
та залишення перевіреної прошивки в завданні Stage 15.

## Тести та апаратна перевірка Stage 15

Host-тести компілюють фактичний C-компонент у DLL і викликають його через
Python ctypes. Потрібні Windows x64 Python і MinGW GCC; Python-пакети для
цих тестів не потрібні. Локально використано MinGW GCC 13.1.0 із Qt Tools.

```powershell
$env:PATH = 'C:/Qt/Tools/mingw1310_64/bin;' + $env:PATH
$env:AUDIO_TEST_CC = 'C:/Qt/Tools/mingw1310_64/bin/gcc.exe'
python tests/test_audio_processing.py
```

Команди нижче взаємодіють із пристроєм; запускати лише з явним дозволом.
Скрипт використовує pyserial та esptool із наявного Python ESP-IDF, читає
baud і межу тривалості з `hardware_config.h`; output має бути новим каталогом.

```powershell
. C:/Espressif/tools/Microsoft.v6.1.PowerShell_profile.ps1
$env:PYTHONUTF8 = '1'
python "$env:IDF_PATH/tools/idf.py" -p COM42 -b 921600 flash
python tools/capture_audio.py --port COM42 --reset --output out/stage15/new-ambient
python tools/capture_audio.py --port COM42 --frames 4099 --output out/stage15/new-partial
python tools/capture_audio.py --port COM42 --stop-after 1.5 --output out/stage15/new-stop
```

Перший запис — 10 секунд навколишнього звуку; наступні перевіряють неповний
кінцевий блок і STOP. `--reset` окремо запускає EN/RTS reset та збирає boot log;
без нього пристрій має бути в `Audio ready`. WAV — mono PCM24, номінально
16 kHz. Host перевіряє CRC, завершеність, counters, PCM24, відсутність rail codes,
поріг limiter, точний Processed PCM незалежним integer oracle та Peak/RMS counters.
`out/` і аудіофайли ігноруються Git. Деталі: [audio.uk.md](audio.uk.md).

## Інтеграційні перевірки Stage 17

Потрібні збережені локальні `out/stage16/stage16_fixture.h`,
`out/stage16/device/capture.uart` і Stage 15 `final-ambient-10s/raw.wav`.
Їхні hashes записує генератор; exact WAV SHA-256 перевіряється до читання.
Нових матеріалів із дослідницького репозиторію генератор не читає.

```powershell
python tools/prepare_pipeline_test.py
. C:/Espressif/tools/Microsoft.v6.1.PowerShell_profile.ps1
$env:PYTHONUTF8 = '1'
$stage17Root = (Get-Location).Path
python "$env:IDF_PATH/tools/idf.py" build
python "$env:IDF_PATH/tools/idf.py" size
python "$env:IDF_PATH/tools/idf.py" -C tests/pipeline `
  -B "$stage17Root/out/stage17/build" `
  "-DSDKCONFIG=$stage17Root/out/stage17/sdkconfig" `
  "-DSDKCONFIG_DEFAULTS=$stage17Root/sdkconfig.defaults;$stage17Root/tests/pipeline/sdkconfig.defaults" build

# Лише з явним дозволом на доступ до пристрою; output directories мають бути новими.
# Кожен запуск зберігає всі перезаписані сектори й відновлює їх у finally
# з readback SHA-256. Запуски послідовні, один власник COM42.
python tools/check_frontend_device.py --port COM42 --build build `
  --output out/stage17/production --capture-app
python tools/check_frontend_device.py --port COM42 --build out/stage17/build `
  --output out/stage17/device --stage stage17
```

Після повернення до system Python із NumPy:

```powershell
python tests/test_audio_frontend.py
python tests/test_audio_pipeline.py
$env:PATH = 'C:/Qt/Tools/mingw1310_64/bin;' + $env:PATH
$env:AUDIO_TEST_CC = 'C:/Qt/Tools/mingw1310_64/bin/gcc.exe'
python tests/test_audio_processing.py
```

Тестова збірка використовує ті самі defaults, що основна, крім stack 8192 B
для тестових assertions/телеметрії. Наявні Stage 16 host-тести читають
збережений Stage 16 hardware capture; нова апаратна регресія виконується
Stage 17 harness і порівнюється з цим frozen output. Фікстури та WAV поза Git:
чистому checkout потрібні ці локальні контрольні артефакти, щоб відтворити
точні результати. Метрики й обмеження: [звіт Stage 17](stage17-report.uk.md).

## Джерела та адаптації базового Stage 13

Дослідницький репозиторій прочитано лише як технічну документацію,
коміт `9300c03599919457a8e04abeb361858b37f390c7`:

- `../AcousticLab/research/esp32s3_stage1_20261214/REPORT.uk.md` — SDK commit,
  CPU, DIO Flash, octal PSRAM та обсяги пам'яті.
- `../AcousticLab/research/esp32s3_stage11_20261216/REPORT.uk.md`, §5.2 —
  pinout INMP441; наприкінці звіту — версія SDK.
- `../AcousticLab/research/esp32s3_stage1_20261214/README.uk.md` —
  активація локального середовища ESP-IDF.

Створено новий мінімальний проєкт: застосовано лише документовані апаратні
параметри, UART переведено на звичайний лог 115200 baud. Код, sdkconfig,
моделі, алгоритми та дослідницькі артефакти не копіювалися.
Адаптації Stage 9/9.1 для аудіотракту Stage 15 і точні джерела окремо описані
у [звіті Stage 15](stage15-report.uk.md).
Довідка Espressif: [Flash/PSRAM](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-guides/flash_psram_config.html),
[система збірки](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-guides/build-system.html).

## Перевірки classifier Stage 20

Host: Windows x64 Python і той самий MinGW GCC 13.1.0; жодних datasets,
NumPy, SDK або пристрою для нового тесту не потрібно.

```powershell
$env:PATH = 'C:/Qt/Tools/mingw1310_64/bin;' + $env:PATH
$env:AUDIO_TEST_CC = 'C:/Qt/Tools/mingw1310_64/bin/gcc.exe'
python tests/test_audio_classifier.py
python tests/test_audio_processing.py
python tests/test_audio_service.py
```

Classifier runner компілює фактичний C-компонент із `-Wall -Wextra -Werror
-Wpedantic`, запускає synthetic harness і host-only відмову calloc.
Артефакти — `out/stage20/host/`. Незалежна ESP-IDF тестова збірка компілює
цей же компонент і synthetic harness із реальними SDK headers/toolchain.
Вона не є запуском тестів на ESP32. Основна minimal build не використовує
classifier і не втягує його чи mock у production firmware.

```powershell
. C:/Espressif/tools/Microsoft.v6.1.PowerShell_profile.ps1
$env:PYTHONUTF8 = '1'
$stage20Root = (Get-Location).Path
python "$env:IDF_PATH/tools/idf.py" build
python "$env:IDF_PATH/tools/idf.py" size
python "$env:IDF_PATH/tools/idf.py" -C tests/classifier `
  -B "$stage20Root/out/stage20/idf-build" `
  "-DSDKCONFIG=$stage20Root/out/stage20/sdkconfig" `
  "-DSDKCONFIG_DEFAULTS=$stage20Root/sdkconfig.defaults;$stage20Root/tests/classifier/sdkconfig.defaults" build
```

Ці команди не відкривають serial. Повний набір numerical regressions
frontend/pipeline і його історичні prerequisites описані нижче.

## Перевірки ESP-DL Stage 21

SDK, target, Flash/PSRAM defaults незмінні. Manifest `tests/espdl/main` фіксує
ESP-DL 3.3.17 commit; Component Manager потребує мережі та кешує upstream
Git checkout. `tests/espdl/dependencies.lock` фіксує також dl_fft 0.8.0 та
esp_new_jpeg 1.0.2. Основний застосунок backend не використовує.

Для відтворення потрібні два локальні frozen assets Stage 3 з hashes у
`tests/espdl/reference.json`. Генератор переносить тільки ці assets до ignored
`out/`, звіряє SHA-256 і створює expected header; нічого не квантує.
Без них checkout не відтворює hardware numerical test.

```powershell
python tools/prepare_espdl_test.py
. C:/Espressif/tools/Microsoft.v6.1.PowerShell_profile.ps1
$env:PYTHONUTF8 = '1'
$stage21Root = (Get-Location).Path
python "$env:IDF_PATH/tools/idf.py" -C tests/espdl `
  -B "$stage21Root/out/stage21/build" `
  "-DSDKCONFIG=$stage21Root/out/stage21/sdkconfig" `
  "-DSDKCONFIG_DEFAULTS=$stage21Root/sdkconfig.defaults;$stage21Root/tests/espdl/sdkconfig.defaults" build
python "$env:IDF_PATH/tools/idf.py" -C tests/espdl -B "$stage21Root/out/stage21/build" size
python tools/summarize_espdl_test.py --build out/stage21/build `
  --output out/stage21/linked-assets.json
python "$env:IDF_PATH/tools/idf.py" build
python "$env:IDF_PATH/tools/idf.py" size
```

Наступний виклик дозволений лише в межах явної авторизації COM42 для
поточного завдання; Stage 21 її містить. Каталог output має бути новим.
Runner зчитує від 0 до округленого на сектор максимального кінця запису
з `flasher_args.json`, зберігає backup **перед першим write**, відновлює
його у finally з keep header і перевіряє повний readback SHA-256.
При перериванні процесу/живлення backup необхідно відновити вручну;
`state.json` має підтверджувати `restored: true` до завершення роботи.

```powershell
python tools/check_frontend_device.py --port COM42 --build out/stage21/build `
  --output out/stage21/device --stage stage21
python tools/summarize_espdl_test.py --build out/stage21/build `
  --device out/stage21/device --output out/stage21/validation.json
```

Стенд очікує `T` на UART 921600, виконує assertions і друкує `MEM`,
`RESULT`, `PASS stage21`. Перевіряються відхилені create/cleanup, 4 цикли
створення/знищення, 640 точних reference inference та 4 recovery inference,
invalidation, окремі 32 B першого inference (Gemm shape vectors), незмінні
free heaps наступних inference, повернення free heap
після destroy й heap integrity. Lifetime minimum не є inference peak.
Host-регресії classifier/processing/service — команди Stage 20 вище.

## Чиста фінальна перевірка Stage 19

Без serial-доступу, після активації ESP-IDF, з кореня репозиторію:

```powershell
$stage19Root = (Get-Location).Path
# Каталог build має бути новим; окремий SDKCONFIG не успадковує локальний sdkconfig.
python "$env:IDF_PATH/tools/idf.py" -B out/stage19/build `
  "-DSDKCONFIG=$stage19Root/out/stage19/sdkconfig" build
python "$env:IDF_PATH/tools/idf.py" -B out/stage19/build size
```

Усі host-регресії: `tests/test_audio_processing.py`,
`tests/test_audio_frontend.py`, `tests/test_audio_pipeline.py`,
`tests/test_audio_service.py` (команди `python <шлях>`). Processing/service
потребують MinGW у PATH та `AUDIO_TEST_CC`, frontend/pipeline — NumPy.
Frontend додатково читає frozen `prepared/*-device.npz` і `*-reference.npz`
із `../AcousticLab/research/esp32s3_stage8_20261215/`; це read-only
історичні references, не новий експеримент. Pipeline читає локальні
`out/stage17/` fixtures/evidence та Stage 16 capture. Сам checkout без цих
матеріалів не відтворює numerical regressions. Попередні дозволи на COM42
були обмежені відповідними етапами й не дозволяють доступ у новому завданні.

## Перевірки повнорозмірної моделі Stage 22

Окремий `tests/espdl_full` використовує незмінну **стандартну YAMNet
W16A16, 521 клас**, зі Stage 4, не Extended 522. ESP-DL і transitive locks
ті самі, що Stage 21. Ваги залишаються у Flash (`copy_parameters=false`),
greedy internal budget 131072 B, single core. Основний застосунок і defaults
апаратури не змінюються; stack стенда 8192 B, debug optimization.

Потрібні локальні `prepared/espdl-w16a16/model.data`, `inputs.bin`,
`references/espdl-w16a16.json` і три `runs/espdl-w16a16/device-0N.txt`
із `../AcousticLab/research/esp32s3_stage4_20261215/`. Генератор перевіряє
зафіксовані hashes і всі історичні виходи; переносить лише model/inputs
до ignored `out/stage22/fixtures`, генерує два integer reference arrays.
Нового навчання, frontend, квантування або читання datasets немає.

```powershell
python tools/prepare_full_model_test.py
. C:/Espressif/tools/Microsoft.v6.1.PowerShell_profile.ps1
$env:PYTHONUTF8 = '1'
$stage22Root = (Get-Location).Path
python "$env:IDF_PATH/tools/idf.py" -C tests/espdl_full `
  -B "$stage22Root/out/stage22/build" `
  "-DSDKCONFIG=$stage22Root/out/stage22/sdkconfig" `
  "-DSDKCONFIG_DEFAULTS=$stage22Root/sdkconfig.defaults;$stage22Root/tests/espdl_full/sdkconfig.defaults" build
python "$env:IDF_PATH/tools/idf.py" -C tests/espdl_full -B "$stage22Root/out/stage22/build" size
python -m esp_idf_size --format json2 --output-file out/stage22/size.json `
  out/stage22/build/classifier_espdl_full_test.map
python tools/summarize_full_model_test.py --build out/stage22/build `
  --output out/stage22/linked-assets.json
# Лише з авторизацією поточного завдання; output directory має бути новим.
python tools/check_frontend_device.py --port COM42 --build out/stage22/build `
  --output out/stage22/device --stage stage22
python tools/summarize_full_model_test.py --build out/stage22/build `
  --device out/stage22/device --size out/stage22/size.json --output out/stage22/validation.json
```

Runner зберігає зачеплені сектори перед записом, відновлює їх у `finally`
із keep header і перевіряє SHA-256 повного readback. Backup та `state.json`
зберігати до підтвердженого відновлення; при аварійному перериванні потрібне
ручне відновлення з `before.bin`. Timeout Stage 22 — 600 s; panic/assert
виявляються негайно. Стенд робить 3 × 5 × 8 exact device-reference inference,
3 recovery inference, перевіряє стабільність warmed heaps, повернення free
heap після destroy та integrity. Затримка idle task між inference виключена
з timing. Час охоплює `audio_classifier_process`, включно з conversions;
`get_result`, UART, refill та lifecycle виключені. P95 — linear percentile.
Відоме desktop/device відхилення перевіряється окремо без tolerance.
Host classifier/processing/service та основний build — команди вище.
Фактичні метрики й межі: [звіт Stage 22](stage22-report.uk.md).

## Актуальний Stage24: Extended522 і live-класифікація

Production0.7.0-dev включає ESP-DL3.3.17 (той самий gitSHA Stage21/22),
ESP-DSP1.8.2 і незмінні hardware defaults. Класифікатор запускається явно
через `CLASSIFY START`; UART2Mbaud, LF-команди. Контракт —
[audio-service](audio-service.uk.md), фактичні перевірки — [звіт](stage24-report.uk.md).

Модель та class names генеруються в ignored `out/stage24/w16a16/`.
Чистий checkout потребує локальних оригінальних H5, drone column,
Extended FP32 TFLite, class map і frozen Stage4 calibration/evaluation.
SHA256 та походження — [manifest](stage24-model-manifest.json).
Перед повторенням зберегти старий `out/stage24` під іншим іменем;
генератори FP32/PTQ не перезаписують завершений експорт.

```powershell
& ../AcousticLab/.venv/Scripts/python.exe -B tools/prepare_stage24_fp32.py
& ../AcousticLab/research/esp32s3_stage3_20261214/deps/python/Scripts/python.exe -B tools/export_stage24.py
. C:/Espressif/tools/Microsoft.v6.1.PowerShell_profile.ps1
$env:PYTHONUTF8 = '1'
$stage24Root = (Get-Location).Path
python "$env:IDF_PATH/tools/idf.py" -B out/stage24/live-build `
  "-DSDKCONFIG=$stage24Root/out/stage24/live-sdkconfig" build
python tools/verify_stage24_payload.py --mode live
python -m esp_idf_size --format json2 --output-file out/stage24/live-size.json `
  out/stage24/live-build/acousticlab_firmware.map
```

Ізольовані стенди: `tests/espdl_extended` (frozen числові inputs і trace),
`tests/espdl_audio` (PCM24 контрольних WAV → processing/frontend → ESP-DL).
Останній потребує `tools/prepare_stage24_wav.py` у TensorFlow-середовищі
вище; вибираються лише Speech/clock_alarm/rain із frozen evaluation.
Trace names генерує `tools/diagnose_stage24_lut.py` в ESP-PPQ-середовищі;
він також створює локальний native graph для saturation/precision аналізу.
Ці інструменти не запускають training scripts і не змінюють research repo.

```powershell
$env:PATH = 'C:/Qt/Tools/mingw1310_64/bin;' + $env:PATH
$env:AUDIO_TEST_CC = 'C:/Qt/Tools/mingw1310_64/bin/gcc.exe'
python tests/test_audio_processing.py
python tests/test_audio_frontend.py
python tests/test_audio_pipeline.py
python tests/test_audio_classifier.py
python tests/test_audio_service.py
python tests/test_live_classifier.py
```

Новий live host harness використовує Windows threads і фактичний
`main/live_classifier.c`: перевіряє незмінність processing буфера,
прогрес capture під час довшого inference, pending replacement, tie order,
облік вікон, STOP/restart та allocation/backend/task/inference відмови.
Це doubles, не виконання ESP-DL або I²S.

Апаратний runner потребує чинного дозволу на ESP32 для поточного завдання.
Він зберігає всі зачеплені сектори перед write; при невдачі відновлює backup
та звіряє readback SHA256. `--flash-baud 460800` застосовано після фактичного
readback transport failure921600. `--reuse-restored-from` дозволений тільки
для щойно перевіреного readback, якщо відтоді не було інших Flash writers;
нові зачеплені сектори дочитуються до першого write. Без цієї опції
виконується повний новий backup. Усі output directories мають бути новими.

```powershell
python tools/check_frontend_device.py --port COM42 --flash-baud 460800 `
  --build out/stage24/live-build --output out/stage24/live-device `
  --classify-app --classify-seconds 600 --keep-on-success
```

`--keep-on-success` залишає live-прошивку лише після успішних перевірок;
при failure виконується restore. Після фінального STOP прошивка залишається
готовою до наступного явного START. При перериванні host/живлення відновити
збережений `before.bin` і перевірити readback перед подальшим використанням.
