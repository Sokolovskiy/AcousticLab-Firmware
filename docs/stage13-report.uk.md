# Stage 13 — звіт перевірки

Дата: 2026-12-16. Гілка: `codex/stage13-firmware-foundation`.

## Результат

Створено незалежний мінімальний ESP-IDF-проєкт для ESP32-S3 N16R8.
Flash — 16 MiB DIO 80 MHz, PSRAM — 8 MiB octal 80 MHz із boot init
та memory test. Версія застосунку — `0.1.0-dev`. Стартова діагностика
використовує штатні ESP_LOGI/ESP_LOGE і перевіряє фізичний обсяг Flash
та визначений SDK обсяг PSRAM. Невідповідність припиняє старт застосунку.

## Змінені файли

- `CMakeLists.txt` — ESP32-S3, перевірка ESP-IDF 6.1.0, minimal build.
- `sdkconfig.defaults`, `partitions.csv` — параметри SDK і розмітка Flash.
- `version.txt` — версія прошивки в app descriptor та логах.
- `main/CMakeLists.txt`, `main/app_main.c` — точка входу та ready/error лог.
- `components/hardware_config/CMakeLists.txt`,
  `components/hardware_config/include/hardware_config.h` — конфігурація плати,
  pinout мікрофона для майбутньої реалізації, перевірки параметрів компіляції.
- `components/system_info/CMakeLists.txt`,
  `components/system_info/include/system_info.h`,
  `components/system_info/system_info.c` — стартова діагностика та логування.
- `.gitignore` — виключення локального `sdkconfig` і managed components.
- `README.md`, `AGENTS.md`, `docs/build.uk.md`, `docs/stage13-report.uk.md` —
  актуальний стан, правила перевірки, інструкції збірки, джерела та цей звіт.

## Середовище та виконані перевірки

Windows / PowerShell; ESP-IDF 6.1.0, коміт
`fff9895c82d744c7237be8847347bdd1b07c6643` (той самий, що в дослідженні).
Python 3.14.6, CMake 4.0.3, Ninja 1.12.1,
Xtensa GCC 15.2.0 (`esp-15.2.0_20251204`), esptool 5.6.0.

| Перевірка | Результат |
| --- | --- |
| `idf.py build` із чистої початкової структури | PASS, app і bootloader зібрано |
| `idf.py set-target esp32s3`, потім `idf.py build` з остаточними defaults | PASS, app, bootloader, partition table |
| `idf.py size` | PASS; total image size 160529 B без padding |
| `esptool --chip esp32s3 image-info` для app і bootloader | PASS; ESP32-S3, DIO, 80 MHz, 16 MB, валідні checksum/hash |
| Версія у зібраному app descriptor | `acousticlab_firmware`, `0.1.0-dev`, SDK `v6.1` |
| Автоматичні перевірки розміру ESP-IDF | PASS; app 160640 B, bootloader 21120 B, обидва вміщуються у свої області |
| Перевірка `build/config/sdkconfig.json` через Python assertions | PASS: target, CPU 240 MHz, Flash, octal PSRAM 80 MHz, boot init, memtest, malloc, UART0 115200, друга консоль off, INFO |
| Негативна конфігурація CMake з `-DIDF_TARGET=esp32` | Очікуване відхилення: requires IDF_TARGET=esp32s3 |
| `git check-ignore` | Локальні sdkconfig/build ігноруються; потрібні вихідні файли не приховані |
| `git diff --check`, `git diff --cached --check`, перегляд staged diff | PASS |

Команди активації та збірки наведено в [build.uk.md](build.uk.md).
Локальні логи — `out/set-target.log`, `out/build.log`, `out/size.log`;
вони і результати збірки не комітяться. SDK повідомляє про застарілий синтаксис
hex-літералів у власних Kconfig; це не зупинило конфігурацію або збірку.

## Межі перевірки

Успішна збірка та offline-перевірка образів не засвідчують запуск на платі.
Boot memory test, фактичні обсяги пам'яті та стартові логи на пристрої
в цьому етапі не перевірялися. ESP32 не підключали засобами розробки,
не прошивали, flash/eFuse не змінювали, serial monitor не запускали.
Апаратні тести потребують окремого дозволу.

Дослідницький `../AcousticLab` використано лише як джерело документації;
його HEAD залишився `9300c03599919457a8e04abeb361858b37f390c7`,
робоче дерево чисте до та після роботи. Джерела й адаптації наведено
в посібнику збірки. Моделі, алгоритми, аудіо та артефакти не переносилися.
Релізний тег, push та публікація не виконувалися.
