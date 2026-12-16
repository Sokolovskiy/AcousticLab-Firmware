# Stage 14 — апаратний запуск

Дата: 2026-12-16, Europe/Kyiv. Гілка: `codex/stage14-hardware-bring-up`.

## Результат

Базовий застосунок Stage 13 успішно запущено на фізичній ESP32-S3 N16R8
через COM42. Flash і PSRAM ініціалізуються з очікуваними обсягами;
штатний boot memory test проходить. Після додавання діагностики largest
free block перевірено три перезапуски остаточного образу. Базову прошивку
`0.1.0-dev` із цією діагностикою залишено на платі.

## Початковий стан та середовище

- `git status --short` перед роботою: порожній, робоче дерево чисте.
- Фінальний коміт Stage 13: `3248f71bd8ddf15afdd477ce028c598b4b0f3fee`
  (`feat: establish ESP32-S3 firmware foundation`). Початкова гілка:
  `codex/stage13-firmware-foundation`.
- Windows / PowerShell; ESP-IDF 6.1.0, SDK commit
  `fff9895c82d744c7237be8847347bdd1b07c6643`; esptool 5.6.0.
- COM42: USB-Enhanced-SERIAL CH343, VID:PID `1A86:55D3`.
  ESP32-S3 QFN56 rev. v0.2, crystal 40 MHz, embedded PSRAM 8 MB (AP, 3.3 V).
- Flash ID: manufacturer `68`, device `4018`, 16 MB; драйвер визначає `boya`.
  Secure Boot і Flash Encryption вимкнені за read-only `get-security-info`.
- Консоль UART0 GPIO43/GPIO44, 115200 8N1; передавання esptool 921600 baud.
  CPU 240 MHz, Flash DIO 80 MHz, octal PSRAM 80 MHz.

## Повна резервна копія до запису

Локальний файл (не входить у Git, може містити попередні дані пристрою):
`C:\Projects\AcousticLab-Firmware\out\stage14\flash-before-stage14.bin`.

- Діапазон: `[0x00000000, 0x01000000)`, рівно **16 777 216 байтів**.
- Читання завершилося успішно за 210,4 с.
- SHA-256: `f2082815d600334f499db7bcc39b9e934a44fb52ecc05b900926d4dc41862244`.
- **До першого запису** виконано `verify-flash` всього діапазону;
  результат: `Verification successful (digest matched)`.
  esptool порівнює MD5 вмісту Flash із файлом; SHA-256 вище окремо
  ідентифікує збережений файл. Контрольний запис/відновлення не виконувалися.
- Образ охоплює bootloader, partition table, усі розділи та невикористану
  область Flash. Він не є резервною копією eFuse.

Команди виконувалися після активації середовища з `docs/build.uk.md`:

```powershell
python -m esptool --chip esp32s3 --port COM42 --after no-reset flash-id
python -m esptool --chip esp32s3 --port COM42 --after no-reset get-security-info
python -m esptool --chip esp32s3 --port COM42 --baud 921600 --after no-reset read-flash 0 0x1000000 out/stage14/flash-before-stage14.bin
python -m esptool --chip esp32s3 --port COM42 --baud 921600 --after no-reset verify-flash 0 out/stage14/flash-before-stage14.bin
```

## Прошивання та метод перевірки

1. Виконано `idf.py build` для чистого Stage 13. Збережено окремі копії
   app, bootloader і partition table в `out/stage14/stage13-*.bin`.
   SHA-256 app: `8da266be0ba3234927e0bdec11288b31c09270755d0a85b4c4f243de917bbc55`.
2. Після перевірки backup записано ці три образи за адресами `0x0`,
   `0x8000`, `0x10000`, із `--flash-mode dio --flash-size 16MB --flash-freq 80m`.
   Для кожного запису esptool підтвердив `Hash of data verified`.
3. Через pyserial відкрито COM42 з DTR/RTS=false, очищено вхідний буфер,
   виконано `esptool.reset.HardReset` (імпульс EN через RTS) та записано
   30 секунд UART. Незмінений Stage 13 пройшов усі стартові перевірки.
4. До `system_info_log()` додано тільки два виклики
   `heap_caps_get_largest_free_block()` у новому рядку логування для internal
   та PSRAM з тими самими capability masks, що й вільний heap.
   Конфігурацію плати, partition table і версію `0.1.0-dev` не змінено.
