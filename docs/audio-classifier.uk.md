# Контракт audio_classifier — Stage 20

Незалежний синхронний C-компонент без залежності від capture, frontend,
service, ESP-DSP або конкретного inference runtime. Публічний контракт:
[`audio_classifier.h`](../components/audio_classifier/include/audio_classifier.h).
Тренованої моделі та production backend немає. Mock існує лише у
[`classifier_harness.c`](../tests/classifier_harness.c); дослідницький код не переносився.

Stage 21 додає окремий [ESP-DL backend](classifier-backend-espdl.uk.md)
і контрольну нейтральну модель лише в ізольованому стенді. API та
реалізація цього wrapper збережені; production audio integration відсутня.
Stage 22 перевіряє ці ж незмінні API/backend на стандартній YAMNet W16A16
із 521 виходом: [звіт](stage22-report.uk.md). Це окремий тестовий застосунок;
контракт Extended 522 не змінено.

## Дані та API

`audio_classifier_config_t` задає ненульові `input_values` та `class_count`.
Розміри — кількість `float`, не байти; добутки перевіряються на переповнення
`size_t` до виділення пам'яті. 522 не є спеціальною межею чи фіксованою
архітектурою моделі. Фактичний максимум обмежений адресним простором і пам'яттю.

| Виклик | Поведінка |
| --- | --- |
| `create(config, backend, argument, &handle)` | Вимагає `handle == NULL`; копіює конфігурацію й таблицю callbacks, виділяє власний буфер оцінок, створює backend context |
| `process(handle, input, values)` | Приймає рівно `input_values` скінченних float; синхронно викликає backend; вимагає рівно `class_count` скінченних оцінок |
| `get_result(handle, scores, capacity, &written)` | Копіює останній успішний результат; capacity ≥ class_count, written обов'язковий; решта output незмінна |
| `destroy(&handle)` | Звільняє backend і wrapper, встановлює NULL; повторний destroy і NULL безпечні |

Input запозичений тільки на час `process`. Wrapper не нормалізує дані,
не виконує frontend, softmax, top-k чи thresholding. Layout input, порядок
класів і значення оцінок (наприклад logits або probabilities) визначає
конкретний backend; сума 1 та діапазон [0,1] тут не вимагаються. Відповідність
форми/типу майбутній моделі має перевірити її backend під час create.

До першого успішного process результат недоступний. **Кожна** спроба process
з чинним handle скидає попередній результат, навіть при некоректному input.
Помилка backend, неправильний written або NaN/Inf залишають результат
недоступним. Перед backend output заповнюється NaN, щоб виявити незаписані
елементи навіть при заявленому повному written. Після наступного успішного
process результат знову доступний; повторне читання його не споживає.
Помилка get_result не скидає результат; written встановлюється в 0, output
не змінюється. Output та written мають бути неперекривними валідними буферами.

## Backend, ownership та помилки

Backend реалізує три callbacks `create/process/destroy`. Таблиця копіюється,
функції мають лишатися доступними до destroy. `argument` запозичений для
create; будь-який довший строк життя даних має бути окремо узгоджений із
конкретним backend. Context належить екземпляру; глобального singleton немає.
Навіть при помилці create backend повинен залишити context NULL або придатним
для destroy: wrapper викликає cleanup для ненульового context. При успіху
NULL context дозволений для stateless backend; destroy повинен це підтримувати.
Destroy не повертає помилок і має звільнити всі свої ресурси.

Backend зобов'язаний дотримуватися capacity, записати всі оцінки та written,
не змінювати input і не утримувати input/output pointers. Це довірений C-код:
wrapper перевіряє заявлені розміри/значення, але не ізолює незаконні записи
backend поза буфером. C API також не може перевірити фактичну довжину
переданої caller пам'яті, dangling pointers або використання копії handle після destroy.

| Статус | Значення |
| --- | --- |
| `OK` | Операція завершена |
| `INVALID_ARG` | NULL обов'язкового аргументу, зайнятий out handle, нульові/переповнені dimensions, неправильний input count, нескінченний input, мала output capacity |
| `INVALID_STATE` | Немає успішного результату після останньої спроби process |
| `NO_MEM` | Відмова calloc wrapper або NO_MEM від backend create |
| `BACKEND_ERROR` | Інша помилка backend create, будь-яка помилка process, неправильний written або нескінченний/незаписаний output |

При помилці create початковий NULL handle не змінюється. Виклики одного
екземпляра, включно з get_result/destroy, серіалізує caller; внутрішніх locks
немає. Різні екземпляри незалежні, якщо це дозволяє конкретний backend.

## Пам'ять та межі перевірки

Wrapper виконує один calloc під час create: `sizeof(audio_classifier_t) +
class_count * sizeof(float)` байтів payload без allocator overhead. Для 522
класів самі scores займають **2088 B**; розмір opaque header залежить від ABI.
Input не копіюється і не зберігається. Process/get_result/destroy не виділяють
wrapper пам'яті; backend сам визначає власні allocations. Результат копіюється
лише на запит get_result. Вимірювань heap, largest block, low-water, latency
або якості класифікації на ESP32 у Stage 20 немає.

Синтетичні тести перевіряють API та fault handling, а не акустичну якість.
Команди збірки й host-тестів: [build](build.uk.md#перевірки-classifier-stage-20).
Інтеграція з [audio_service](audio-service.uk.md) лишається майбутньою роботою.
