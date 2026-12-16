# Stage 20 — Classifier Foundation

Дата: 2026-12-16, Europe/Kyiv. Початковий чистий `main` містив прийнятий
Stage 19: `cb90091997b5ddc71af7fe49e60bb7384631d87d`.
Гілка: `codex/stage20-classifier-foundation`. Версія **0.5.0-dev**:
новий сумісний API; релізу чи тегу немає.

## Результат

Створено незалежний переносимий C-компонент `audio_classifier` з opaque
handle, конфігурованими input/class counts, create/process/get_result/destroy
та окремою таблицею backend callbacks. Синтетичний mock міститься тільки
в тестах. Збереження результату, invalidation після невдалого process,
cleanup після часткової ініціалізації та відмови визначені у
[контракті компонента](audio-classifier.uk.md).

Wrapper перевіряє NULL, нульові dimensions, переповнення size_t, точний
input count, output capacity, backend written і скінченність input/output.
Незаписані backend елементи виявляються через NaN перед process.
У process/get_result немає wrapper allocations; backend має власний контракт.
Для 522 float32 scores потрібно 2088 B payload, додатково opaque header
і allocator overhead; це розрахунок, не вимірювання heap ESP32.

Аудіопідсистема, Gain ×16 + Limiter, моделі, SDK/dependencies та апаратні
параметри не змінені. Основна minimal build не включає classifier/mock
(перевірено `build/project_description.json`), до live audio його не підключено.
Дослідницький репозиторій не змінювався; нових досліджень квантування немає.

## Перевірки

Відтворювані команди та prerequisites: [build](build.uk.md#перевірки-classifier-stage-20).

| Перевірка | Результат |
| --- | --- |
| Classifier, actual C + synthetic mock, MinGW GCC 13.1.0 | **8 груп PASS**, `-std=c11 -O2 -Wall -Wextra -Werror -Wpedantic` |
| Lifecycle для 1/3/522 класів | Create → empty result → process → повторні reads/process → destroy → повторний destroy; PASS |
| Некоректні аргументи | NULL, зайнятий handle, відсутні callbacks, zero/overflow dimensions, input 0/short/long, NaN/±Inf, мала output capacity; PASS |
| Backend faults | Create error/NO_MEM з/без context; process error, short/long written, NaN/±Inf, незаписаний score; invalidation/recovery/cleanup PASS |
| Ownership/пам'ять | Два незалежні handles, копіювання config/callback table, calloc failure; баланс wrapper/backend resources і відсутність wrapper allocations при process/read; PASS на host |
| Основна ESP-IDF 6.1.0 build + size | **PASS**, версія 0.5.0-dev, image 250925 B; без ESP32 |
| Окрема ESP-IDF classifier test build | **PASS**, actual classifier + synthetic harness скомпільовані й скомпоновані для ESP32-S3; без запуску на пристрої |
| Processing regression | **10/10 PASS** |
| Frontend regression | **5/5 PASS**, історичні frozen references |
| Pipeline regression | **6/6 PASS**, історичні локальні evidence |
| Service regression | **PASS**: 3 restart, 189 точних вікон, continuous limiter, no step allocations, fault injection |

Frontend/pipeline читають наявні історичні evidence, зокрема read-only
references сусіднього AcousticLab, відповідно до наявних тестів. Це не нові
апаратні або numerical research експерименти. Новий classifier test автономний
щодо моделей, datasets і цих historical artifacts.

Окрема ESP-IDF збірка `tests/classifier` компілює actual component і той самий
synthetic harness. Початкова спроба виявила відносний пошук `partitions.csv`
у каталозі тестового проєкту. Виправлено лише test defaults: шлях до кореневої
таблиці та stack 8192 B для harness; локальний SDKCONFIG перегенеровано.
Повторна збірка завершилася успішно; нерозв'язаних помилок перевірок немає.

## Файли та обмеження

Додано `components/audio_classifier/{CMakeLists.txt,audio_classifier.c,
include/audio_classifier.h}`, `tests/test_audio_classifier.py`,
`tests/classifier_harness.c`, `tests/classifier/` (CMake та test defaults),
`docs/audio-classifier.uk.md` і цей звіт. Оновлено README, build guide і version.txt.
Логи/build/host binaries містяться лише в ignored `out/stage20/` та `build/`.

Навченої моделі, production backend, DSP/inference числової точності, якості
класифікації, latency або ESP32 heap вимірювань немає. Backend — довірений
C-код; перевірки API не ізолюють out-of-bounds записи з порушенням контракту.
Компіляція ESP-IDF не є виконанням harness на ESP32. Пристрій не відкривали,
не прошивали; hardware tests не виконували.

Git: `git diff --check`, `git diff --cached --check` і перегляд усіх staged
файлів виконані. Перевірено 24 локальні Markdown-посилання; ignore conflicts
для tracked/new sources відсутні. Артефакти збірок не входять у staged diff.

Локальний коміт створюється після review staged diff; остаточний hash наведено
у фінальному повідомленні (без self-reference). Merge у main — після приймання;
push/tags/releases не виконуються.
