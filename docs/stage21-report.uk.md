# Stage 21 — ESP-DL Backend Validation

Дата: 2026-12-16, Europe/Kyiv. Чистий початковий `main` містив прийнятий
Stage 20: `0a07772de875c391960cec3740e5a64f26473176`. Робоча гілка
`codex/stage21-espdl-backend`. Версія **0.6.0-dev**, без релізу/тегу.

## Реалізація та джерела

Додано окремий C++ компонент `classifier_backend_espdl` із C header,
без змін API або коду `audio_classifier`. Перевірки форми/type/count,
квантування input, single-core inference, деквантування output, ownership
і межі обробки помилок описані в [контракті backend](classifier-backend-espdl.uk.md).
У production застосунку компонент не використовується.

ESP-DL 3.3.17 зафіксовано на upstream commit
`e7eba2388d892a71d99c2c9baf3d8e5dbac0cf1a`, dl_fft 0.8.0,
esp_new_jpeg 1.0.2. ESP-IDF 6.1.0 і hardware defaults збережені.
Manifest і lock ізольованого стенда `tests/espdl` відділяють inference
залежності від основної minimal build. Початкове розташування manifest
у backend підтягувало ESP-DL навіть у minimal build: цю конфігурацію
виправлено до hardware test; остаточний `project_description.json`
основного застосунку виключає ESP-DL, classifier і backend.

