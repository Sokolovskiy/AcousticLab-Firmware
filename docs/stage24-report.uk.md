# Stage 24 — Extended 522 W16A16 і live-класифікація

Дата: 2026-12-16, Europe/Kyiv. Прийнятий Stage23/main: `e8b6214`.
Гілка: `codex/stage24-audio-classification`. Версія **0.7.0-dev**.

## Результат

На ESP32-S3/COM42 працює INMP441 → незмінні Gain×16 + Limiter → frontend
→ Extended522 W16A16 / ESP-DL3.3.17 → актуальний Top5 у локальній консолі.
Capture/frontend на core0, single-core inference на core1; вікно0.975s,
hop0.5s. Три feature-буфери передають найновіший патч без черги.
`CLASSIFY START`, `STOP`, `STATUS` мають явний lifecycle; boot не запускає
мікрофон. Діагностичні режими заблоковано під час класифікації.
Classifier/backend API, processing/frontend алгоритми й pinout збережено.

10-хвилинний безперервний прогін і три STOP/START пройшли: DMA overflow,
read errors, reset, невдалі inference — **0**, heap integrity PASS.
У довгому сеансі: **1206 вікон = 923 опубліковані результати + 282 заміни
pending + 1 скасоване при STOP**. Захоплено9661184 PCM samples;
кількість патчів збігається з формулою
повних перекривних вікон. Передавання результатів також має один
останній slot; у цьому прогоні замін результатів до читання не було.
STOP дочекався власників буферів, усі сеанси повернули однаковий free heap.
Робочу прошивку залишено на платі; після перевірки класифікацію зупинено.

## Модель і числова перевірка

Read-only джерело `../AcousticLab`, commit
`9300c03599919457a8e04abeb361858b37f390c7`. Перенос Stage4 адаптовано
в `tools/stage24_model.py`: ті самі backbone/SAME padding/BatchNorm,
Dense(522), незалежні sigmoid. Оригінальні H5 завантажено строго;
додано лише збережену Drone column, без навчання. Збережено всі indices,
MID і назви; Drone — index521 / `custom:drone`.

Усі 522 виходи на 336 однакових frozen патчах проти чинної Extended FP32
TFLite, `atol=2e-5`, `rtol=2e-4`:

| Граф | Max absolute error | Результат |
| --- | ---: | --- |
| Keras | 0.000002562999725341797 | PASS |
| PyTorch | 0.000003218650817871094 | PASS |
| ONNX | 0.000002920627593994141 | PASS |

Виконано лише ESP32-S3 W16A16 PTQ: ESP-PPQ1.3.16, pinned gitSHA Stage4,
192 frozen calibration patches. На 144 evaluation patches desktop PTQ
проти FP32: max error0.12741297483444214; порядок Top5 змінився на102 патчах.
Input clipping0%; [saturation](stage24-saturation.json) фіксує 2 prequant
clipping events із884736 значень одного activation call site. Instrumented
outputs exact до початкового reference. Boundary occupancy не є clipping;
вимірювання стосується desktop quantization, не device kernel internals.

Actual serialized input: INT16 NHWC1×96×64×1, exponent−12; output1×522,
exponent−14. Модель **7565184B**, ваги у Flash, greedy budget **131072B**.
Payload моделі перевірено побайтово в ELF numerical/WAV/production образів;
контрольні inputs і WAV PCM також звірено. SHA256, layout, tools та ліцензії:
[manifest](stage24-model-manifest.json). Модель, ONNX, масиви й WAV — ignored
`out/stage24/`; чистий checkout потребує перелічених локальних джерел.

### Причина 185LSB

[Числові докази](stage24-numerical-analysis.json): перша Conv має
3/49152 розбіжностей desktop float32 accumulation проти integer kernel,
max1LSB. Незалежне double-накопичення цієї Conv збігається з платою exact.
Перед sigmoid logits відрізняються до10LSB при exponent−5. Фактична sigmoid
реалізована nearest-neighbor LUT step32 (2049 entries).

Для sample3/class444: desktop logit−4.53125 вибирає LUT−5 →110LSB;
device logit−4.5 вибирає LUT−4 →295LSB. Різниця одного logit LSB перетинає
межу LUT і дає **185 score LSB**. Застосування цієї LUT до device logits
точно відтворює всі4176 scores. Допуски не змінювали, модель/runtime не
підміняли. Повна заміна TorchExecutor на float64 не дає bit-exact емулятора
(контроль: max15LSB у logits); exact пошаровий доказ охоплює першу Conv.

Ізольовано виконано 120 inference / 3 create-destroy цикли з повторюваними
522 outputs і heap integrity. Пізніший незалежний boot відтворив усі120×522
початкові device outputs exact. Обидва references окремо збережено в
[`reference.json`](../tests/espdl_extended/reference.json): device/reference
max185LSB лишається явним; Drone має max0LSB на цих восьми входах.
Перші521 outputs точно відтворюють історичний Stage22 device reference.

## Апаратні функціональні перевірки

WAV Speech/clock_alarm/rain пройшли actual processing/frontend та ESP-DL
на платі: [джерела, адаптації й ліцензії](stage24-wav-manifest.json),
[усі Top5](stage24-wav-validation.json). Frontend54.923–55.190ms,
inference619.656–630.170ms. Speech: rank1 Speech0.99749756;
rain: rank1 Rain0.2689209. Clock alarm: rank1 Drone0.98199463 — scores
не є сертифікованою якістю розпізнавання або Drone detection.

