# Stage 23 — Resource Compatibility Review

Дата: 2026-12-16, Europe/Kyiv. Початковий чистий `main`: `f160a90`,
містить прийнятий Stage 22 `83815b7` і виправлення checksum reference
для різних line endings. Гілка: `codex/stage23-resource-review`.
Версія **0.6.0-dev** незмінна; це документаційна ревізія без релізу.

## Результат і джерела

Аудіосервіс і ESP-DL backend перевірені **окремо**. Сумісність їхнього
одночасного виконання за пам'яттю, scheduler і безперервністю PCM не
підтверджена. Виміряний Stage 22 process довший за hop500 ms та номінальний
DMA budget512 ms: наявні дані не обґрунтовують пряме синхронне підключення
YAMNet на кожен патч до поточного сервісу.

Джерела: [Stage 18](stage18-report.uk.md) / [метрики](stage18-validation.json),
[Stage 19](stage19-report.uk.md), [Stage 21](stage21-report.uk.md) /
[метрики](stage21-validation.json), [Stage 22](stage22-report.uk.md) /
[метрики](stage22-validation.json). Stage 19 узагальнює історичні аудіодані,
не додаючи нового фізичного вимірювання. Контракти:
[audio-service](audio-service.uk.md), [backend](classifier-backend-espdl.uk.md).
Нових експериментів, збірок, доступу до ESP32 чи дослідницького репозиторію
у Stage 23 не було; використано tracked звіти, JSON і вибрані поточні
CMake/defaults/manifest та джерела діагностики/стендів.

## Підсумкова таблиця ресурсів

Усі розміри — bytes. **HW** — історична телеметрія фізичної ESP32-S3;
**build** — linker/образ; **contract** — розмір payload або конфігурація.
Runtime delta — різниця free heap між фазами, включно з allocator overhead;
це не перелік усіх allocations і не вимірювання тимчасового peak.

| Показник / тип доказу | Audio STREAM, Stage 18/19 | CNN, Stage 21 | YAMNet, Stage 22 |
| --- | ---: | ---: | ---: |
| Статичні секції SRAM, build | DIRAM 60583 | DIRAM+IRAM 120655 | DIRAM+IRAM 120655 |
| Відомі static buffers, contract; уже входять у секції | service Raw+Processed 2048 | float input 24576 | float input 24576 |
| Runtime delta internal після start/create, HW | 137204 перший start; 137180 наступні | 133208 | 145920 |
| Runtime delta PSRAM після start/create, HW | 87896 | 1836 | 304400 |
| Додатково утримано першим inference, HW | не застосовується | 32 internal | 91840 PSRAM |
| Усталений runtime delta internal / PSRAM, HW | 137180 / 87896 після одноразового capture | 133240 / 1836 | 145920 / 396240 |
| Окреме утримання протягом процесу, HW | 24 internal після першого capture, джерело невідоме | registry 5096 internal | registry 5096 internal |
| Явні service PSRAM payloads, contract | PCM 62400 + output 24576 = 86976 | — | — |
| Internal planner budget, contract; не повне споживання | — | 131072 | 131072 |
| Модель, contract/ELF payload | немає | 16816 | 7563104 |
| Заморожені 8 inputs у Flash, contract/ELF payload | немає | 98304 | 98304 |
| App image / BIN, build | 250925 / 251040 | 1484133 / 1484256 | 9047617 / 9047728 |

Audio DIRAM: `.text`40343 + `.data`13288 + `.bss`6952. Джерело наводить
DIRAM, тоді як стенди — суму DIRAM+IRAM; прямий приріст static SRAM
за цими підсумками не визначаємо. Static sections, runtime heap і buffers
не можна повторно додавати як незалежні витрати. Test BIN включає model,
inputs, references і runtime, але не bootloader/partition table; це не
бюджет майбутнього production image. Велика модель у Flash не означає
такого самого розміру SRAM/PSRAM allocation.

### Free heap, largest blocks і lifetime minima

HW capability masks в усіх трьох застосунках: `INTERNAL|8BIT` та
`SPIRAM|8BIT`. Кожна пара нижче — **internal / PSRAM**, bytes.

| Фаза / метрика | Audio STREAM | CNN | YAMNet |
| --- | ---: | ---: | ---: |
| Free до першого STREAM / до runtime | 384175 / 8383016 | 335799 / 8384808 | 335799 / 8384808 |
| Largest у цій фазі | 286720 / 8257536 | 241664 / 8257536 | 241664 / 8257536 |
| Free після registry/rejected create | — | 330703 / 8384808 | 330703 / 8384808 |
| Free active / після inference | 246971 / 8295120 | 197463 / 8382972 | 184783 / 7988568 |
| Largest active / після inference | 172032 / 8257536 | 110592 / 8257536 | 98304 / 7864320 |
| Free після stop / destroy | 384151 / 8383016 | 330703 / 8384808 | 330703 / 8384808 |
| Largest після stop / destroy | 286720 / 8257536 | 241664 / 8257536 | 241664 / 8257536 |
| Lifetime minimum після STREAM / inference | 214940 / 8295120 | 163432 / 8382904 | 139896 / 7988568 |

Для YAMNet при create free184783/8080408, largest98304/7995392;
для CNN free197495/8382972, largest110592/8257536. Destroy повертає
екземпляр до baseline **після registry**, а не до початкового boot free.
Наступні inference не змінювали free snapshots; це не доказ відсутності
тимчасових allocations усередині ESP-DL.

