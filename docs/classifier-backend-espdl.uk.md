# Backend ESP-DL — Stage 21

Окремий `classifier_backend_espdl` реалізує callbacks незалежного
[audio_classifier](audio-classifier.uk.md). Публічний C header не містить
ESP-DL типів; API wrapper не змінено. Основний застосунок не залежить від
backend, модель не підключена до frontend/service або живого аудіопотоку.

## Контракт

`classifier_backend_espdl()` повертає незмінну таблицю callbacks.
`audio_classifier_create()` отримує її та `classifier_backend_espdl_config_t`:
адресу/розмір довіреної незмінної моделі у Flash rodata, бюджет internal
arena й політику копіювання параметрів. Адреса вирівняна на 16 B, модель
живе до destroy; структура конфігурації потрібна лише протягом create.
`model_size` забезпечує лише базову перевірку мінімального розміру: loader
ESP-DL не приймає довжину. Це **не безпечний parser недовірених файлів**.
Повноту/походження артефакту забезпечує caller; стенд звіряє SHA-256
вихідних файлів і фактично скомпонованих ELF payloads.

Підтримано один input та один output, INT8 або INT16, per-tensor exponent,
додатні dimensions. Create перевіряє побудову моделі, кількість тензорів,
dtype, pointers, добуток dimensions і точний збіг element counts із
`audio_classifier_config_t`. Непідтриманий dtype/форма або mismatch
повертає BACKEND_ERROR через wrapper, handle залишається NULL.
Однакова кількість елементів не визначає семантику layout: caller передає
плоскі float у native layout моделі, без transpose/нормалізації.

Process квантує float без проміжного input buffer: scale = 2^exponent,
zero point = 0, half-up `floor(x / scale + 0.5)`, saturation до dtype.
Після single-core run вихід деквантується у float. Exponent обмежений
[-126,126]; нескінченний результат відхиляється. Softmax, class labels,
top-k і thresholding відсутні; семантику оцінок задає модель.
Wrapper перевіряє скінченність input та інвалідує результат після помилок.

Кожен context володіє `dl::Model`, її tensors належать runtime. Destroy
видаляє модель/context; wrapper звільняє scores. Невдалий create залишає
context придатним до cleanup wrapper. Збереження input/output pointers
відсутнє. У власному коді process немає allocations; поведінку runtime
виміряно на контрольному графі: Gemm розширює місткість shape
vectors (+32 B SRAM), наступні inference не збільшують зайнятий heap.
Vectors належать моделі та звільняються під час destroy; підтверджено
на COM42 у чотирьох lifecycle циклах, див. звіт Stage 21.
Це не гарантія відсутності тимчасових upstream allocations.
Всі виклики **між усіма екземплярами**,
включно з create, серіалізує caller через спільний upstream registry.

Власні невдалі `new (nothrow)` повертають NO_MEM. Неуспішна побудова —
BACKEND_ERROR. Частина upstream C++ allocations/assertions не повертає
recoverable status. `run()` повертає void; runtime/kernel abort не можна
перетворити на BACKEND_ERROR цим адаптером. Не заявляється повна
OOM/fault isolation або гарантоване виявлення внутрішнього kernel failure.
Підтримку довільних графів/INT8 тут не підтверджено фізичним тестом.

## Зафіксовані джерела

- [ESP-DL 3.3.17](https://github.com/espressif/esp-dl/tree/e7eba2388d892a71d99c2c9baf3d8e5dbac0cf1a/esp-dl),
  Git `e7eba2388d892a71d99c2c9baf3d8e5dbac0cf1a`; manifest тестового застосунку
  посилається на цей commit, lock стенда фіксує content hash.
  Застосунок, який використовує backend, має оголосити ці залежності
  у своєму manifest, як `tests/espdl/main/idf_component.yml`.
- dl_fft 0.8.0 та esp_new_jpeg 1.0.2 — незмінні залежності з досліду;
  ESP-IDF 6.1.0 збережено. Precompiled FBS loader є частиною upstream.
- Read-only джерело контрольних assets:
  `../AcousticLab/research/esp32s3_stage3_20261214/prepared/espdl-w16a16/`
  (`model.data`, `inputs.bin`) і `references/espdl-w16a16.json`,
  research commit `9300c03599919457a8e04abeb361858b37f390c7`.

Перенесено тільки незмінні 16816 B моделі, 98304 B входів у ignored
`out/stage21/fixtures/` і компактний tracked reference JSON.
Новий адаптер і стенд написано тут; використано документовані Stage 3
128 KiB planner budget, greedy, param_copy=true, single core.
Квантування, навчання або дослідження Stage 3–7 не повторювались.

Контрольна CNN: NHWC 1×96×64×1 → Conv/ReLU → depthwise/ReLU → mean →
dense, 4 нейтральні виходи; 196 параметрів. Це не акустичні класи.
Input exponent −14, output −16. Вісім заморожених integer inputs
перетворюються на точні float multiples scale, тому round-trip зберігає
історичні значення. Порівняння output виконується з нульовою похибкою LSB.

Команди: [build guide](build.uk.md#перевірки-esp-dl-stage-21).
Фактичні результати/пам'ять та обмеження: [звіт Stage 21](stage21-report.uk.md).

## Контрольна повнорозмірна модель Stage 22

`tests/espdl_full` використовує той самий backend без змін: 6144 float
у NHWC 1×96×64×1, scale 2⁻¹², 521 вихід sigmoid/LUT зі scale 2⁻¹⁴.
Це **стандартна YAMNet W16A16**, не цільова Extended 522. Ваги у Flash,
`copy_parameters=false`, internal budget 131072 B, greedy, single core.
Модель 7563104 B і 98304 B входів запозичені без змін із
`../AcousticLab/research/esp32s3_stage4_20261215/prepared/espdl-w16a16/`,
research commit `9300c03599919457a8e04abeb361858b37f390c7`.

Два еталони збережено в `tests/espdl_full/reference.json`: `expected` —
усі 521 integer outputs восьми inputs, ідентичні в 120 викликах трьох
історичних hardware captures; `desktop_expected` — відповідний Stage 4
ESP-PPQ reference. SHA-256 обох assets і чотирьох файлів evidence зафіксовані
там само. Генератор звіряє hashes та extraction outputs; ELF перевіряється
окремо. Raw logs, модель і inputs лишаються в ignored `out/stage22/`.
Історичні дані — вісім незмінних нейтральних контрольних log-mel патчів;
класи/labels, raw audio, datasets або research code не переносяться.
Нейтральність означає використання числових fixtures, а не синтетичність:
патчі походять з історичного Development evaluation Stage 4.

Порівняння з device reference має нульовий допуск; відома розбіжність із
desktop до 185 LSB обліковується окремо. Вона не є новим допуском і не
оголошується числовою еквівалентністю desktop. API/backend, Extended
контракт та production runtime збережені. Фактична перевірка цього графа
не підтверджує підтримку довільних графів або INT8.
Результати: [звіт Stage 22](stage22-report.uk.md); команди й prerequisites:
[build](build.uk.md#перевірки-повнорозмірної-моделі-stage-22).
