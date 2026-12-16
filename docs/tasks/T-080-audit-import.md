# T-080. Аудит: импорт — план, исполнение, скан, архивный хост

**Исполнение:** по `AGENTS.md` в ветке `codex/T-080`.

**Статус:** review (сверка до реализации, дополнена 2026-12-16: аренда `TempArea` из T-078, ArchiveHost под нагрузкой, контракты M5) · **Веха:** укрепление перед M5 (итог аудита T-061) · **Когда:** до T-075 (импорт из окна) · **Основание:** [отчёт 10](../reports/10_audit_before_M5.md), разделы 3 и 5; ADR-0011, ADR-0012, ADR-0040, ADR-0041; `docs/architecture/import_pipeline.md`, `docs/specifications/archive_host.md`; планы v1–v6 (опубликованы)

**Модель Codex:** Astra 6.3, Extra High (недоверенный вход, процессы, гонки ФС). Новый чат на задачу; модель внутри задачи не менять.

## Зачем

Независимый аудит T-061 нашёл в этой области 20 находок (с повторами сеанса B). Подробности каждой — нарушенный контракт, ожидание, факт, доказательства, воспроизведение, направление исправления — в исходном отчёте под тем же ID. Серьёзность — после пересмотра управляющим (отчёт 10, раздел 3).

## Находки

| ID | Класс | Серьёзность | Место (база `76e65da`) | Подробности |
|---|---|---|---|---|
| A3-001 | defect | high | `src/services/import/zip_execution.cpp, append_zip_execution,` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-002 | defect | high | `src/services/import/zip_scan.cpp, Inventory, обработка вложе` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-003 | defect | high | `src/services/import/run.cpp, формирование FileInput для файл` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-004 | defect | high | `src/services/import/run.cpp, deferred, lines: 120–132` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-005 | defect | medium | `src/services/import/run.cpp, формирование problem для EntryD` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-006 | defect | medium | `docs/specifications/archive_host.md, Transport / ошибки хост` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-007 | defect | medium | `src/services/import/scan.cpp, scan_sources / ScanEnd, lines:` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-008 | defect | medium | `src/services/import/scan.cpp, Scanner::file, lines: 332–348` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-009 | risk | medium | `src/application/common/import_service.cpp, run_import, lines` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-010 | risk | medium | `src/services/import/plan.cpp, source_path, lines: 619–630` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-012 | risk | medium | `src/services/import/scan.cpp, Scanner::file, lines: 291–307` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-013 | risk | medium | `src/services/import/scan.cpp, Scanner::walk, lines: 382–391,` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-014 | risk | medium | `src/storage/archive/host_client.cpp, ArchiveHostClient::open` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-015 | risk | medium | `src/storage/asset_zip/reader.cpp, parse_archive, lines: 99–1` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-016 | risk | medium | `src/services/import/zip_scan.cpp, inventory_zip_entries, lin` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| B3-002 (повтор A3-008) | risk | medium | `src/services/import/scan.cpp, Scanner::file, lines: 332-348` | [B-B3-untrusted-input.md](../reports/t061/B-B3-untrusted-input.md) |
| B3-003 (повтор A3-013) | risk | medium | `src/services/import/scan.cpp, Scanner::walk, lines: 383-440` | [B-B3-untrusted-input.md](../reports/t061/B-B3-untrusted-input.md) |
| B3-004 (повтор A3-015) | risk | medium | `src/storage/asset_zip/reader.cpp, parse_archive, lines: 100-` | [B-B3-untrusted-input.md](../reports/t061/B-B3-untrusted-input.md) |
| B3-005 | risk | medium | `src/services/import/scan.cpp, Scanner::walk / Scanner::file,` | [B-B3-untrusted-input.md](../reports/t061/B-B3-untrusted-input.md) |
| B3-006 (повтор A3-006) | defect | low | `docs/specifications/archive_host.md, Limits and process life` | [B-B3-untrusted-input.md](../reports/t061/B-B3-untrusted-input.md) |

Номера строк в отчётах относятся к `76e65da`. Перед правкой исполнитель сверяет их с текущим `main`.

