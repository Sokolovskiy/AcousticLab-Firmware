# Stage 16 — Audio Frontend

## Обсяг

Створено незалежний `audio_frontend`: FFT512 ESP-DSP 1.8.2, periodic Hann,
magnitude, sparse mel і natural log. API, контракт Stage 8, походження
та обмеження: [audio-frontend.uk.md](audio-frontend.uk.md).
`audio_config` містить єдине визначення частоти PCM. Оновлено build dependencies,
README, документацію збірки та читання shared constant у host capture tool.
Код INMP441, `audio_capture`, `audio_processing`, limiter та основний runtime
не змінено. Frontend не підключено до живого аудіотракту.

Дослідницький HEAD: `9300c03599919457a8e04abeb361858b37f390c7`.
Репозиторій джерела не змінювався. Перенесено тільки погоджені DSP операції
та компактні коефіцієнти; fixtures і binary evidence лишаються локально в `out/`.

## Відтворення

Основна збірка — за [посібником](build.uk.md). Для ізольованого тесту:

```powershell
# System Python with NumPy; no device access.
python tools/prepare_frontend_test.py

. C:/Espressif/tools/Microsoft.v6.1.PowerShell_profile.ps1
$env:PYTHONUTF8 = '1'
$stage16Root = (Get-Location).Path
python "$env:IDF_PATH/tools/idf.py" build
python "$env:IDF_PATH/tools/idf.py" size
python "$env:IDF_PATH/tools/idf.py" -C tests/frontend `
  -B "$stage16Root/out/stage16/build" `
  "-DSDKCONFIG=$stage16Root/out/stage16/sdkconfig" `
  "-DSDKCONFIG_DEFAULTS=$stage16Root/sdkconfig.defaults;$stage16Root/tests/frontend/sdkconfig.defaults" build

# Device access: Stage 16 explicitly authorizes COM42.
# Output must be a new directory; restore runs in finally.
python tools/check_frontend_device.py --port COM42 `
  --build out/stage16/build --output out/stage16/device
```

Після повернення до system Python із NumPy:

```powershell
python tests/test_audio_frontend.py
$env:PATH = 'C:/Qt/Tools/mingw1310_64/bin;' + $env:PATH
$env:AUDIO_TEST_CC = 'C:/Qt/Tools/mingw1310_64/bin/gcc.exe'
python tests/test_audio_processing.py
git diff --check
git diff --cached --check
git diff --cached
```

Для нового апаратного запуску потрібен новий output directory; шлях CAPTURE
у числовому тесті слід узгодити з ним. ESP-IDF Python має pyserial/esptool;
system Python 3.14 має NumPy 2.5.4. Пакети в ці середовища не встановлювалися.

## Перевірки

Ізольований застосунок викликає фактичний компонент напряму, без I²S або моделі.
Він перевіряє аргументи, розміри, overlap, NaN/Inf, float поза [-1,1],
повномасштабний float +1, singleton ownership, guards навколо output,
повторне створення/звільнення та heap integrity. У кожному з трьох lifecycle
циклів: 18 синтетичних сигналів, warmup і 10 timed patches; CRC32 стабільний,
PCM16 і float API мають однаковий CRC. Перевіряється незмінність internal/PSRAM
free heap під час processing. Це прямі компонентні тести на цільовому CPU.

Сигнали та біти коефіцієнтів звірені з незмінними Stage 8 fixtures:
silence, шість синусоїд, mixture, white/pink noise, impulses, sweep,
три amplitudes, DC ±limits і alternating limits. На ПК перевіряються всі
18 виходів `[96][64]`, скінченність, повнота 540 timings, corruption rejection,
відсутність lifecycle leaks і відновлення flash. Окремо пройдено 10 наявних
host-тестів Gain + Limiter.

## Результати

Обидві ESP-IDF збірки пройшли: основна прошивка та ізольований тест.
П’ять host-тестів frontend evidence і 10 регресійних тестів Gain + Limiter
пройшли. Усі target assertions пройшли; NaN/Inf, виходу за output guards,
пошкодження heap або витоків після destroy не виявлено.

Всі **110592 log-mel значення** (18 × 96 × 64) побітово збігаються
з ESP32 результатами Stage 8. Допуск regression test — 2e-6 absolute;
фактична похибка до Stage 8 device — **0**, включно з бітами FP32.
До збереженого TensorFlow reference отримано ті самі похибки, що в Stage 8:

| Log-mel до TensorFlow | Stage 16 | Stage 8 |
| --- | ---: | ---: |
| MAE | 0.0005086999255789133 | 0.0005086999255789133 |
| RMSE | 0.001400366905802001 | 0.001400366905802001 |
| Max absolute | 0.021487712860107422 | 0.021487712860107422 |

| Час повного PCM16 патча, мкс | Stage 16 | Stage 8 |
| --- | ---: | ---: |
| Кількість | 540 | 540 |
| Median | 42235 | 41322 |
| P95 | 42542.2 | 41500.3 |
| Maximum | 42552 | 41510 |

Median зріс на 2.21%; причина різниці окремо не профілювалася. Компонент
має додаткові перевірки finite і аргументів. У timing входять normalization,
windowing, FFT, magnitude, mel/log і перевірки всередині API. UART, CRC,
warmup, output transfer і task delays поза timing. Ініціалізація трьох
циклів — 646 / 547 / 525 мкс. Час менший за application hop 500 мс
лише в цих ізольованих умовах.