5. Виконано `idf.py build`, `idf.py size`, потім
   `idf.py -p COM42 -b 921600 flash`. Перевірки записаних образів успішні.
   Розмір остаточного app `.bin`: 160 768 B; `idf.py size`: 160 657 B без padding.
   SHA-256 app: `6e1d2763775c93a2b26ef17ecc254c25a36ec3d3c1d73ce7a88df6591ada0afc`.
6. Після прошивання виконано ще три окремі HardReset через EN/RTS.
   Після кожного записано 30 секунд UART без команд до застосунку.
   Це перевірка перезапуску через EN, а не фізичного від'єднання живлення.

Повні стартові логи зі збереженням усіх рядків, нормалізованими закінченнями
рядків і без ANSI-кодів: [Stage 13](stage14/stage13-boot.txt),
[перезапуск 1](stage14/stage14-reset-1.txt),
[перезапуск 2](stage14/stage14-reset-2.txt),
[перезапуск 3](stage14/stage14-reset-3.txt).
Машиночитані метрики, перевірки та SHA-256: [results.json](stage14/results.json).
Ці діагностичні свідчення збережено в Git у межах прямого завдання Stage 14;
повний Flash backup, бінарні образи й сирі локальні артефакти не комітяться.

## Результати та пам'ять

В усіх чотирьох записах є рівно один ROM boot, `SPI SRAM memory test OK`,
правильні обсяги Flash/PSRAM, `AcousticLab foundation ready` і штатне
`Returned from app_main()`. За кожні 30 секунд немає ERROR, panic, abort,
brownout, watchdog або повторного boot. Ready остаточного образу: 782 мс
за часовою міткою ESP-IDF.

| Запуск | Flash, B | PSRAM фізична, B | Вільний internal heap, B | Вільна PSRAM, B | Largest internal, B | Largest PSRAM, B | Статус |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| Stage 13 без змін | 16777216 | 8388608 | 393887 | 8386308 | Не логувався | Не логувався | PASS |
| Остаточний образ, reset 1 | 16777216 | 8388608 | 393887 | 8386308 | 294912 | 8257536 | PASS |
| Остаточний образ, reset 2 | 16777216 | 8388608 | 393887 | 8386308 | 294912 | 8257536 | PASS |
| Остаточний образ, reset 3 | 16777216 | 8388608 | 393887 | 8386308 | 294912 | 8257536 | PASS |

Показники зняті під час `app_main()` до ready, до звільнення стека main task.
Internal heap означає доступну SDK внутрішню byte-addressable пам'ять
(`MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT`), включно з придатними для heap
внутрішніми регіонами; це не повний фізичний обсяг SRAM чипа.
PSRAM heap виміряно з `MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT`.
Largest free block — найбільша доступна суцільна алокація за цими masks.

Штатний boot memory test ESP-IDF перевіряє патерн у mapped PSRAM із кроком
32 байти та пропускає зарезервовані області; він не є вичерпним тестом
кожного біта SRAM/PSRAM або тривалим stress test.

## Файли, перевірки та обмеження

- Код: `components/system_info/system_info.c` — largest free block у стартовому логу.
- Документація: `README.md`, `docs/build.uk.md`, цей звіт.
- Свідчення: `docs/stage14/*.txt`, `docs/stage14/results.json`.
- Локально: `out/stage14/` містить Flash backup, сирі UART `.log`, JSON
  кожного запуску, скрипт `capture_boot.py`, логи читання/верифікації,
  прошивання, збірки й size. Цей каталог ігнорується Git.
- `idf.py build`, `idf.py size`, апаратні перевірки — PASS.
  `git diff --check`, `git diff --cached --check`, перегляд staged diff
  і перевірку ігнорування потрібних файлів виконано перед комітом.
- eFuse не змінювали; повного стирання Flash не виконували.
  Нейромережі, аудіообробку, I²S і вимірювання енергоспоживання не додавали.
  `../AcousticLab` не читали й не змінювали в цьому етапі.
- Успіх стосується цієї плати, цього образу й трьох 30-секундних вікон
  після EN reset; довготривала робота та cold power cycle не перевірялися.
- Створено окремий локальний коміт Stage 14; його hash наведено у фінальному
  повідомленні та можна отримати через `git log -1 --format=%H` на цій гілці.
  Push, теги й публікацію релізу не виконували.