## Решения управляющего

- **A3-001…A3-004** — сначала. A3-001 (каталог `included` без `rename_reason`, а файл в нём переименован) и A3-003 (NFD-имя с диска) затрагивают записи о вводе. Если исправление требует нового значения в плане или манифесте, сначала остановка-сверка: планы v1–v6 и формат 1.0 опубликованы.
- **B3-005** (подмена источника ссылкой между проверкой и открытием): проверять тип у открытого дескриптора, а не по имени. Это тот же приём, что в хранении: `node_info` для открытого объекта.
- **A3-006 / B3-006** — документ хоста и поведение клиента приводятся в соответствие. Если меняется текст ошибки или `message_id` — строка в каталоге сообщений.
- Риски, требующие только больших входов (A3-013, A3-015, A3-016), — тест с генерированным входом и пределом, без длинных прогонов в `ctest` по умолчанию (метка `periodic`).

## Дополнения управляющего (2026-12-16)

Задача написана на базе `76e65da`. С тех пор приняты T-078…T-068; две вещи из них перенесены сюда.

### Д-1. Аренда каталога `TempArea` (из T-078, В-4 и находка B1-003)

T-078 дала своим `asset_zip::file_source` и `file_sink` на POSIX разделяемый `flock` на всё время жизни. Уборщик сирот проверяет и удерживает блокировки файлов до удаления дерева. У самого каталога области импорта (`TempArea`) аренды нет. Живая область, в которой сейчас нет открытых файлов (между шагами `import run`), выглядит для уборщика брошенной, если ей хватает возраста.

- Нужна аренда каталога на всё время жизни `TempArea`, которую уборщик проверяет, прежде чем удалять дерево. Способ на выбор исполнителя: например, файл-маркер в корне области с `flock` на POSIX и открытым дескриптором без `FILE_SHARE_DELETE` на Windows. Обоснование и границы — в отчёте.
- Посторонние программы без блокировок не защищаются: это записано в `fs_support.md` §7, и эту границу не расширять.
- Тест: живая область без открытых дочерних файлов переживает уборку при любом возрасте; брошенная область (аренда снята, процесс завершён) удаляется по прежним правилам. Если нужен второй процесс — повтор ×10.
- Разрешены `src/storage/commit/protocol.cpp` (уборка), его заголовок и `include/am/services/import/zip_support.hpp` (`TempArea`) в дополнение к разделу «Файлы».

### Д-2. Тесты ArchiveHost под параллельной нагрузкой

Исполнитель T-068 видел три сбоя тестов `ArchiveHost.*` при параллельном запуске со сборкой: не запустился дочерний процесс или сработал тайм-аут. Повтор прошёл. Раньше похожий сбой на CI исправлялся в `949e128`: запас 30 с для всех режимов, кроме `hang`. Раз задача трогает хост архивов (A3-006, A3-014):

- Найти тесты, где время запуска `am-archive-host` входит в проверяемый предел, и отделить время запуска процесса от проверяемого предела.
- Не ослабляя проверку предела для режима `hang`. Проверка: `ctest -R ArchiveHost -j 8 --repeat until-fail:10` при параллельной нагрузке (например, во время сборки) на Windows.
- Если причина окажется в клиенте (`host_client.cpp`), а не в тесте, — это дефект, его исправить и описать в отчёте.

### Д-3. Опубликованные контракты

Список неизменяемых контрактов в п. 4 общих правил дополняется: `query.v1`, `find-result.v1` (T-067) и `metadata-edit-result.v1` (T-068). План v6 (T-053) входит в «планы v1–v6».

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

- `src/services/import/**`, `src/application/common/import_service.cpp`, `src/storage/archive/**`, `src/storage/asset_zip/reader.cpp`; тесты и корпус `tests/fixtures/import/**` (только новыми случаями); `docs/specifications/archive_host.md`.
- `docs/tasks/README.md` (статус), этот файл (отчёт).

## Отчёт исполнителя

Этап сверки, 2026-12-16. Ветка `codex/T-080` создана от ссылки `main` (`4fe1fbe`), рабочее дерево `.cache/wt-s1` не переключалось. Коммит сверки — `docs(T-080): record import preflight for review`.

