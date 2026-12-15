# T-083. Аудит: задания, ресурсы, журналы, реестр команд, основа

**Исполнение:** по `AGENTS.md` в ветке `codex/T-083`.

**Статус:** review (сверка) · **Веха:** укрепление перед M5 (итог аудита T-061) · **Когда:** до M5 (центр заданий и реестр команд GUI строятся на этом коде) · **Основание:** [отчёт 10](../reports/10_audit_before_M5.md), разделы 3 и 5; ADR-0015, ADR-0032, T-026, T-027, T-040; ТЗ §10.10 (К-68)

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
