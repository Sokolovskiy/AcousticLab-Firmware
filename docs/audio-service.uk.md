# Безперервний аудіосервіс — Stage 24

## Live-класифікація 0.7.0-dev

`CLASSIFY START` явно запускає INMP441 → незмінний Gain×16+Limiter →
frontend → Extended522 W16A16 / ESP-DL3.3.17. Задача capture/frontend
працює на core0, окрема single-core inference задача — на core1.
Інтерфейси `audio_classifier` і backend незмінні. Після boot мікрофон
не запускається автоматично. WAV-транспорт є лише в окремому тестовому
проєкті, не в користувацькому live-інтерфейсі.

Сервіс і далі має одного caller: main виконує start, передає власність
capture-задачі для step/exchange/stop і повертає її після join. Сам сервіс
не створює задач. Logging сервісу виконується перед запуском задач або
після їх завершення. Active STATUS використовує snapshot live-контролера,
а UART Top5 виконується лише в main поза lock захоплення.

`audio_service_exchange_patch` обмінює вказівник на найновіший завершений
патч з disjoint caller-owned буфером точно6144 float. Повертає sequence
(від1 після кожного start) і timestamp початку frontend у boot µs.
Без готового патча повертає `ESP_ERR_INVALID_STATE`, без зміни вказівників.
Це timestamp обробки завершеного PCM-вікна, не апаратний ADC timestamp.

Використано рівно три заздалегідь виділені feature-буфери по24576B:
один належить сервісу, два — live-контролеру. Під mutex обмінюються лише
вказівники й metadata. Pending можна замінити новішим; processing буфер
незмінний до повернення inference. `replaced` рахує такі заміни окремо
від PCM losses. `cancelled` — відкинуті при STOP, `failed` — невдалі inference.
Після STOP: windows = inferred + replaced + cancelled + failed.
Результат також має один slot; `result_replaced` рахує його заміни до читання.

`CLASSIFY STATUS` повертає прогрес і snapshots free heap після inference;
окремі `audio_memory` поля показують current free/largest і lifetime minima.
`CLASSIFY STOP` припиняє capture, очікує поточний inference, очищає scores
та звільняє буфери тільки після завершення задач, які ними користуються.
Stack high-water marks виводяться при STOP у bytes за ESP-IDF.
Cleanup failure зберігає сервісні handles; повторний STOP дозволяє cleanup.
Діагностичні команди доступні лише після зупинки класифікації та cleanup.

Top5: rank, index, class name, незалежний score, sequence, inference_us і
age_us. Однакові scores впорядковано за зростанням index. Softmax, thresholds
і спеціальної логіки Drone немає. inference_us охоплює classifier/backend
process; age_us рахується від timestamp патча до читання результату main.
Частота результатів визначається фактичним inference; cadence500ms не є SLA.
При помилці pending scores скидаються, STOP очікує власників буферів.
Upstream abort/reset — провал апаратної перевірки.

Докази та межі: [Stage24](stage24-report.uk.md).

## Збережений STREAM-контракт Stage18

`audio_service` додає окремий потоковий режим основної прошивки 0.4.0-dev.
Він працює до явної зупинки або помилки. Тривалість не обмежена розміром
запису: повний PCM не накопичується. Діагностичний `START <frames>` / AUD5 /
WAV з попередніх етапів залишається окремим взаємовиключним режимом.

## Компоненти та власність

| Компонент | Відповідальність |
| --- | --- |
| `main` | Один caller; UART-команди, вибір STREAM або запису, heartbeat, stop після помилки |
| `audio_service` | Lifecycle, фіксоване вікно Processed PCM24, планування повних патчів, накопичувальний CRC ознак, стан і помилки |
| `audio_capture` | INMP441, I²S/DMA, settling 4096 samples, декодування лівого PCM24, лічильники read/overflow |
| `audio_processing` | Незмінний Gain ×16 + Limiter, стан між усіма блоками поточної сесії |
| `audio_frontend` | Незмінний PCM24 → FFT512/magnitude/64 mel/log-mel, єдиний власник ESP-DSP FFT |
| `audio_diagnostics` | Накопичувальні Peak/RMS/gain/rails/counters та heap snapshots |

Сервіс не створює окрему задачу: `app_main` серіалізує start → step → stop.
Під час синхронного FFT периферія продовжує захоплення в DMA 32 × 256
frames (номінально 512 ms). Виклик `step` читає 256 frames, обробляє limiter,
додає PCM до вікна та за потреби виконує frontend. UART перевіряється між
викликами. Це проста bounded-memory реалізація для поточного навантаження;
додаткові задачі потребуватимуть окремої оцінки scheduler та DMA budget.

## Межі патчів і пам'ять

