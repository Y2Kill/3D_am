# T-083. Аудит: задания, ресурсы, журналы, реестр команд, основа

**Исполнение:** по `AGENTS.md` в ветке `codex/T-083`.

**Статус:** done (принята 2026-12-15) · **Веха:** укрепление перед M5 (итог аудита T-061) · **Когда:** до M5 (центр заданий и реестр команд GUI строятся на этом коде) · **Основание:** [отчёт 10](../reports/10_audit_before_M5.md), разделы 3 и 5; ADR-0015, ADR-0032, T-026, T-027, T-040; ТЗ §10.10 (К-68)

**Модель Codex:** GPT-6.2, High. Новый чат на задачу.

## Зачем

Независимый аудит T-061 нашёл в этой области 17 находок (с повторами сеанса B). Подробности каждой — нарушенный контракт, ожидание, факт, доказательства, воспроизведение, направление исправления — в исходном отчёте под тем же ID. Серьёзность — после пересмотра управляющим (отчёт 10, раздел 3).

## Находки

| ID | Класс | Серьёзность | Место (база `76e65da`) | Подробности |
|---|---|---|---|---|
| A6-001 | defect | high | `src/jobs/executor.cpp, ExecutorState::run / shutdown, lines:` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-002 | defect | high | `src/services/match/image_features.cpp, FeatureJob::run, line` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-003 | defect | high | `src/jobs/executor.cpp, ExecutorState::control, lines: 638–68` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-004 | defect | high | `src/jobs/executor.cpp, ExecutorState::run, lines: 514–528` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-005 | defect | medium | `src/jobs/executor.cpp, ExecutorState::shutdown / run, lines:` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-006 | defect | medium | `src/application/common/library_service.cpp, run_jobs / JobSe` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-007 | defect | medium | `src/jobs/resources.cpp, ResourceManager::acquire, lines: 145` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-009 | defect | medium | `src/automation/command_registry.cpp, CommandRegistry::invoke` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-010 | defect | medium | `src/foundation/log.cpp, error_json / serialize, lines: 126–1` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-012 | risk | medium | `src/foundation/paths.cpp, windows_node_data, lines: 195–209,` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-013 | risk | medium | `src/application/common/logging.cpp, quota, lines: 55–100` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-014 | risk | medium | `src/application/common/logging.cpp, FileLog::emit / open_fil` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-015 | risk | medium | `src/application/common/diagnostics.cpp, export_diagnostics, ` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-016 | risk | medium | `src/automation/command_registry.cpp, CommandRegistry::invoke` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-017 | risk | medium | `src/storage/db/job_store.cpp, StateJobStore::remove_finished` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-008 | defect | low | `src/jobs/executor.cpp, ExecutorState::report / launch, lines` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-011 | defect | low | `src/foundation/text_encoding.cpp, text::encode, lines: 173–1` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |

Номера строк в отчётах относятся к `76e65da`. Перед правкой исполнитель сверяет их с текущим `main`.

## Решения управляющего

- **A6-004** (`std::terminate` при исключении, пока второй поток ещё `joinable`) — сначала: это падение процесса, а GUI держит исполнитель всё время работы.
- **A6-001, A6-002, A6-003, A6-005, A6-006** — состояния заданий после остановки и отмены: родитель и дети не расходятся, отмена повторяема, `jobs show` не теряет итог. Тесты с настоящим процессом по образцу T-037.
- **A6-009, A6-016** — реестр команд не пропускает исключения наружу и учитывает атрибуты `dangerous`/`scriptable`. На этом реестре будет строиться GUI (ADR-0044 п. 8), поэтому правила фиксируются тестами.
- **A6-010** — обрезка строк журнала не нарушает схему записи: обрезаются только свободные тексты, а значения из перечислений не обрезаются никогда.

## Общие правила (отчёт 10, раздел 5)

1. **Сначала воспроизведение.** Для каждой находки — тест, который падает на текущем коде. Для рисков, где падение требует отказа питания или гонки ОС, — тест с внедрённым сбоем (образец T-036) или обоснование, почему тест невозможен.
2. Затем исправление и тот же тест, но уже зелёный.
3. **Отклонение допустимо**, если находки нет: это доказывается тестом или ссылкой на код и контракт.
4. Опубликованные контракты (схема 1.0, golden ZIP, `backup.v1`, планы v1–v6, `match-result.v1`, `relations.v1`, `lookup-result.v1`) не меняются. Если без этого нельзя — остановка по п. 4 `AGENTS.md`.
5. Находку, которая оказалась частью другой области, исполнитель не правит здесь. Он записывает её в отчёт с указанием задачи (T-078…T-084, T-062…T-065).
6. Тесты-воспроизведения получают `RecordProperty("req", ...)` по требованию, которое нарушала находка (если оно есть в `acceptance_matrix.md`), и имя с ID находки в комментарии.

## Результат и критерии приёмки

1. В отчёте задачи — таблица «находка → тест → исход (исправлено / отклонено / перенесено) → коммит».
2. Все тесты-воспроизведения зелёные, существующие тесты не ослаблены.
3. Обязательные прогоны по `AGENTS.md`: Windows и Linux (WSL). Повтор ×10 новых тестов, если в них есть процессы или потоки.
4. Опубликованные контракты не изменились: golden ZIP, `schema_check`, `golden_regen_check`, побайтовые сравнения из прежних задач.