Сверены все 20 строк T-080, включая четыре повтора B3, и Д-1…Д-3. Между `76e65da` и `4fe1fbe` нет разницы в `src/services/import/`, `src/application/common/import_service.cpp`, `src/storage/archive/`, `src/storage/asset_zip/reader.cpp`, `import_pipeline.md` и `archive_host.md`. Изменения вокруг этих участков учтены ниже. Ссылки на строки даны по `4fe1fbe`. Это статическая сверка и прогон прежних тестов. Новых воспроизведений и исправлений пока нет.

### Вопросы

#### Сверка

По пп. 2 и 4 `AGENTS.md` прошу решения управляющего по единому списку до первой правки кода.

| № и пункт задачи | Что в текущем коде и контракте | Предлагаемое уточнение |
|---|---|---|
| 1. A3-001, A3-003 · имена каталогов и NFC | В `zip_execution.cpp:276–325` каталог получает `included`, преобразование выполняется для файла. В `run.cpp:413,458–480` имя корня и путь с диска передаются без NFC, результат резервирования каталога отбрасывается. `ZipPathMapper::map` (`src/foundation/paths.cpp:395–459`) запоминает целый путь, не возвращает соответствие префиксов. Поэтому отдельный вызов для каталога не перенесёт суффикс коллизии на потомков. В 1.0 нет причины `normalization` (`schemas/manifest-1.0.schema.json:260–262`). Для точного имени ZIP `storage_name` уже делает NFC без отдельной причины. | Согласовать единое правило для ФС и архива. При одной лишь NFC оставить `included`, как для точного ZIP-имени, сохранить исходный `path` и имеющиеся raw-байты. При фактическом переименовании самого каталога применять ADR-0039 п. 9, в том числе `drawings?` → `included_renamed/invalid_chars`. Назначать префикс один раз и использовать для потомков независимо от порядка записей, сохраняя причину у переименованных файлов. Подтвердить охват явных каталогов ФС и случай, когда для длинного пути маппер сокращает весь путь, включая предка. Общий маппер и словарь 1.0 оставить прежними. |
| 2. A3-005 · ручной пропуск | `run.cpp:441–443` при любом `skip` пишет `link_not_followed`. В `zip_execution.cpp:305–308` отдельный код есть только для `other`. Схема допускает строковые `problem.code/message_id`, но в `resources/messages/en.toml:501,543` есть только сообщения о ссылке и специальном объекте для этих ветвей. Каталог сообщений вне списка файлов. | Для ручного пропуска обычной записи согласовать `not_processed` с `user_skipped` / `am.import.user_skipped`, разрешить строку в `resources/messages/en.toml`. Для ссылок и специальных объектов сохранить соответствующие технические причины. Пропуск всего кандидата v6 не менять. |
| 3. A3-006, B3-006 · исход по сроку | `archive_host.md:122–124,131–138` и T-042 п. H-4 расходятся с приёмкой T-042:426 и тестом `CrashHangBadLengthAndBadJsonAreNeverSuccess`. В `host_process.cpp:380–408` истечение срока при ожидании ответа, включая молчание до `hello`, даёт `am.import.limit_exceeded` / `max_seconds_per_container`. В `send:360–378` истечение того же срока при незавершённой записи даёт `am.archive.host_failed`. Текст последнего в `en.toml:615` включает `timed out`. | Закрепить единое истечение срока для отправки и приёма, включая молчание и активный поток. Сохранить `host_failed` для обрыва, падения и ошибки кадра, приоритет отмены и текущие ожидания `hang`. Подтвердить исключение для `docs/specifications/archive_host.md` из общего запрета `AGENTS.md` и правку `resources/messages/en.toml`. Для расхождения текста использовать существующий тест и ссылки на контракт, для отправки добавить воспроизведение. |
| 4. A3-008, B3-002 · разные условия для `.url` | В `scan.cpp:332–348,713–725` BOM мешает распознать секцию. Помимо этого B3-002 требует пределов чтения файла, строки, числа ссылок и отмены внутри разбора. Таких параметров нет в `plan.cpp:128–133`, `profile.limits` и закрытом `scan.limits_hit` v6 (`schemas/import-plan.v6.schema.json:59–92,144–160`). | Исправить BOM отдельно. Согласовать внутренние параметры-гипотезы сканера в `include/am/services/import/scan.hpp` для трёх пределов, проверку отмены порциями и исход превышения. Предлагаю отбросить неполный набор предложений этого файла, сохранить доступность файла, отметить скан `incomplete` и указать `nodes[].problem` с `shortcut_limit_exceeded` / `am.import.shortcut_limit_exceeded` в каталоге сообщений. Не приписывать чужой предел из `limits_hit`, профиль и схему не расширять. |
| 5. A3-009 · проверенный снимок плана | `import_service.cpp:212–214` проверяет корни до открытия библиотеки, затем передаёт постановщику путь. В `run.cpp:830–856` это два чтения. `validate_run_plan` возвращает только `PlanView`, `enqueue_run` принимает только каталог и путь. Прямые вызовы есть и в тестах. | Разрешить `include/am/services/import/run.hpp` для передачи проверенного представления с SHA-256 тех же байтов. Сохранить вызов по пути с проверкой против `catalog.library().root()`, параметры сохранённых заданий и повторную проверку SHA в `load`. Ограничение чтения в `bytes` остаётся за T-064. |
| 6. A3-010, B3-005 · граница источника | В `plan.cpp:619–629` нет проверки `has_root_directory()` отдельно от `is_absolute()/has_root_name()`. В `fresh` (`run.cpp:322–340`) возможен выход без достижения корня, используется отображение корня без raw. `paths::node_info` принимает только путь (`include/am/foundation/paths.hpp:53`). `scan.cpp:243–244,294,322,411–433` заново открывает по имени файл и каталог. `asset_zip::file_source` после T-078 получает размер и время с дескриптора, но открытие допускает переход по ссылке. Обычный файл-цель тоже пройдёт проверку типа. | Подтвердить охват промежуточных каталогов и повторных открытий при скане и исполнении, включая готовый ZIP, упаковку и тома хоста. Проверять нативные компоненты и достижение выбранного корня, привязать открытие без перехода по ссылкам к проверенному корню, читать через проверенный объект. Сохранить явное разрешение корневой ссылки при обычном скане и правила облачных заглушек. Для общего открытия разрешить `include/am/foundation/paths.hpp`, `src/foundation/paths.cpp`, `include/am/storage/asset_zip/source.hpp`, `src/storage/asset_zip/source.cpp`. Для передачи этой гарантии через повторные открытия нужны также заголовки `include/am/storage/archive/{zip_input,input_archive,host_input,host_client}.hpp` и файлы репозитория из п. 7. Границу с отдельным процессом согласовать вместе с п. 8. |
| 7. A3-012 · проверка готового ZIP | В `scan.cpp:294–307` проба использует `zip_job`, затем `verify_container` снова открывает путь и создаёт собственный `ReadBudget`. В `include/am/storage/repository/repository.hpp:55–73` есть числовой предел, нет входного общего бюджета или отмены. `src/storage/repository/repository.cpp:395,412,423–442` проверяет потоки без проверок отмены скана. Одно списание после возврата не прерывает длительную проверку. | Разрешить эти два файла репозитория, `include/am/storage/asset_zip/reader.hpp` и `include/am/storage/archive/zip_input.hpp` для общего контекста чтения, отмены и времени без зависимости storage от services. Сохранить старый вызов для других потребителей. Считать каждый фактический проход один раз. При исчерпании бюджета оставить уже распознанный `ready_asset` с `ask`, `scan.completeness=incomplete` и именем предела в `limits_hit`. Не объявлять непроверенный ZIP повреждённым. |
| 8. A3-014 · нативные POSIX-имена томов | `plan.cpp:599–615` восстанавливает байты. `host_client.cpp:39–42,145–150` вставляет их в `volumes` без представления для не-UTF-8. `host_protocol.hpp:26–48` и `host/main.cpp:553–557` требуют строгий JSON и абсолютные пути. В протоколе 1 передачи открытых файлов нет, по спецификации наследуются только три канала. | Выбрать поддержку сырых имён или явный отказ, оба исхода допускает A3-014. Минимальный вариант — до передачи запроса вернуть отдельную диагностику неподдерживаемого имени с записью в `en.toml`. Для поддержки согласовать кодирование нативных байтов и совместимость протокола, либо передачу открытых объектов, если это требуется по п. 6. Не заменять байты на U+FFFD при открытии. |
| 9. A3-015, B3-004 · метаданные ZIP | `reader.cpp:101–107,160–173` ограничивает только `cd_size`, затем сохраняет все `local_extra`. Поля копируются в адаптерах и нужны `writer.cpp:265` для raw-копии. `ZipLimits` и v6 не содержат отдельного предела локальных полей. | Согласовать проверку `cd_size + Σ local_extra.size()` до чтения очередного переменного блока по существующей гипотезе `max_directory_bytes`, с защитой от переполнения и прежним обозначением лимита. Это расширяет смысл предела. Подтвердить применение и при строгом открытии ZIP, включая пробу, с сохранением диагностики лимита по ADR-0039. Не отбрасывать extra fields. |
| 10. A3-013/B3-003, A3-015/B3-004, A3-016 · `periodic` | `tests/CMakeLists.txt:204–208` обнаруживает обычные GoogleTest через `gtest_discover_tests`. Новое имя теста не даёт метку `periodic`. Раздел «Файлы» не упоминает CMake. Для A3-016 `on_archive_open` считает открытия, число одновременно живых читателей не наблюдает. | Разрешить `tests/CMakeLists.txt` для отдельной регистрации трёх нагрузочных проверок с меткой и исключения их из обычного обнаружения. Не включать эти тесты в автоматическую подготовку `am_schema_scratch` для `schema_check`. Подтвердить дополнение существующих `tests/unit/test_{import_scan,import_plan,import_plan_view,import_run,import_zip,import_archive,zip_reader,archive_host,commit_protocol}.cpp` и `tests/integration/archive_host_fake.cpp`. Для измерения живых читателей использовать локальный счётчик времени жизни через тестовые хуки. Корпус дополнять только новыми случаями. |
| 11. Д-2 · время запуска | В `tests/unit/test_archive_host.cpp:17–26,46–64` после `949e128` запас 30 с есть только у `crash/garbage/json` в одном цикле. Другие вызовы `fake()` наследуют 500 мс, включая `flood`, `extract-hang` и тесты протокола. `Process::start` (`host_process.cpp:233–242`) ставит срок до запуска. `hang` молчит до `hello`, `flood` начинается после запроса извлечения (`archive_host_fake.cpp:42–59,133–142`). | Отделить время запуска в тестах. Для обычных режимов применять существующий запас, для `flood` отсчитывать проверяемый интервал с начала передачи данных через тестовые часы. Для `hang` отделить запуск фиктивного процесса сигналом готовности вне протокола до `hello`, сохранив 500 мс, возврат до 5 с и проверку кода и имени предела. Разрешить тестовый источник времени в `include/am/storage/archive/host_client.hpp`, если нужен для управления сроком. Производственный срок по умолчанию сохранить. |
| 12. Общая инвентаризация и T-045 | `scan_sources` и `inventory_zip_entries` обслуживают также анализ и lookup. При изменении результата обработчика `import_pipeline.md:20` требует повысить версию для `--reuse`. Реестр `src/services/analyze/handlers.cpp:5–17` вне разрешённых файлов, сейчас `filesystem=1`, `zip=3`, `archive_host=3/1/…`. | Разрешить этот файл и проверку в `tests/unit/test_analyze.cpp` для тех обработчиков, чьи наблюдаемые результаты изменятся из-за проверки источника, имён томов или предела ZIP. Изменения, касающиеся только исполнения импорта, версий не требуют. |

