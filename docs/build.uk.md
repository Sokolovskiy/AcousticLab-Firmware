# Базовий проєкт — Stage 13

## Обладнання та інструменти

- Ціль: ESP32-S3 N16R8, `IDF_TARGET=esp32s3`, CPU 240 MHz.
- Flash: 16 MiB, DIO, 80 MHz.
- PSRAM: 8 MiB, octal, 80 MHz; автоматичне визначення типу, boot init
  та memory test. Відсутність PSRAM є помилкою; застосунок також перевіряє
  точний обсяг Flash/PSRAM перед повідомленням про готовність.
- ESP-IDF **6.1.0**, коміт `fff9895c82d744c7237be8847347bdd1b07c6643`.
  CMake перевіряє версію 6.1.0; для відтворення використовуйте цей коміт SDK.
- Python, CMake, Ninja та Xtensa toolchain встановлюються засобами ESP-IDF.
  Сторонні компоненти та Component Manager packages не потрібні.
- Консоль: UART0, стандартні GPIO43 TX / GPIO44 RX, 115200 baud, 8N1.
  Другу консоль вимкнено. Рівень логування застосунку та bootloader — INFO.

Централізована конфігурація — `components/hardware_config/include/hardware_config.h`
(назва плати, очікувані обсяги пам'яті, pinout) і `sdkconfig.defaults`
(параметри SDK). Заголовок перевіряє критичні параметри під час компіляції.
Згенерований `sdkconfig` локальний та не входить у Git.

| Майбутнє підключення INMP441 | Контакт плати |
| --- | --- |
| VDD / GND | 3V3 / GND |
| SCK (BCLK) | GPIO4 |
| WS | GPIO5 |
| SD (DIN для ESP32) | GPIO6 |
| L/R | GND (лівий канал) |

Це зафіксований pinout для наступного етапу: Stage 13 не конфігурує ці GPIO,
не запускає I²S/DMA, не читає мікрофон. LED і кнопки не призначено, оскільки
точну ревізію dev board не визначено. GPIO пам'яті не використовуються
як прикладні. Електричну схему перед апаратною перевіркою треба звірити з платою.

## Структура

```text
CMakeLists.txt                 # target, перевірка SDK, мінімальна збірка
version.txt                    # незалежна версія прошивки
sdkconfig.defaults             # відтворювані параметри SDK
partitions.csv                 # NVS, PHY, один factory app
main/                          # app_main: діагностика, повідомлення ready
components/
  hardware_config/             # спільні константи та перевірки конфігурації
  system_info/                 # логування версії, чипа, пам'яті; перевірка N16R8
docs/                          # документація та звіт перевірки
```

`main` залежить від `system_info`, який використовує `hardware_config` і
стандартні компоненти ESP-IDF. Не додано порожніх компонентів аудіо або inference.
`app_main` друкує версію з `esp_app_desc`, версію SDK, ревізію чипа,
фактичні обсяги Flash/PSRAM, вільний internal/PSRAM heap та largest free block
для обох типів пам'яті (додано у Stage 14). При помилці
друкує ERROR і завершує старт; при успіху — INFO про готовність. Після цього
повертається, залишаючи системний idle; періодичного polling немає.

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
потребують окремого дозволу; для Stage 13 їх не виконують.

## Джерела та адаптації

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
Довідка Espressif: [Flash/PSRAM](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-guides/flash_psram_config.html),
[система збірки](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-guides/build-system.html).