## Файлы

- `src/jobs/**`, `src/automation/command_registry.cpp`, `src/foundation/**`, `src/application/common/logging.cpp`, `src/application/common/diagnostics.cpp`, `src/application/common/library_service.cpp`, `src/storage/db/job_store.cpp`; тесты рядом.
- `docs/tasks/README.md` (статус), этот файл (отчёт).

## Отчёт исполнителя

Сверка от 2026-12-15. Ветка `codex/T-083` создана от `main` на `9c6d4da`, с принятыми T-078 и T-079. Коммит отчёта и статуса — `docs(T-083): submit jobs audit preflight for review`.

### Вопросы

#### Сверка

| Пункт задачи | Что в текущем коде и контрактах | Предлагаемое уточнение |
|---|---|---|
| A6-004, A6-001. Отказ при завершении и подготовке пакета | В `src/jobs/executor.cpp` метод `run` изымает готовые работы из `active`, затем чередует `join` и потенциально ошибочный `complete`. При подготовке другой группы переход в `running` совершается до запуска потоков. У незапущенного `Execution` исход по умолчанию успешный. | Первым воспроизвести A6-004 в дочернем процессе. Присоединить все изъятые потоки, попытаться сохранить каждый полученный исход и вернуть первую ошибку хранилища. Уточнить состояние строки при сохраняющемся отказе записи. Предлагается оставить её доступной штатному восстановлению T-037. Для A6-001 вернуть незапущенную резервацию в `queued` с `release_attempt`, без ложного `job.finished/succeeded`. |
| A6-002. Остановка `features.build` | В `FeatureJob::run` вызов `take(context.acquire(requests))` попадает в общий `catch (const Error&)` и даёт `failure`. Только ошибка из `build_features` обрабатывается как `interrupted`. Файл обработчика отсутствует в разделе «Файлы». Тест `JobsExecutor.ErrorCodesAndExplicitOutcomesHaveRequiredPrecedence` в `tests/unit/test_jobs.cpp` закрепляет терминальный `cancelled` для самостоятельного `failure(Errc::cancelled)`. | Разрешить `src/services/match/image_features.cpp`. При остановке ожидания аренды возвращать `interrupted` на границе обработчика. Проверять через исполнителя `shutdown → queued` с возвратом попытки, `pause → paused` с возможностью продолжить, `cancel → cancelled`. |
| A6-003. Повтор каскада | `ExecutorState::control` сначала применяет переход к корню, затем к детям. После отказа на ребёнке повторное обращение к уже отменённому корню завершается до обхода детей. T-026 п. 7 предписывает ошибку для неподходящего состояния. Оповещения и вызовы `request_stop` накапливаются до конца обхода. | Согласовать идемпотентность команды `cancel` для уже отменённого корня, включая корень без детей. Повтор проверяет детей, доводит отмену допустимых состояний и сохраняет завершённую работу. Выполнять уже принятые запросы остановки и оповещения даже при ошибке следующего перехода. Таблица переходов хранилища остаётся применимой без перехода `cancelled → cancelled`. |
| A6-005, A6-006. Время жизни исполнителя и итог CLI | `shutdown()` сбрасывает `running` до чтения сводки первым вызовом. `run_jobs` берёт `result.jobs` при живом `JobService`, а деструктор позднее возвращает ожидающего родителя в очередь и поглощает ошибки. Публичного метода завершить сеанс с результатом нет. В `tests/unit/test_jobs.cpp` тест `ChildDecisionHoldsParentAndRestartIsIdempotent` требует `parent.state=running` и `attention=1` у живого исполнителя. | Держать право на `run` до окончания сводки. Для одноразового CLI согласовать явное завершение ожидающих родителей и чтение итоговых строк под тем же владельцем БД, с возвратом ошибки записи. Разрешить при необходимости `include/am/jobs/executor.hpp` и `include/am/application/job_service.hpp`. Сверить `jobs[].state` с последующим `jobs show`, сохранить смысл счётчиков запуска и продолжение живого родителя без новой попытки. Выбор заданий прямым экспортом относится к A4-002 в T-081. |
| A6-007. Порядок выдачи набора ресурсов | `ResourceManager::acquire` выбирает одного первого во всей очереди. T-026 требует порядка interactive/priority/FIFO и независимости устройств. Случай старшего запроса на CPU + занятый диск A и младшего на тот же CPU + свободный диск B однозначно не указан. | Утвердить порядок для пересекающихся наборов. Предлагается сохранять приоритет старшего при общем ключе ресурса и пропускать вперёд независимый запрос. Выдача всего набора остаётся атомарной. Дополнить `tests/unit/test_jobs.cpp` случаями с независимыми и с частично пересекающимися наборами. |
| A6-009, A6-016. Исключения, сценарии и подтверждение | Интерактивный `invoke` делегирует в `invoke_as(..., modify)`. Параметр `granted` задаёт только уровень, а в `CommandInvocation` есть только `args_json` и `op_id`. Оба пути доходят до `c->run(inv)` без перехвата. ADR-0027 и комментарий к `dangerous` требуют отдельного разрешения. `tests/unit/test_backup_restore_assets.cpp` проверяет отказ при `read` для обеих команд восстановления, но не сочетание `modify` и отсутствующего подтверждения. | Согласовать API реестра с явным подтверждением от вызывающего адаптера. Предлагается отклонять `dangerous` без подтверждения в обоих путях, а `scriptable=false` — в сценарном. Отсутствующее подтверждение считать отказом по умолчанию, даже при `modify`. Разрешить `include/am/automation/command_registry.hpp`. При параметре метода изменение `include/am/contracts/command.hpp` не требуется. Для исключений предлагаются существующие ключи `am.internal` и `am.resource_exhausted`, для отказа — `am.permission_denied`. Возвращённый обработчиком `Error` передавать целиком. Если нужны отдельные ключи, потребуется также `resources/messages/en.toml`. |
| A6-010. Граница свободного текста JSONL | `log::serialize` уже защищает `ts`, `level` и значения `kinds`. В `error_json` общий предел применяется к `severity`, `actions[]`, машинному `code` и `message_id`, включая `cause[]`. Схема фиксирует перечисления, но допускает произвольные строки в идентификаторах. | Предлагаемый список свободных текстов включает `msg`, `error.message`, `error.detail`, соответствующие поля причин и строковые значения пользовательских `fields`. Идентификаторы события, компонента, операции, контекста и ошибки сохранять целиком. Если обязательные поля превышают бюджет записи — пустой результат по T-027. Проверять исходной `schemas/log-record.v1.schema.json`. A7-001 о бюджете экспорта диагностики закреплён за T-084. |
| A6-013, A6-014. Квота и сбой периодического сброса | `quota` защищает файлы своего PID, включая ротации. Это проверяет `FileLog.TotalQuotaKeepsForeignNamesAndCurrentProcessAndDeletesOldest`. Активность другого писателя не проверяется. В `FileLog` следующий `emit` сбрасывает флаг ошибки таймера. `log.dropped.fields.count` сегодня означает количество потерянных записей. При отказе flush неизвестно, какая часть буфера дошла до файла. В `LoggingOptions` есть `before_write` и `before_remove`, точки отказа flush нет. | Защитить открытый набор файлов писателя на время ротации, учитывать повторное использование PID и сохранить существующую защиту файлов своего PID. Согласовать представление неопределённого результата flush: например, отдельное событие с числом неудачных сбросов. Сохранять уведомление до успешной записи и сброса. Для проверяемого отказа таймера разрешить `include/am/application/logging.hpp`, для описания события и квоты — `docs/architecture/logging.md`. Прежние проверки точного `count=3` при отказе записи и `count=1` при сбое ротации в `tests/unit/test_logging_services.cpp` сохраняются. |
| A6-015. Остатки диагностики после аварии | `export_diagnostics` публикует `.am-diag-<UUID>.tmp`. Уборщик в `src/storage/fs/publish.cpp` распознаёт только `.am-export-<UUID>.tmp`. После `ZipWriter::finish()` файловый sink уже закрыт. До публикации одной проверки блокировки этого sink недостаточно. При ошибке создания текущий catch удаляет путь даже без подтверждения создания файла этой попыткой. | Согласовать правило владения, защиту до конца публикации и судьбу временных файлов прежних версий. Предлагается использовать явный признак владения для новых файлов, сохранить неоднозначные, при `--dry-run` ничего не убирать. Если переиспользовать уборщик T-033/T-078, разрешить `include/am/storage/fs/publish.hpp` и `src/storage/fs/publish.cpp`. В тестах различить живой экспорт, прерванный экспорт и занятое чужое имя. |
| A6-017. Срок жизни истории пакета | T-023 п. 7 разрешает удалять старую завершённую строку без незавершённых потомков. SQL в `StateJobStore::remove_finished` не проверяет её родителя. `StateJobs.HierarchyFiltersAndCleanupProtectUnfinishedChildren` в `tests/unit/test_job_store.cpp` создаёт отменённого родителя с детьми `succeeded/failed/queued` и ожидает последовательно 2 и 2 удалённые строки, включая каскад. `failed` допускает явный retry. | Согласовать единицу очистки. Предлагается удалять пакет целиком, когда сам корень подходит под cutoff T-023 и все дети урегулированы. Для существующего теста первая очистка должна вернуть 0 и сохранить обоих завершённых детей, вторая — вернуть 4. Отдельно проверить открытого и повторно запускаемого родителя. Для `failed` согласовать, когда явный вызов очистки завершает окно retry. |
| Процессные проверки и список файлов | `tests/CMakeLists.txt` перечисляет случаи `cli_jobs_*` по именам. Пишущие случаи производственного CLI под WSL пропускаются по проверке тома. Допустимые имена перечислены в `tests/ci_allowed_skips.json`. Два конкурирующих `run` A6-005 требуют общего экземпляра исполнителя внутри процесса. | Разрешить `tests/CMakeLists.txt` для регистрации изолированных процессов. Для гонки использовать дочерний процесс с двумя вызовами одного исполнителя и управляемым хранилищем. Для WSL использовать синтетическую SQLite через тестовый драйвер по образцу T-037. Новых разрешённых пропусков для этого не требуется. |