### Остальные результаты сверки

- **A3-002.** В `zip_scan.cpp:499–502,565–568` проверка `input_container` обязательна только в режиме исследования. `is_archive` дополнительно распознаёт gzip, xz, bzip2 и zstd. Для вложенных записей достаточно сохранять `archive_entries[].detected` и решение о файле, создавая `archives[]` только для четырёх семейств v6. В `zip_execution.cpp:326` уже применяется этот набор. Существующий пример `payload.gz` в `tests/unit/test_analyze.cpp:148–150` остаётся без `container`.
- **A3-004.** `deferred` и заполнение `has_unavailable` (`run.cpp:120–165`), а также снятие вопроса кодировки (`plan.cpp:796–801`) обходят все записи. Активность вложенного архива уже определяется по цепочке `expand` в `zip_execution.cpp:72–85` и `needs_host`. Тот же отбор нужен при разрешении вопросов. Самостоятельное `action=ask`, совпадения v6 и решения активных записей остаются в силе.
- **A3-007.** `ScanEnd` в `scan.cpp:790–802` читает `scanner.incomplete`. После `inventory_zip_entries` на строке 857 окончательная полнота есть в `plan.value["scan"]["completeness"]`. Для события достаточно сохранить её перед возвратом.
- **A3-013/B3-003.** В `scan.cpp:382–440` до повторной проверки числа узлов накапливаются все имена и полные пути. Ограниченный отбор первых имён по прежнему сравнению display/native с учётом оставшихся мест и уже отложенных соседей позволяет сохранить порядок обхода. Нужны проверки отмены при перечислении и отметка об усечении даже при пустой очереди.
- **A3-016.** В `zip_scan.cpp:618–705` открываются префиксы всех групп до первого потребителя. Простое извлечение из карты вместо копирования на строках 741 и 833 не уменьшит уже достигнутый пик. Нужна обработка префиксов по мере открытия с сохранением порядка выдачи, отката неподтверждённой группы и числа открытий из `test_import_archive.cpp:130–151,191–201` (T-044).
- **Д-1.** `TempArea` пока только задаёт путь и удаляет дерево (`zip_scan.cpp:136–142,725–727`, `zip_execution.cpp:103`). Уборщик проверяет возраст и занятость файлов (`protocol.cpp:1019–1054`). Подходит маркер с разделяемой блокировкой на POSIX и без разрешения удаления на Windows на весь срок существования области. Маркер должен быть захвачен до использования области, а его занятость проверена до удаления любого потомка. Сохранить ленивое создание при скане без временных файлов, уборку прежних областей без маркера, `orphan_age`, `preserve_orphans` и границу §7 `fs_support.md`. Проверить живую пустую область и оставшуюся после завершения процесса.
- **Д-3.** Изменений `query.v1`, `find-result.v1`, `metadata-edit-result.v1`, планов v1–v6, остальных опубликованных схем и golden ZIP не требуется. **A3-011/B3-001** по отчёту 10 §4 и `T-064-import-plan-memory.md:19` закреплены за T-064, в 20 строк T-080 не входят.