WAV між STREAM у Stage 18 мав free246971/8099536,
largest172032/7995392; після DUMP/free повернувся released baseline.
PSRAM lifetime minimum8099536 зберігся в наступних STREAM, хоча їхній
поточний free був8295120. Low-water накопичується від boot, включає
попередні режими й rejected create; це не локальний inference peak.
Largest — найбільший доступний блок, а не сума вільної пам'яті чи гарантія
майбутнього виділення за іншого порядку allocations.

## Конфігурації та часові межі

Спільна основа: ESP32-S3 N16R8, CPU240 MHz, Flash16 MiB DIO80 MHz,
octal PSRAM8 MiB 80 MHz, ESP-IDF6.1.0. Ізольовані стенди застосовують
root defaults + свої defaults (main stack8192 B), ESP-DL3.3.17 commit
`e7eba2388d892a71d99c2c9baf3d8e5dbac0cf1a`, dl_fft0.8.0,
esp_new_jpeg1.0.2; debug optimization, greedy, single core.
Production minimal build використовує ESP-DSP1.8.2; classifier/backend/
ESP-DL виключені. Однакова плата не робить heaps різних образів спільним
вимірюванням; baseline, static buffers, залежності та stacks відрізняються.

| Застосунок | Навантаження / параметри | Історично виміряний час |
| --- | --- | --- |
| Audio STREAM | Live PCM24 → [96][64] FP32; window15600, hop8000; I²S активний | max frontend/FFT55.339 ms; max step74.779 ms, 12/35/12 s |
| CNN `tests/espdl` | 196 параметрів, 6144 inputs → 4 нейтральні outputs; input scale2⁻¹⁴, output2⁻¹⁶; `copy_parameters=true` | process mean16.9949 ms, 640 викликів / 4 lifecycle cycles |
| YAMNet `tests/espdl_full` | Standard W16A16, 6144 inputs → 521 sigmoid/LUT outputs; input scale2⁻¹², output2⁻¹⁴; `copy_parameters=false`, ваги у Flash | process min618.864, mean619.416542, median619.281, P95 619.322, max629.230 ms; 120 викликів / 3 cycles одного boot |

Обидва стенди отримують frozen integer fixtures через точні float multiples,
без capture/frontend; однакова кількість 6144 не підтверджує відповідність
живого frontend розподілу й семантиці входу моделі. CNN не є акустичним
класифікатором, Standard521 не є Extended522. Політика копіювання ваг і
графи різні: витрати CNN не можна масштабувати до YAMNet за числом параметрів.

Process включає wrapper, перевірки й float/integer conversions, виключає
refill, get_result, UART, idle delay та create/destroy. Це не чистий
`model.run()` і не прямий аналог історичних performance builds Stage 3/4.
Frontend Stage 18 виміряно під live capture; історичний PCM16 frontend
median42.235/max42.552 ms зі Stage 16, наведений Stage 19, має інші умови
й не замінює STREAM timing. Max step включає read/processing/copy/CRC,
але не окремий UART status/heartbeat. Окремі maxima не є одночасною
end-to-end вибіркою; сума latency не є новим фізичним вимірюванням.

## Невирішені обмеження сумісності

| Питання | Підтверджено / межа висновку |
| --- | --- |
| Спільна SRAM/PSRAM | Окремі lifecycle повертають heaps; одночасні allocations, fragmentation, stack peaks, конкуренція DMA/PSRAM/Flash не виміряні. Додавання deltas чи віднімання їх від чужого free не доводить придатності |
| Синхронний inference кожні 500 ms | Навіть min process YAMNet618.864 ms перевищує hop500 і DMA512 ms. Для незмінного single-caller шляху бюджет не підтверджено; фактичний overflow спільного застосунку не вимірювався. Короткий CNN process не доводить спільної сумісності |
| Lifecycle і керування | Сервіс без окремої задачі; довга робота/UART затримують читання DMA. Overflow завершує сесію, автовідновлення немає. STOP чекає read (timeout1000 ms), FFT і cleanup; 12.20–14.64 ms у Stage 18 — host спостереження, не worst-case SLA |
| Довготривала робота та відмови | Короткі сесії й стабільні snapshots, не endurance. Фізичні OOM/I²S/cleanup відмови не ін'єктували; host doubles не доводять поведінки обладнання. ESP-DL `run()` void, assert/abort і частина OOM не recoverable |
| Числова та модельна сумісність | CNN640 і YAMNet120 викликів exact до відповідних device references; YAMNet desktop mismatch185 LSB (0.01129150390625) лишається. Live recognition quality, Extended522, довільні графи та INT8 не підтверджені |
| Відтворюваність | Compact evidence у Git, raw captures/моделі/fixtures — ignored local artifacts; чистого checkout недостатньо для повторення старих numerical tests. Stage 23 hashes binaries повторно не перевіряє |

## Зміни та перевірки Stage 23

Додано лише цей звіт; функціональний код, конфігурації, моделі й контракти
не змінено. Оптимізацію, live integration та енергетичні вимірювання не
виконували. README versioning не вимагає зміни версії для цієї ревізії.

Перевірено ancestry Stage 22 у `main`, узгодженість deltas/timing із
компактними JSON, локальні Markdown targets та відсутність ignore conflict
для нового звіту. Виконано `git diff --check`, `git diff --cached --check`
та перегляд повного staged diff. Збірки й runtime-тести не запускали:
змінено лише документацію, завершені експерименти не повторювали.
Hash окремого локального коміту — у фінальній відповіді без self-reference.
`main` залишається на `f160a90`; merge — після приймання, push не виконано.