Для A6-008, A6-011 и A6-012 расширения области не выявлено. В `ExecutorState::launch` финальный `report` повторно вычисляет скорость по прежнему `done`. Существующий тест проверяет лишь наличие `rate`. В `text::encode` обратный поиск принимает U+FFFD из позиции 0x98 CP1251, которую строгий декодер отклоняет. В `windows_node_data` между `CreateFileW` и `CloseHandle` выделяется буфер для reparse point. Исправления помещаются в перечисленные исходники. Изменений golden ZIP, ожиданий корпуса импорта, таблиц кодировок и опубликованных схем для T-083 не выявлено.

### Исходные проверки

На Windows выполнены `python -I -B .cache/t061/A6-queue-observations.py` и, в консоли с поддержкой Ctrl+Break, `python -I -B .cache/t061/A6-feature-observation.py`. Оба скрипта исходного аудита запускали имеющийся `build/win-cli/bin/am.exe` на новых синтетических библиотеках.

| Находка | Наблюдение |
|---|---|
| A6-001 | Отказ старта второго задания дал код 4 и `am.db.step`. Первое получило `succeeded`, `attempt=1`, `result={}`, `progress.done=null`. В его журнале только `job.finished`. |
| A6-002 | После Ctrl+Break команда вернула код 3 и `interrupted=true`. Контрольный `dev.probe` перешёл в `queued` с `attempt=0`, ожидавший ресурсы `features.build` — в `cancelled` с `attempt=1` и `am.jobs.resource_cancelled`. |
| A6-003 | Первая отмена вернула `am.db.step`, повтор после снятия отказа — `am.jobs.transition_invalid`. Родитель остался `cancelled`, ребёнок — `queued`. Следующий запуск вернул `processed=0`, `attention=0`. |
| A6-006 | Для одного родителя `jobs run` выдал `running`, следующий `jobs show` — `queued` и `attempt=0`. Ребёнок остался в `needs_decision`. |