### Действующие ожидания тестов и корпуса

Изменений существующих ожидаемых результатов при предложенных уточнениях не выявлено.

- `tests/unit/test_paths.cpp:64–72` требует сохранения NFD в `MappedPath.zip_path` при коллизии. Поэтому нормализацию назначения следует делать до вызова маппера в импорте. В `test_import_run.cpp:489–497,713–732` сохраняются единственное переименование корня с причиной `collision`, исходные `path_raw` / `name_raw` и `encoding` для повреждённого UTF-16.
- В `test_import_run.cpp:101–149` файл с именем `link` явно получает `kind=symlink`. Его `problem.code=link_not_followed` остаётся верным. В `test_import_zip.cpp:249` и `test_import_archive.cpp:636` сохраняется `special_not_materialized`. В `tests/fixtures/import/{ch-links,ch-case-collision,ch-long-paths}/expected.json` остаются соответственно `not_processed`, `included_renamed/collision` и `included_renamed/path_too_long`.
- `test_import_zip.cpp:517–534` проверяет одно списание манифеста в отдельной пробе. `test_zip_writer.cpp:156–167,226–250` проверяет перенос `local_extra`. У `test_import_plan.cpp:181` остаётся вопрос при совпадениях v6. Контроль побайтовой публикации остаётся в `ImportScan.PublishedPlanBytesEqualLegacySerializer`.
- Новые сценарии записи можно провести на синтетических возможностях по примеру `ImportZipRun` (`test_import_zip.cpp:63–71`). У `ImportRun` есть безусловный пропуск вне Windows. Для байтов POSIX отдельно проверить кодирование без создания файла и использовать существующую проверку сохранности имени на ФС. Новых пропусков в `tests/ci_allowed_skips.json` и правок генерации схем не планируется.