| Пам’ять, bytes | До create | Лише frontend | Тестові buffers виділено | Після destroy |
| --- | ---: | ---: | ---: | ---: |
| Internal free | 388399 | 319895 | 294803 | 388399 |
| PSRAM free | 8383016 | 8383016 | 8320548 | 8383016 |
| Largest internal block | 294912 | 225280 | 200704 | 294912 |

Ці free значення повторилися в усіх трьох циклах. Власна виміряна
internal heap delta frontend — **68504 bytes**, власна PSRAM delta — **0**.
Workspace payload: normalization 62400, FFT 4096, magnitude 1028 bytes,
разом 67524 + padding до 67536 bytes; решта init delta — DSP/allocator.
Output caller payload — 24576 bytes. Тест додатково виділяє output із двома
guard floats у SRAM і normalized float input у PSRAM для перевірки другого API;
їхній сумарний measured приріст — 25092 internal / 62468 PSRAM bytes.
Це тестові витрати, які не слід приписувати власному workspace компонента.

Stage 8 мав **88012 bytes internal heap delta**, включно з normalized input
і output, та **5124 bytes static FFT/magnitude** поза цією delta; PSRAM для
звичайної обробки не виділяв. Stage 16 переніс ці FFT/magnitude в heap,
а output залишив викликачу. Тому пряме порівняння лише heap delta 68504 і
88012 не означає економії загальної SRAM: робочі payload приблизно ті самі.

Internal minimum-free опустився до 262772 bytes у першому циклі, далі
не зменшувався. Stack high-water report — 7688 bytes free з budget 8192.
Whole-image static size із MAP: DIRAM 51687, IRAM 16384 bytes; Stage 8 —
DIRAM 58662 / IRAM 16384. Це різні test harnesses і stack budgets, тому
whole-image totals не є порівнянням тільки алгоритму й не додаються до heap
delta як незалежне навантаження. Test BIN — 768048 bytes, із них 561600 —
18 PCM fixtures; модель відсутня. Основний BIN — 220976 bytes; linker
вилучає невикористаний frontend з основного runtime.

Перед flash збережено **835584 bytes**, що покривають усі сектори,
перезаписані bootloader, partition table і test app. Після тесту весь цей
діапазон відновлено та прочитано знову; SHA-256 before/after однаковий:
`fce0575c808a5132838ec9b6068ec7fe6702f2cd95a9e8efde99e29fabd77346`.
Решта flash не записувалася. На пристрої залишено початкову прошивку.

Компактні per-signal метрики, memory records, hashes джерел і локальних
артефактів: [stage16-validation.json](stage16-validation.json).
Повні UART, BIN/ELF/MAP, backup і readback — локально в `out/stage16/`;
у Git вони не входять.

## Умови та обмеження

ESP32-S3 N16R8, CPU 240 MHz, octal PSRAM 80 MHz, Flash DIO 80 MHz;
ESP-IDF 6.1.0. Ізольована збірка має `CONFIG_COMPILER_OPTIMIZATION_PERF=y`,
FFT max 512 та optimized ESP-DSP; MAP підтверджує `dsps_fft2r_fc32_aes3_`.
Основна прошивка збирається зі своєю штатною конфігурацією, frontend не викликає;
наведені runtime метрики стосуються ізольованої performance-збірки.

Це три lifecycle цикли в одному boot, на відміну від трьох hardware resets
Stage 8. Немає concurrent capture/inference, streaming scheduler, вимірювань
енергоспоживання, endurance або примусового OOM fault injection. Перевірки
guards/heap і finite значень не є формальною верифікацією всіх memory faults.
Stage 8 FP32 log-mel має відому відмінність від TensorFlow біля спектральних
нулів; bit-exact сумісність із TensorFlow не є контрактом.

Початкова інкрементальна збірка під час винесення shared header зупинилася
через старий CMake dependency graph; після регенерації залежностей збірка
пройшла. Жодних перевірок компілятора не вимикали.
Перший host decoder відхилив штатний ESP-IDF рядок завершення `app_main`
після PASS. Decoder тепер завершує протокол на PASS; перевірки count,
duplicates, shapes, finite і truncation збережені та перевірені corruption tests.

Push, remote tags, реліз і eFuse writes не виконувалися. Hash локального
коміту надається у фінальному повідомленні, щоб уникнути self-reference.

## Змінені файли

```text
.gitignore
README.md
components/audio_config/CMakeLists.txt
components/audio_config/include/audio_config.h
components/audio_frontend/CMakeLists.txt
components/audio_frontend/LICENSE.coefficients
components/audio_frontend/audio_frontend.c
components/audio_frontend/coefficients.h
components/audio_frontend/idf_component.yml
components/audio_frontend/include/audio_frontend.h
components/hardware_config/CMakeLists.txt
components/hardware_config/include/hardware_config.h
dependencies.lock
docs/audio-frontend.uk.md
docs/build.uk.md
docs/stage16-report.uk.md
docs/stage16-validation.json
main/CMakeLists.txt
tests/frontend/CMakeLists.txt
tests/frontend/dependencies.lock
tests/frontend/main/CMakeLists.txt
tests/frontend/main/test_main.c
tests/frontend/partitions.csv
tests/frontend/sdkconfig.defaults
tests/test_audio_frontend.py
tools/capture_audio.py
tools/check_frontend_device.py
tools/prepare_frontend_test.py
```