Windows, `tools\build_min.cmd --offline --ci` с `AM_PYTHON_EXTRA_PATH=.cache/pylib`. CTest сообщил `100% tests passed, 0 tests failed out of 189`, 100,64 с. Вывод трассировки — `req_report: 43 IDs, 189 tests, 47 without req, 0 invalid IDs`.

WSL, `CMAKE_BUILD_PARALLEL_LEVEL=8 bash tools/build_linux.sh cli --offline --ci -j 4 -LE periodic -R 'JobsExecutor|JobsResources|JobContract|StateJobs|VerifyJob|CommandRegistry|FileLog|LogRecord|LogContext|DiagExport|cli_logging|cli_jobs|cli_diagnostic|TextEncoding|NodeInfo|ImageFeatures|golden_zip'`. CTest сообщил `100% tests passed, 0 tests failed out of 152`, 238,41 с. По JUnit — 143 PASS, 0 FAIL, 9 SKIP. Три пропуска относятся к проверкам файловых атрибутов и разделения доступа Windows, шесть — к пишущим CLI-сценариям с проверкой NTFS. Вывод трассировки — `req_report: 102 IDs, 1191 tests, 69 without req, 0 invalid IDs`.

### Критерии приёмки и отклонения

Сверены все 17 находок. По пп. 2 и 4 `AGENTS.md` задача передана управляющему до первой правки кода. Для критериев 1–2 итоговые исходы, коммиты исправлений и зелёные тесты ожидают решений по сверке. По критерию 3 выполнены исходные прогоны на обеих платформах. Повтор ×10 относится к новым процессным и многопоточным тестам этапа реализации. По критерию 4 на исходной базе прошли `schema_check`, `golden_regen_check` (Windows) и `golden_zip` (WSL). Изменения этой ветки ограничены отчётом и статусом задачи.

## Решения управляющего по сверке (2026-12-15)

**Расширение раздела «Файлы».** Дополнительно разрешены:
- `src/services/match/image_features.cpp`;
- `include/am/jobs/executor.hpp`, `include/am/application/job_service.hpp`;
- `include/am/automation/command_registry.hpp`;
- `include/am/application/logging.hpp`, `docs/architecture/logging.md`;
- `include/am/storage/fs/publish.hpp`, `src/storage/fs/publish.cpp`;
- `resources/messages/en.toml` — только если нужен новый `message_id`;
- `tests/CMakeLists.txt` — регистрация изолированных процессов.

`include/am/contracts/command.hpp` и опубликованные схемы не меняются.

### В-1. A6-004, A6-001: завершение пакета и незапущенные задания

Принято:
- **Сначала A6-004** в дочернем процессе. Все изъятые потоки присоединяются, исход каждого сохраняется, возвращается первая ошибка хранилища. `std::terminate` невозможен ни при каком отказе.
- **Если запись исхода отказывает и дальше**, строка остаётся `running`. Следующее открытие возвращает её штатным восстановлением T-037 (`interrupted` → `queued`). Отдельного состояния не вводим.
- **A6-001:** незапущенная резервация возвращается в `queued` через `release_attempt`, без `job.finished` и без `succeeded`. Исход незапущенного `Execution` по умолчанию — «не запускалось», а не успех.