### Проверки исходной базы и критерии приёмки

1. Сопоставление находок с кодом выполнено. Таблица с новыми тестами, исходами и коммитами исправлений ожидает решений по сверке. Первыми остаются A3-001…A3-004.
2. Изменены только отчёт и статус. Прежние тесты не изменены. Прогоны ниже не устанавливают, что находки устранены.
3. **Windows.** `tools\build_min.cmd --offline --ci` — **196 PASS, 0 FAIL**, код 0. Прошли в том числе `schema_check` и `golden_regen_check`.

```text
100% tests passed, 0 tests failed out of 196
Total Test time (real) =  67.41 sec
req_report: 44 IDs, 196 tests, 47 without req, 0 invalid IDs
```

**Д-2, Windows.** `ctest --preset win-debug-min -R ArchiveHost -j 8 --repeat until-fail:10 --output-on-failure` — 13 тестов по 10 раз, **130 PASS, 0 FAIL**. Параллельно шли Windows-тесты и конфигурация WSL. Ninja не потребовалась перекомпиляция. Сбои T-068 в этом прогоне не повторились, их причина не установлена. Повтор после правок под нагрузкой компиляции остаётся обязательным.

```text
100% tests passed, 0 tests failed out of 13
Total Test time (real) =  10.68 sec
```