Перший патч: samples [0,15600), наступні: [8000,23600), [16000,31600), …
Кожен патч містить 96 frontend frames за незмінного frontend hop160.
Application hop8000 дає новий результат приблизно кожні 500 ms після
першого повного вікна через 975 ms (плюс startup settling і час FFT).
Коли межа патча потрапляє всередину 256-sample блока, сервіс копіює
потрібну частину, виконує FFT, зсуває 7600 samples перекриття і додає
залишок блока. Limiter ніколи не викликається повторно для перекриття.

Кількість патчів: 0 для N < 15600, інакше `1 + floor((N-15600)/8000)`.
Зупинка відкидає неповний хвіст; padding немає. Поточний [96][64] float32
output використовують для CRC32, наступний патч його перезаписує.
Виведення feature tensors, inference або мережевого передавання немає.

Дві явні PSRAM-алокації: PCM-вікно **62400 B**, output **24576 B**.
Frontend workspace/FFT tables лишаються в internal SRAM, DMA — за наявною
конфігурацією capture. Статичні Raw/Processed блоки сервісу — разом 2048 B.
Обробка патчів не виділяє пам'ять. Кількість samples/patches — uint64.
Реальні allocator overhead, вільні/largest/min heaps: [звіт](stage18-report.uk.md).

## Lifecycle і відмови

Стани: `idle` → `starting` → `running`; збій step або cleanup → `fault`.
Start виділяє PSRAM, створює frontend, capture, запускає I²S зі settling.
Кожна сесія скидає limiter, вікно, CRC та статистику. Повторний start
до stop повертає `ESP_ERR_INVALID_STATE`.

Stop спочатку зупиняє I²S, знімає counters, видаляє capture, знищує frontend
і звільняє обидва PSRAM-буфери. Успішний stop повертає `idle`, повторний
stop безпечний. Остаточна статистика зберігається до наступного start.
Якщо stop/deinit драйвера відмовив, handles і буфери залишаються у сервісі,
стан — `fault`, новий STREAM або запис заборонено. `STOP` дозволяє повторити
cleanup; pointers не губляться. Init failure також виконує цей cleanup.

Read/processing/frontend error припиняє цикл; caller завжди викликає stop.
DMA/read counters перевіряються перед і після FFT: при втраті PCM сесія
завершується з помилкою, вікна через розрив не продовжуються.
Діагностика містить `error` (причина сесії) і `cleanup` (остання відмова
звільнення), FFT/step max latency, CRC та лічильники. Heap integrity
перевіряється під час статусу. Host fault injection перевіряє cleanup,
але не моделює всі фізичні відмови I²S.

## UART, 2 000 000 baud

У стані очікування команди завершуються LF:

| Команда | Дія |
| --- | --- |
| `STREAM\n` | Запуск безперервного аналізу |
| `STATUS\n` | Останній стан сервісу та статистика, heap/integrity |
| `STOP\n` | Idempotent stop або повтор cleanup після fault |
| `START <frames>\n` | Наявний діагностичний запис, 1..160000 samples |

Під час STREAM використовуються однобайтові `S` (stop) та `?` (status),
без LF. Інші байти ігноруються. Heartbeat кожні 320 блоків (номінально 5.12 s) підтверджує
прогрес до завершення сесії. Обмеження stop latency: поточний read
(timeout до 1000 ms), FFT, діагностика й cleanup; це не hard realtime SLA.
Після `Stream complete` та `Audio ready` знову доступні рядкові команди.
Під час запису залишаються попередні `S`, `DUMP` і `DISCARD`.

## Відтворення перевірки

Збірка й оригінальні регресії: [build.uk.md](build.uk.md).
`python tests/test_audio_service.py` компілює фактичний service і processing
із host doubles для capture/frontend/heap. Потрібен MinGW у PATH.

З явним дозволом на ESP32 та в активованому ESP-IDF середовищі:

```powershell
$env:PYTHONUTF8 = '1'
python tools/check_frontend_device.py --port COM42 --build build `
  --output out/stage18/device --stream-app
```

Output directory має бути новим. Wrapper зберігає перезаписувані сектори
Flash, прошиває production build, виконує 12/35/12 s ambient sessions і
WAV між першою та другою, відновлює Flash у finally з readback SHA-256.
Перевіряє результати до STOP, patch count, counters, stop latency,
незмінність active/released heaps та heap integrity. Тест не запускає
сторонніх звуків, вимірювання SPL/енергії чи запису eFuse.

## Актуальний стан після Stage 19

Підсумкові характеристики й межі перевіреної стабільності:
[звіт Stage 19](stage19-report.uk.md). Контракти вище залишаються чинними;
Stage 19 не змінює код, API чи апаратну конфігурацію.