### В-2. A6-002: остановка `features.build` в ожидании ресурсов

Принято: остановка ожидания аренды даёт `interrupted` на границе обработчика.

Проверяются три пути через исполнитель:
- `shutdown` → `queued` с возвратом попытки;
- `pause` → `paused` с возможностью продолжить;
- `cancel` → `cancelled`.

Тест `ErrorCodesAndExplicitOutcomesHaveRequiredPrecedence` не меняется: явный `failure(Errc::cancelled)` из обработчика остаётся терминальным.

### В-3. A6-003: повторяемая отмена

- **`cancel` для уже отменённого корня — не ошибка.** Корень остаётся как есть: перехода `cancelled → cancelled` в хранилище нет. Затем обходятся дети: допустимые состояния доводятся до `cancelled`, завершённые остаются нетронутыми. Корень без детей — успешный пустой ответ.
- **Корень в другом терминальном состоянии** (`succeeded`, `failed`) — по-прежнему `am.jobs.transition_invalid`, как в T-026 п. 7.
- **Ошибка на очередном переходе:** уже принятые запросы остановки и оповещения выполняются, возвращается первая ошибка. Повтор команды доводит оставшееся.

Это уточнение T-026 п. 7 только для `cancel`; записать его в `docs/user/cli.md` (раздел `jobs cancel`).

### В-4. A6-005, A6-006: время жизни исполнителя и итог `jobs run`

Принято:
- **Право на `run`** удерживается до окончания сводки. Два конкурирующих `run` одного исполнителя не теряют итог.
- **Для одноразового CLI** — явное завершение сеанса, например `JobService::finish()` → `Result<…>`. Оно возвращает ожидающих родителей в очередь, как сейчас делает деструктор, но **с возвратом ошибки записи**. Итоговые строки для вывода читаются **после** этого, под тем же владельцем БД.
- **Проверка:** `jobs[].state` в выводе `jobs run` совпадает с последующим `jobs show`. В сценарии A6-006 это родитель `queued`, ребёнок `needs_decision`, `attention=1`.
- **Деструктор** остаётся страховкой и ошибки по-прежнему поглощает, но CLI на него больше не полагается.
- **Живой исполнитель (будущий GUI)** держит родителя `running`, как требует `ChildDecisionHoldsParentAndRestartIsIdempotent`; тест не меняется.
- Выбор заданий прямым экспортом — A4-002, T-081.

### В-5. A6-007: порядок выдачи наборов ресурсов

Принято:
- Порядок interactive → priority → FIFO действует **по каждому ключу ресурса**. Младший запрос не берёт ключ, которого ждёт старший, даже если ключ свободен: так старший не голодает.
- Запрос, все ключи которого не нужны ни одному старшему ожидающему, проходит вперёд.
- Набор выдаётся атомарно: целиком или никак.
- Тесты: независимые наборы (младший проходит), частично пересекающиеся (младший ждёт), отсутствие голодания старшего при потоке младших.

### В-6. A6-009, A6-016: исключения и подтверждение в реестре команд

Принято:
- **Подтверждение** — явный параметр вызова реестра, например `enum class Confirmation { none, granted }`, в обоих путях: `invoke` и `invoke_as`. По умолчанию — `none`.
- **`dangerous` без подтверждения** → `am.permission_denied` в обоих путях, даже при уровне `modify`. **`scriptable=false`** отклоняется в сценарном пути независимо от подтверждения.
- **Адаптеры:** CLI передаёт `granted` только при явном `--yes`, где флаг уже есть (`restore-assets`, `restore-userdata`). GUI (ADR-0044 п. 8) будет передавать его после диалога подтверждения. Где `--yes` нет, а команда `dangerous`, исполнитель перечисляет такие команды в отчёте, не добавляя флаги молча.
- **Исключения** из `c->run(inv)` не выходят наружу: `std::bad_alloc` → `am.resource_exhausted`, прочее → `am.internal`. Возвращённый обработчиком `Error` передаётся целиком. Все три ключа уже есть в `en.toml`.

### В-7. A6-010: свободный текст в JSONL

Принято, список свободных текстов как предложен:
- `msg`;
- `error.message`, `error.detail` и такие же поля в `cause[]`;
- строковые значения пользовательских `fields`.

Идентификаторы (событие, компонент, операция, контекст, `code`, `message_id`, `severity`, `actions[]`) никогда не обрезаются. Если обязательные поля сами превышают бюджет записи — пустой результат по T-027. Проверка — исходной `schemas/log-record.v1.schema.json`.

### В-8. A6-013, A6-014: квота и отказ сброса журнала