**WSL.** Первый запуск остановлен после того, как `schema_check` через `FIXTURES_REQUIRED am_schema_scratch` добавил к выборке посторонние тесты, включая `AnalyzeReal.Rar5ElevenVolumes` из реестра. В итоговом запуске отключено автоматическое добавление этой группы, список 35 тестов предварительно проверен через `ctest -N`.

```sh
filter='^(ArchiveHost[.]|ImportScan[.](LinksAndCycles|RawInvalidNames|UnavailableRootCancellation|TelegramContext|ReadyAssetsAreSeparated|PublishedPlanBytes|LibraryOverlap|StableByteOrder)|ImportZipScan[.]CompressedNested|ImportZipRun[.](StoredDeflateAndDuplicate|NestedPreserve|OuterExclude|NestedPrefix)|ImportArchiveRun[.]Telegram(CopySuffixPartitions|UnavailableHost)|ZipReader[.]LimitsBefore|ZipInput[.](ContextualOwnManifest|UnsafePaths)|CommitProtocol[.]OrphanImportAreas|golden_zip$|golden_regen_check$|schema_check$)'
bash tools/build_linux.sh cli --offline --ci -LE 'periodic|real' -FS '^am_schema_scratch$' -j 3 -R "$filter"
```

**34 PASS, 0 FAIL, 1 SKIP**, код 0. На DrvFS прежний тест `ImportScan.RawInvalidNamesArePreservedWhenTheFilesystemRetainsThem` пропущен из-за нормализации имени до перечисления. Проверка A3-014 на ФС, сохраняющей исходные байты, остаётся для ext4.

```text
100% tests passed, 0 tests failed out of 35
Total Test time (real) =  50.49 sec
The following tests did not run:
    436 - ImportScan.RawInvalidNamesArePreservedWhenTheFilesystemRetainsThem (Skipped)
```

4. В WSL прошли `golden_zip`, `golden_regen_check`, `schema_check` и `ImportScan.PublishedPlanBytesEqualLegacySerializer`. Опубликованные файлы не менялись. Полная проверка после исправлений и повторы новых тестов с процессами и потоками остаются до сдачи реализации.