Із дослідницького репозиторію (read-only, commit
`9300c03599919457a8e04abeb361858b37f390c7`) перенесено тільки контрольні
Stage 3 W16A16 model/inputs у ignored fixtures та компактний reference
JSON у Git. Шляхи, адаптації й SHA-256: [контракт backend](classifier-backend-espdl.uk.md#зафіксовані-джерела),
`tests/espdl/reference.json`. Це незмінна нейтральна CNN із 196 параметрами,
6144 inputs та 4 числовими outputs, без акустичних labels.
Hashes моделі й усіх 8 inputs перевірено також за фактичними ELF symbols.

## Перевірки

Фінальний фізичний прогін COM42: **PASS**, 640 exact reference inference
(8 inputs × 20 repeats × 4 lifecycle cycles), max error **0 LSB**.
Чотири додаткові recovery inference успішні. Відхилено некоректний
model argument, нерозпізнаний формат, negative budget і обидва dimension
mismatch; handle лишався NULL. Перевірено invalidation, повторний destroy,
повне повернення free heaps/largest blocks та heap integrity.

Виміряна пам'ять у bytes; усі чотири цикли мають однакові значення:

| Фаза | SRAM free / largest | PSRAM free / largest |
| --- | ---: | ---: |
| До runtime | 335799 / 241664 | 8384808 / 8257536 |
| Після shared registry та відхилених create | 330703 / 241664 | 8384808 / 8257536 |
| Create | 197495 / 110592 | 8382972 / 8257536 |
| Перший та наступні inference | 197463 / 110592 | 8382972 / 8257536 |
| Destroy | 330703 / 241664 | 8384808 / 8257536 |

Екземпляр після create: **133208 B SRAM + 1836 B PSRAM**, після першого
inference ще **32 B SRAM**, наступні виклики не збільшують зайнятий heap.
Усе це звільнено destroy. Shared runtime registry утримує окремі **5096 B
SRAM** протягом життя процесу; це не витік екземпляра. Planner budget
131072 B не є виміряним повним споживанням backend.
Lifetime minimum: internal 163432 B, PSRAM 8382904 B; включає boot,
create/error paths і не є ізольованим inference peak.
Static SRAM DIRAM+IRAM = **120655 B**, включно з тестовим float input
buffer 24576 B; це окрема від heap метрика. App BIN **1484256 B**,
image size **1484133 B**. Process mean **16.9949 ms** (640 викликів),
із перевірками wrapper та conversions, без get_result.

Перед прошиванням збережено всі зачеплені сектори: [0,1552384).
Початковий образ цих секторів відновлено з keep header і повним readback:
SHA-256 `c5777b7843af12e48bbccd0cb29404b1377af272c27e726b2a5e36bddafc4ef5`
до та після однаковий. Інші ділянки Flash не записувалися.
Компактна телеметрія: [validation](stage21-validation.json);
raw evidence/backup — ignored `out/stage21/reconnected-device/`.

Команди та prerequisites: [build guide](build.uk.md#перевірки-esp-dl-stage-21).

| Перевірка | Результат |
| --- | --- |
| Ізольований ESP-IDF 6.1.0 build | PASS; actual backend + frozen assets |
| Основний build + size | PASS; image size 250925 B, BIN 251040 B; inference компоненти виключено |
| ELF model/input hashes | Точний збіг з історичним Stage 3 |
| Host classifier regression | 8 груп PASS, actual C + synthetic faults/lifecycle/allocation balance |
| Host processing regression | 10/10 PASS |
| Host service regression | PASS, 3 restarts, 189 exact windows і fault handling |

## Межі

Початковий hardware прогін пройшов 160 exact inference, але assertion
про незмінний heap відразу після create виявив 32 B SRAM. Тимчасове
malloc/calloc/free трасування та ELF symbol lookup встановили шлях
`Gemm::forward → TensorBase::set_shape → operator new`: збільшення
місткості shape vectors при першому inference. Така сама різниця 32 B
є у Stage 3 `summary.json`, W16A16 initialized → complete (історична
додаткова перевірка, не нове дослідження). Фінальний стенд окремо
вимагає рівно 32 B першого inference, нуль подальшого приросту та повне
повернення до baseline після destroy; числові допуски незмінні.
Тимчасовий tracer не входить до фінальної збірки або Git.
Runner тепер негайно зберігає UART та виявляє Stage 21 panic/assert,
щоб діагностика не чекала timeout. Обидва діагностичні прогони
відновили початкову Flash з точним readback SHA-256.
Одна наступна спроба обірвалася під час backup через serial
`Access is denied`, COM42 зник; Flash write ще не починався. Після
повторного підключення плати фінальний прогін успішний. Користувач
повідомив про зависання ПК; його причину не встановлено. Важкий
addr2line більше не запускали; ELF symbols прочитано через pyelftools.

Контрольний граф не визначає якість класифікації звуків або придатність
великої моделі. Числовий hardware результат стосується W16A16; INT8,
інші графи, dual-core і довготривалий stress не є предметом цієї перевірки.
Збірка debug (`CONFIG_COMPILER_OPTIMIZATION_DEBUG`); час process включає
wrapper та float/integer conversions і не порівнюється безпосередньо
з історичним performance benchmark Stage 3.

Модель має бути довіреним повним артефактом: upstream loader не має
bounded input API. Runtime `run()` повертає void; upstream assert/abort
і частина OOM не є recoverable status. Власні error paths і cleanup
перевіряються окремо; повна fault isolation не заявляється.

Live audio integration, цільова навчена модель, нове квантування,
енергоспоживання й eFuse не входили у роботу. `audio_capture`,
`audio_processing`, `audio_frontend`, `audio_service`, Gain ×16 + Limiter
не змінені. Дослідницький репозиторій не змінювався.

Додано backend, `tests/espdl`, prepare/summarize tools, документацію;
спільний flash runner підтримує Stage 21. Бінарні assets, Flash backup,
build/cache і UART evidence залишаються тільки в ignored `out/stage21/`.
Чистий checkout потребує локальних frozen assets для відтворення стенда.

`git diff --check`, `git diff --cached --check`, review staged diff та
перевірку локальних Markdown links виконано; required sources не
приховані ignore rules. Невирішених відмов фінального стенда немає.

Остаточний локальний commit hash наводиться у фінальному повідомленні,
без self-reference. Merge у main можливий лише після приймання; push,
remote tags і releases не виконуються.