- **Защита открытого набора** — не по PID, а блокировкой: писатель держит свой текущий файл открытым с блокировкой (на Windows — режим разделения, на POSIX — `flock`, как в T-078). Квота не удаляет заблокированные файлы. Повторное использование PID тогда не важно. Существующая защита файлов своего PID и тест `TotalQuotaKeepsForeignNamesAndCurrentProcessAndDeletesOldest` сохраняются.
- **Отказ сброса** — отдельное событие `log.flush_failed` с числом неудачных сбросов. Смысл `log.dropped.fields.count` (потерянные записи) не меняется. Уведомление хранится до первой успешной записи **и** сброса; следующий `emit` его не сбрасывает.
- Точка отказа сброса — в `LoggingOptions`. Событие и правило квоты описать в `docs/architecture/logging.md`.
- Проверки `count=3` и `count=1` в `test_logging_services.cpp` сохраняются.

### В-9. A6-015: временные файлы экспорта диагностики

Принято, по образцу экспорта T-033/T-078:
- уборщик в `publish.cpp` распознаёт и `.am-diag-<UUID>.tmp`;
- правило то же, что для `.am-export-*`: удаляется только состаренный файл без чужой блокировки;
- экспорт диагностики держит аренду (`LOCK_SH` на POSIX, открытый дескриптор на Windows) до конца публикации, а не только пока открыт sink;
- временные файлы прежних версий подчиняются тому же правилу возраста и блокировки;
- `--dry-run` ничего не убирает;
- при ошибке создания удаляется только файл, созданный этой попыткой (исключительное создание, как В-3 T-078).

Тесты: живой экспорт не убирается, прерванный (состаренный, без блокировки) — убирается, занятое чужое имя сохраняется.

### В-10. A6-017: очистка истории пакета

Принято:
- единица очистки — **пакет целиком**: корень подходит под cutoff T-023, и все дети урегулированы;
- **урегулированы** — терминальные `succeeded`, `cancelled`, а также `failed`, обновлённые раньше того же cutoff: явный вызов очистки с cutoff и закрывает окно retry для них;
- `queued`, `running`, `paused`, `needs_decision` — не урегулированы, пакет остаётся целиком;
- ожидание `StateJobs.HierarchyFiltersAndCleanupProtectUnfinishedChildren` меняется, как предложено: первая очистка — 0, вторая — 4. Это одобренное изменение поведения, его надо записать в отчёте;
- отдельно проверить открытого и повторно запускаемого родителя.

### В-11. Процессные проверки

Принято: изолированные процессы регистрируются в `tests/CMakeLists.txt`. Гонка A6-005 — дочерний процесс с двумя вызовами одного исполнителя. На WSL — синтетическая SQLite через тестовый драйвер, как в T-037. Новых разрешённых пропусков не добавлять.

A6-008, A6-011, A6-012 — как в сверке, в перечисленных исходниках.

### Порядок

A6-004 первой, затем A6-001…A6-006, далее по таблице.

## Отчёт исполнителя по реализации

Ветка `codex/T-083` от `main` (`9c6d4da`). Сверка — `8549a20`, решения управляющего — `8d4dfe8`. Первым исправлен A6-004. На исходном коде дочерний процесс попал в обработчик `std::terminate` и завершился с кодом 42. После исправления тот же процесс вернул 0, сохранил результаты соседей и проверил штатное восстановление оставшейся строки.

### Находки и регрессии

