# Stage 22 — Full-size Model Validation

Дата: 2026-12-16, Europe/Kyiv. Початковий чистий `main` містив прийнятий
Stage 21 `34c0ade`. Гілка `codex/stage22-model-validation`.
Версія **0.6.0-dev** збережена: змінено лише ізольований стенд і supporting
tools/docs, production firmware/API не змінені; реліз/тег не створюється.

## Результат і модель

На фізичній ESP32-S3 через COM42 підтверджено роботу незмінених
`audio_classifier` та `classifier_backend_espdl` із **повнорозмірною стандартною
YAMNet W16A16, 521 клас** зі Stage 4. Це не Extended 522 і не спеціалізована
модель; результат не підтверджує якість розпізнавання або придатність Extended.
ESP-DL **3.3.17**, commit `e7eba2388d892a71d99c2c9baf3d8e5dbac0cf1a`,
ESP-IDF 6.1.0 та hardware defaults збережені. Ваги у Flash,
`copy_parameters=false`, greedy budget 131072 B, single core, debug build.

Вхід — 6144 float із точних integer multiples 2⁻¹² у NHWC 1×96×64×1;
вихід — 521 sigmoid/LUT scores, scale 2⁻¹⁴. Незмінна модель **7563104 B**,
8 контрольних входів **98304 B**. Походження, адаптації та два references:
[контракт backend](classifier-backend-espdl.uk.md#контрольна-повнорозмірна-модель-stage-22),
[`reference.json`](../tests/espdl_full/reference.json). Запозичено лише
model/inputs та відповідні числові outputs; SHA-256 assets і чотирьох
історичних evidence files зафіксовані. Research commit
`9300c03599919457a8e04abeb361858b37f390c7`; репозиторій-джерело не змінювався.

## Перевірки та числові межі

**PASS**: 120 inference (3 lifecycle cycles × 5 repeats × 8 inputs),
усі 521 outputs кожного виклику точно збігаються з історичним **device**
reference Stage 4, max error **0 LSB**. Ще 3 recovery inference також
перевірено exact. Це один новий boot із трьома create/destroy, не три resets.
Історичний device reference підтверджено окремо за всіма 120 викликами
трьох Stage 4 captures; hash моделі й усіх inputs перевірено за фактичним ELF.

Відносно відповідного **desktop ESP-PPQ** reference max error **185 LSB**
(**0.01129150390625** score), як у Stage 4. Desktop/device bit-exact
критерій **не виконано**; допуск не розширювали, mismatch не приховували.
Новий wrapper/backend відтворює історичний device результат без додаткової
похибки. Причина історичної розбіжності всередині kernels не досліджувалася.

Відхилено NULL/invalid model arguments, negative budget та input/output
count mismatch (зокрема очікування 522 outputs для цієї 521-output моделі);
handle лишається NULL. До process результат недоступний. Перевірено
output capacity/sentinel, invalidation після неправильного count та Inf,
recovery, повторний destroy, NULL handle та heap integrity. Після першого
inference free heaps незмінні, після destroy free heaps і largest blocks
повертаються до baseline. Синтетична host-регресія з 522 класами збережена.

| Виконана перевірка | Результат |
| --- | --- |
| Ізольований ESP-IDF build | PASS, фактичні API/backend та frozen YAMNet |
| COM42 numerical/lifecycle | PASS до історичного device reference; desktop mismatch вище |
| ELF payload SHA-256/alignment | PASS, модель і всі 8 inputs |
| Основний incremental build + size | PASS, image 250925 B, BIN 251040 B |
| Production component inventory | ESP-DL, classifier та backend виключені |
| Host classifier | 8 груп PASS, actual C, faults/lifecycle/allocation balance |
| Host processing | 10/10 PASS |
| Host service | PASS, 3 restarts, 189 exact windows, fault handling |
| Python tools syntax | PASS (`py_compile`) |

## Виміряні метрики

`audio_classifier_process` включає wrapper, перевірки та float/integer
conversions; виключає refill, get_result, UART, idle delay, create/destroy.
Таймер — µs; перший виклик включено. За 120 викликами: min **618.864 ms**,
mean **619.416542 ms**, median **619.281 ms**, P95 **619.322 ms**,
max **629.230 ms**; total **74329985 µs**. P95 — linear percentile.
Це не чистий `model.run()` benchmark; пряме порівняння з performance build
Stage 4 некоректне. Нової оптимізації inference не виконували.

Усі значення пам'яті — фактичні bytes; три цикли мають однакові snapshots:

| Фаза | SRAM free / largest | PSRAM free / largest |
| --- | ---: | ---: |
| До runtime | 335799 / 241664 | 8384808 / 8257536 |
| Після shared registry / rejected create | 330703 / 241664 | 8384808 / 8257536 |
| Create | 184783 / 98304 | 8080408 / 7995392 |
| Перший та наступні inference | 184783 / 98304 | 7988568 / 7864320 |
| Destroy | 330703 / 241664 | 8384808 / 8257536 |

Екземпляр після create: **145920 B SRAM + 304400 B PSRAM** (delta free heap).
Перший inference утримує додаткові **91840 B PSRAM**, разом **396240 B PSRAM**;
наступні виклики не збільшують зайняті heaps. Destroy повертає ці allocations.
Shared runtime registry окремо утримує **5096 B SRAM** протягом процесу,
як у Stage 21. Planner budget не є загальним споживанням пам'яті.
Lifetime low-water: SRAM **139896 B**, PSRAM **7988568 B**; включає boot,
create/rejected paths і не є ізольованим inference peak або прямим
вимірюванням тимчасових allocations.

Static SRAM (DIRAM.used + IRAM.used) **120655 B**, зокрема static float
input buffer **24576 B**; це окрема від heap метрика. App BIN **9047728 B**,
image size **9047617 B**; включає модель, inputs, references та runtime,
не включає bootloader/partition table. Числа не є production image budget.

## Відновлення, артефакти та Git

Перед першим write збережено всі сектори `[0,9113600)` з урахуванням
`flasher_args.json` і округлення до 4096 B. Після тесту попередній вміст
відновлено з keep header і повним readback. SHA-256 до/після:
`bb38f5ea4700e48a2d701e69d201b9b615eb3c91634f2b80d52bbe4917ceb4d5`.
Інші ділянки Flash не записувалися. Компактні метрики:
[validation](stage22-validation.json). Backup, UART та esptool evidence —
ignored `out/stage22/device/`; build/fixtures/logs — `out/stage22/`.
Команди й prerequisites: [build guide](build.uk.md#перевірки-повнорозмірної-моделі-stage-22).
Чистий checkout потребує перелічених локальних historical assets.

Додано `tests/espdl_full`, prepare/summarize tools і цей звіт/validation;
оновлено runner Stage 22, ignore rules, README, build та classifier docs.
`audio_classifier`, backend, audio subsystem і production main не змінені.
Live audio, нове навчання/квантування, спеціалізована модель,
енергоспоживання та eFuse не входили до роботи.

`git diff --check`, `git diff --cached --check`, review staged files,
перевірку локальних Markdown links і required sources проти ignore rules
виконано. Невирішена числова межа — історичний desktop/device mismatch;
відмов фінального hardware/lifecycle стенда немає. Остаточний локальний
commit hash наводиться у фінальній відповіді без self-reference.
Merge у main — лише після приймання; push не виконано.