Під час live-прогону користувач підтвердив мовлення, дизельний мотор і
птахів. Репрезентативний результат вибрано посередині приблизного часового
інтервалу, визначеного повідомленнями; тривалість мотора не надано,
для нього використано останні15s перед повідомленням про завершення.
[Live Top5 та метрики](stage24-live-validation.json) зберігають усі п'ять
scores кожного прикладу, без вибору за найкращим очікуваним класом:

| Звук за повідомленням користувача | Вікно | Фактичний Top5, scores |
| --- | ---: | --- |
| Мовлення | 220 | Speech .95258; Drone .73108; Television .01801; Narration .00671; Inside small room .00671 |
| Дизельний мотор | 289 | Drone .5; Vehicle .26892; Engine .26892; Medium engine .26892; Idling .26892 |
| Птахи | 591 | Animal .73108; Wild animals .5; Bird .5; Bird vocalization .5; Chirp/tweet .26892 |

Це функціональні приклади через реальний мікрофон, без каліброваного SPL,
точних акустичних меж чи сертифікації всіх522 класів. Пороги, softmax і
спеціалізовану Drone-логіку не додавали.

## Спільні latency та пам'ять

Довгий сеанс, 923 опубліковані результати; ms, P95 linear percentile:

| Метрика | Min | Median | P95 | Max |
| --- | ---: | ---: | ---: | ---: |
| Classifier process | 634.133 | 636.632 | 656.178 | 658.714 |
| Вік результату від початку frontend | 769.855 | 989.875 | 1275.882 | 1289.707 |
| Host UART інтервал результатів | 510.846 | 686.244 | 711.698 | 793.892 |

Live frontend max74.988ms, service step max97.508ms. Process включає
wrapper/conversions, виключає get_result/UART. Age починається від frontend
timestamp, не ADC; host intervals включають read batching. Межі age не
накопичувалися; cadence500ms не вимагався. Окремий Extended benchmark:
618.998–629.436ms, не історичні619ms Standard521.

Усі значення нижче — bytes; masks INTERNAL|8BIT / SPIRAM|8BIT:

| Фаза / метрика | Internal | PSRAM |
| --- | ---: | ---: |
| Boot free / largest | 352999 / 258048 | 8383016 / 8257536 |
| Після inference, 58 warmed status snapshots | 47895 | 7849720 |
| Current free під час довгого сеансу | 47851–47895 | 7849720 |
| Largest active | 31744 | 7733248 |
| Lifetime minima наприкінці boot | 44424 | 7849720 |
| Після STOP, однаково в усіх4 сеансах, free / largest | 347879 / 258048 | 8383016 / 8257536 |

Warm per-session delta free: **299984B internal + 533296B PSRAM**.
5120B internal утримано після першого start протягом boot; подальшого
зростання немає. Це агреговані delta/snapshots, не перелік allocations і
не inference peak. Lifetime minima включають попередні короткі сеанси.
Явні feature payloads73728B та PCM62400B входять у runtime delta.
Stack high-water наприкінці довгого сеансу: capture4972B, inference6420B
із8192B кожен; main stack8192B задано конфігурацією, його high-water не вимірювали.

Build: DIRAM87047B + IRAM16384B = **103431B static SRAM**, окремо RTC60B.
Image9003977B, BIN9004096B; це не heap. Planner128KiB не є повним RAM budget.

## Зміни, перевірки та обмеження відтворення

Змінено service exchange API, додано `main/live_classifier.*`, model embedding,
UART-команди, pinned production dependencies, тести й supporting tools.
Оновлено README, [build](build.uk.md), [service contract](audio-service.uk.md).
Host: processing10/10, frontend5/5, pipeline6/6, classifier8 груп, service,
live concurrency/fault/restart/metadata/accounting — PASS. Збірки numerical,
WAV і production — PASS. Штатні діагностичні команди відхиляються під час live.

Перед writes збережено зачеплені сектори. Numerical/WAV tests завершено
restore з SHA256 readback. Первинне читання921600 мало неповний transport
block; повторне460800 підтвердило restore. Один trace-запуск завершився
assert через стару назву tensor після exporter fusion: це зафіксований
FAIL; після виправлення serialized name тест пройшов, Flash відновлено.
Усі журнали/backup/state збережено в ignored `out/stage24/`.
Production backup9072640B збережено; working image лишено після успіху.

Re-export може змінювати порядок serialized tensors/binary hash; у діагностиці
звірено форми, exponents і parameter bytes, а на платі використано лише
початковий payload із manifest. Повної host bit-exact емуляції всіх kernels
немає; device/desktop та PTQ/FP32 різниці наведено явно. Нового навчання,
змін дослідницького repo, eFuse, merge чи push не було.

PPQ під час діагностики нормалізував локальний ONNX in place: початковий
SHA збережено в manifest, поточний SHA оновлено після повторного PASS
усіх336×522 FP32 outputs з тими самими допусками. Діагностичний інструмент
тепер використовує окрему копію ONNX. ESP-DL payload не змінювався.

Виконано Git diff/check і staged review, зокрема перевірку generated references
та SHA256. Hash єдиного локального коміту — у фінальній відповіді.