| Находка | Тест | Исход | Коммит |
|---|---|---|---|
| A6-001 | `JobsAudit.FailedReservationReturnsUnstartedJobWithoutACompletionEvent`, `cli_jobs_failure_and_controls` | Исправлено. Отказ второй резервации возвращает первую в очередь с исходным номером попытки. События завершения нет. | `3b7eb9f` |
| A6-002 | `JobsAudit.FeatureLeaseInterruptionFollowsStopReason`, `cli_jobs_signal` | Исправлено. Остановка ожидающего аренду задания признаков учитывает причину. Проверены shutdown, пауза с продолжением и отмена. | `3b7eb9f` |
| A6-003 | `JobsAudit.RepeatedCancelRepairsPartialCascadeAndDeliversCommittedEvents`, `cli_jobs_failure_and_controls` | Исправлено. Уже принятые переходы порождают события и запросы остановки. Повтор отмены завершает обход детей. | `3b7eb9f` |
| A6-004 | `JobsBatchDeathTest.FailedResultPreservesNeighbourAndReturnsFirstStoreError` | Исправлено. Исполнитель присоединяет все готовые потоки, пытается сохранить каждый результат и возвращает первую ошибку хранилища. | `592b16d` |
| A6-005 | `JobsExecutor.ConcurrentRunIsRejectedUntilShutdownSummaryIsComplete` | Исправлено. Второй вызов одного исполнителя получает конфликт до окончания сводки первого. | `3b7eb9f` |
| A6-006 | `JobsAudit.OneShotSummaryReadsPersistedStatesAndReportsReleaseFailure`, `cli_jobs_decision` | Исправлено. Одноразовый CLI завершает сеанс перед чтением сводки и возвращает ошибку при отказе записи. Следующий процесс видит те же состояния родителя и ребёнка. | `3b7eb9f` |
| A6-007 | `JobsResources.IndependentWaiterPassesWhileOlderSharedKeysKeepTheirPlace` | Исправлено. Независимый запрос получает ресурс сразу. При пересечении ключей старший сохраняет место перед потоком младших, набор выдаётся целиком. | `3b7eb9f` |
| A6-008 | `JobsExecutor.ProgressThrottleStageAndFinalFlushUseInjectedClock` | Исправлено. Последняя отложенная запись сохраняет измеренную скорость 500 единиц/с. | `3b7eb9f` |
| A6-009 | `CommandRegistry.HandlerFailureIsStructuredAndRegistryRemainsUsable` | Исправлено. Реестр переводит исключения обработчика в структурированные ошибки и передаёт возвращённую обработчиком ошибку целиком. | `7b75a18` |
| A6-010 | `LogRecord.SmallTextBudgetPreservesProtocolValuesAndCauseIds`, `schema_check` | Исправлено. Бюджет свободного текста сохраняет перечисления, идентификаторы и цепочку причин. Сериализованный образец проверяется исходной схемой. | `7b75a18` |
| A6-011 | `TextEncoding.Cp1251CannotEncodeReplacementCharacter` | Исправлено. Кодировщик CP1251 отклоняет U+FFFD. | `7b75a18` |
| A6-012 | `NodeInfoNative.ReparseBufferAllocationFailureReleasesHandle` | Исправлено. Буфер выделяется до открытия дескриптора. В Windows Debug внедрён отказ выделения при чтении reparse point. | `7b75a18` |
| A6-013 | `cli_logging_live_quota`, `FileLog.TotalQuotaKeepsForeignNamesAndCurrentProcessAndDeletesOldest` | Исправлено. Межпроцессная блокировка защищает текущий журнал и его ротации. После аварийного выхода писателя квота освобождает место. | `a80c25a` |
| A6-014 | `FileLog.PeriodicFlushFailuresSurviveUntilReportedAndFlushed` | Исправлено. Счётчик отказов сброса хранится до успешной записи и сброса события `log.flush_failed`. Счётчик `log.dropped` учитывает потерянные записи. | `a80c25a` |
| A6-015 | `DiagExport.CleansOnlyOwnedInactiveDiagnosticTemporaries`, `cli_logging_orphan` | Исправлено. Состаренный файл живого экспорта защищён вплоть до публикации. Его убирает следующий реальный экспорт после аварии писателя. Проверены коллизия имени и dry-run. | `a80c25a` |
| A6-016 | `CommandRegistry.ConfirmationAndScenarioAvailabilityAreIndependent` | Исправлено. Опасная команда требует явного подтверждения при обоих способах вызова реестра. Для сценария дополнительно проверяется `scriptable`. | `7b75a18` |
| A6-017 | `StateJobs.FailedChildRetainsWholePackageUntilRetryWindowCloses`, `StateJobs.HierarchyFiltersAndCleanupProtectUnfinishedChildren` | Исправлено. Очистка удаляет пакет целиком после окончания окна повтора. Открытый родитель и недавний отказ ребёнка сохраняют историю пакета. | `9a25d38` |

### Уточнения к приёмке

По решению владельца для В-6 две опасные команды CLI, `am library restore-assets` (`am.library.restore-assets`) и `am library restore-userdata` (`am.library.restore-userdata`), вызывают типизированный сервис напрямую, минуя реестр. CLI использует собственную проверку `--yes`. Для опасных команд, вызываемых через реестр, подтверждение требуется и при интерактивном, и при сценарном вызове.

По В-10 в `HierarchyFiltersAndCleanupProtectUnfinishedChildren` первый вызов очистки удаляет 0 строк, второй — 4. Старое ожидание 2 и 2 допускало частичное удаление истории до завершения пакета. Для A6-006 проверены оба контракта времени жизни исполнителя, включая прежний тест живого сеанса `ChildDecisionHoldsParentAndRestartIsIdempotent`.

### Проверки реализации

В исходной Windows-сборке отказ A6-004 дал код 42. До исправлений A6-001…003 упали все три теста группы `JobsAudit`. Для A6-005…006 упали обе конфигурации `ConcurrentRunIsRejectedUntilShutdownSummaryIsComplete` и процессная проверка `cli_jobs_decision`. В следующей группе исходный JUnit зафиксировал 13 FAIL из 14. Для A6-012 проверка с отказом выделения буфера отдельно воспроизвела рост числа открытых дескрипторов с 84 до 86.

На обеих платформах использован следующий фильтр профильного прогона.

```text
JobsAudit|JobsBatchDeathTest|JobsExecutor|JobsResources|StateJobs|JobRecovery|VerifyJob|CommandRegistry|FileLog|LogRecord|LogContext|DiagExport|TextEncoding|NodeInfo|cli_jobs|cli_logging|cli_diagnostic|golden_zip|golden_regen_check|schema_check|FaultSpace.Diagnostic|Export.Orphans
```

Фильтр повтора регрессий. На Windows к нему добавлены `cli_jobs_decision|cli_jobs_failure_and_controls|cli_jobs_signal`. Эти три проверки используют пишущий CLI на NTFS. В WSL отказ записи, остановку, повтор отмены и итог завершения сеанса проверяет `JobsAudit` на синтетической SQLite.

```text
JobsAudit|JobsBatchDeathTest|ConcurrentRunIsRejected|IndependentWaiterPasses|ProgressThrottleStage|HandlerFailureIsStructured|ConfirmationAndScenario|Cp1251CannotEncode|SmallTextBudget|ReparseBufferAllocation|cli_logging_live_quota|cli_logging_orphan|PeriodicFlushFailures|CleansOnlyOwned|HierarchyFiltersAndCleanup|FailedChildRetains
```

| Среда | Команда | Фактический итог |
|---|---|---|
| Windows, минимальная сборка | `tools\build_min.cmd --offline --ci`, `AM_PYTHON_EXTRA_PATH=.cache/pylib` | `100% tests passed, 0 tests failed out of 196`, 158,71 с. `req_report: 44 IDs, 196 tests, 47 without req, 0 invalid IDs`. |
| Windows, профиль CLI | `ctest --test-dir build/win-cli -R <профиль> -LE periodic -j 4 --output-on-failure` | 257 PASS, 0 FAIL, 0 SKIP, 316,15 с. Финальная пересборка `tools\build_cli.cmd --offline --ci -R cli_logging_orphan` также прошла, 1/1. |
| Windows, повтор | `ctest --test-dir build/win-cli -R <повтор> -j 4 --repeat until-fail:10 --output-on-failure` | 24 теста по 10 раз, 240 PASS, 0 FAIL, 0 SKIP, 295,76 с. |
| WSL, профиль CLI | `bash tools/build_linux.sh cli --offline --ci -j 3 -LE periodic -R <профиль>` | `100% tests passed, 0 tests failed out of 256`, 496,82 с. По JUnit — 246 PASS и 10 SKIP. `req_report: 103 IDs, 1207 tests, 69 without req, 0 invalid IDs`. |
| WSL, повтор на финальной сборке | `bash tools/build_linux.sh cli --offline --ci -j 3 -LE periodic -R <повтор> --repeat until-fail:10` | 20 тестов по 10 раз, 200 PASS, 0 FAIL, 0 SKIP, 54,51 с. `req_report: 103 IDs, 1208 tests, 69 without req, 0 invalid IDs`. |

В WSL пропущены шесть пишущих сценариев CLI, три проверки атрибутов и доступа Windows и проверка сырых имён на файловой системе, которая не сохраняет тестовое имя. Проверка профильного JUnit командой `python -I -B tools/ci/check_skips.py --job linux-cli --junit .cache/t083-linux-profile.xml` выдала `Skip check linux-cli: 10 skipped; 0 unexpected`. На Windows соответствующая проверка выдала `0 skipped; 0 unexpected`.

На обеих платформах `golden_regen_check` сообщил `79 cases, byte-identical`, а `golden_zip` — `79 cases, 170 checks, 0 failures`. Прошли `schema_check` и побайтовое сравнение `ImportScan.PublishedPlanBytesEqualLegacySerializer`. В Windows `arch_check` и `sql_check` также прошли в минимальной сборке.

В `48faba2` добавлены скобки вокруг проверки GoogleTest, для которой GCC выдал предупреждение `-Wdangling-else`. После этого `tools\build_cli.cmd --offline --ci -R FeatureLeaseInterruptionFollowsStopReason` дал 1/1 PASS.

### Вопросы по реализации

Все 17 находок исправлены в согласованной области. Решения по В-6 и В-10 отражены выше. Открытых вопросов нет.

## Приёмка (управляющий, 2026-12-15)

**Решение:** принята, слияние `--no-ff` в `main` (`f49a6a0`). Ожидание статуса сработало автоматически, ход приёмки — без участия владельца. Публикация отложена до владельца.

**Прогоны управляющего на `c30d59d`:**
- Windows: `build_min --ci` — 196/196; `build_cli --ci -LE periodic` — 1204/1204, `check_skips` — 1 разрешённый пропуск, 0 неожиданных.
- Linux-сервер, ext4: `build_linux.sh cli --ci -LE periodic` — 1202/1202, `check_skips` — 68 разрешённых, 0 неожиданных.
- Повтор ×10 на ext4 (`ctest --repeat until-fail:10`) по 22 новым и изменённым тестам — 100%. Три процессные проверки `cli_jobs_decision|cli_jobs_failure_and_controls|cli_jobs_signal` на Linux пропускаются штатно: они пишут через CLI на NTFS; на Windows они прошли в полном прогоне.

**Проверено по коду:** удалено одно ожидание — в `HierarchyFiltersAndCleanupProtectUnfinishedChildren` (2 и 2 → 0, затем 4) по решению В-10. Очистка истории удаляет только корни (`parent_id IS NULL`), дочерние уходят каскадом FK; это полно, потому что иерархия одноуровневая (`am.jobs.parent_invalid`). Подтверждение опасных команд в реестре (`Confirmation`) и перехват исключений обработчика в `am.resource_exhausted`/`am.internal` — по В-6/В-7. DDL, опубликованные форматы и golden не менялись.

**Замечания:**
1. `am library restore-assets` и `am library restore-userdata` вызывают сервис напрямую, минуя реестр (решение владельца по В-6). Для ADR-0044 п. 8 и T-084: GUI и сценарии должны идти через реестр; перечень обходов — в отчёте исполнителя.
