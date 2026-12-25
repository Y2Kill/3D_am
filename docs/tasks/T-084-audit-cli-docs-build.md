# T-084. Аудит: контракты CLI, документация, сборка, тесты

**Исполнение:** по `AGENTS.md` в ветке `codex/T-084`.

**Статус:** in_progress · **Веха:** укрепление перед M5 (итог аудита T-061) · **Когда:** до T-077 (приёмка M5); раньше — когда в очереди окно · **Основание:** [отчёт 10](../reports/10_audit_before_M5.md), разделы 3 и 5; ADR-0024, ADR-0032, ADR-0034; `docs/user/cli.md`, `docs/specifications/versioning.md`, `tools/arch_check`

**Модель Codex:** Astra 6.3, High. Новый чат на задачу.

## Зачем

Независимый аудит T-061 нашёл в этой области 28 находок (с повторами сеанса B). Подробности каждой — нарушенный контракт, ожидание, факт, доказательства, воспроизведение, направление исправления — в исходном отчёте под тем же ID. Серьёзность — после пересмотра управляющим (отчёт 10, раздел 3).

## Находки

| ID | Класс | Серьёзность | Место (база `76e65da`) | Подробности |
|---|---|---|---|---|
| A7-002 | defect | high | `src/storage/repository/repository.cpp, check_container, line` | [A-A7-cli-contracts.md](../reports/t061/A-A7-cli-contracts.md) |
| A7-003 | defect | high | `src/application/cli/main.cpp, render, lines: 478-490` | [A-A7-cli-contracts.md](../reports/t061/A-A7-cli-contracts.md) |
| A7-004 | defect | high | `src/application/cli/main.cpp, render / main, lines: 475-495` | [A-A7-cli-contracts.md](../reports/t061/A-A7-cli-contracts.md) |
| A7-001 | defect | medium | `src/application/common/diagnostics.cpp, export_diagnostics, ` | [A-A7-cli-contracts.md](../reports/t061/A-A7-cli-contracts.md) |
| A7-005 | defect | medium | `include/am/storage/repository/repository.hpp, VerificationRe` | [A-A7-cli-contracts.md](../reports/t061/A-A7-cli-contracts.md) |
| A7-006 | defect | medium | `src/application/common/asset_service.cpp, extract_asset, lin` | [A-A7-cli-contracts.md](../reports/t061/A-A7-cli-contracts.md) |
| A7-007 | defect | medium | `src/application/cli/main.cpp, print_text, lines: 351-404` | [A-A7-cli-contracts.md](../reports/t061/A-A7-cli-contracts.md) |
| A7-008 | defect | medium | `src/application/cli/main.cpp, main, lines: 412-425` | [A-A7-cli-contracts.md](../reports/t061/A-A7-cli-contracts.md) |
| A7-014 | defect | medium | `docs/user/cli.md, Restore selected assets or user data, line` | [A-A7-cli-contracts.md](../reports/t061/A-A7-cli-contracts.md) |
| A8-001 | defect | medium | `file:src/application/cli/main.cpp,symbol:analyze callback,li` | [A-A8-system.md](../reports/t061/A-A8-system.md) |
| A8-002 | defect | medium | `file:src/application/cli/CMakeLists.txt,symbol:am_cli,lines:` | [A-A8-system.md](../reports/t061/A-A8-system.md) |
| A8-003 | defect | medium | `file:tools/arch_check/arch_check.py,symbol:check_cmake_graph` | [A-A8-system.md](../reports/t061/A-A8-system.md) |
| A8-004 | defect | medium | `file:tests/CMakeLists.txt,symbol:поиск GTest и досрочный ret` | [A-A8-system.md](../reports/t061/A-A8-system.md) |
| A8-005 | defect | medium | `file:vcpkg.json,symbol:dependencies,lines:7–20` | [A-A8-system.md](../reports/t061/A-A8-system.md) |
| A8-006 | defect | medium | `file:tests/unit/test_error.cpp,symbol:Error.CodeNamesAreUniq` | [A-A8-system.md](../reports/t061/A-A8-system.md) |
| A8-007 | defect | medium | `file:tests/CMakeLists.txt,symbol:cli_import_run,lines:441–4` | [A-A8-system.md](../reports/t061/A-A8-system.md) |
| A8-008 | defect | medium | `file:tests/schema/schema_check.py,symbol:relations_validator` | [A-A8-system.md](../reports/t061/A-A8-system.md) |
| A8-013 | defect | medium | `tests/unit/test_analyze_real.cpp, real, lines: 20–90` | [A-A8-system.md](../reports/t061/A-A8-system.md) |
| INS-001 | defect | medium | `tests/unit/test_archive_input.cpp, ArchiveInput.ExistingZipO` | [A-instrument-sanitizers.md](../reports/t061/A-instrument-sanitizers.md) |
| A7-009 | defect | low | `src/application/cli/main.cpp, presentation, lines: 495-498` | [A-A7-cli-contracts.md](../reports/t061/A-A7-cli-contracts.md) |
| A7-010 | defect | low | `docs/specifications/versioning.md, Матрица возможностей форм` | [A-A7-cli-contracts.md](../reports/t061/A-A7-cli-contracts.md) |
| A7-011 | defect | low | `docs/user/cli.md, Recovery and library verification / Backup` | [A-A7-cli-contracts.md](../reports/t061/A-A7-cli-contracts.md) |
| A7-012 | defect | low | `docs/user/cli.md, Library operation log / Import a ready ass` | [A-A7-cli-contracts.md](../reports/t061/A-A7-cli-contracts.md) |
| A7-013 | defect | low | `schemas/manifest-1.0.schema.json, description, lines: 3-5` | [A-A7-cli-contracts.md](../reports/t061/A-A7-cli-contracts.md) |
| A8-009 | defect | low | `file:tests/unit/test_command_registry.cpp,symbol:CommandRegi` | [A-A8-system.md](../reports/t061/A-A8-system.md) |
| A8-010 | risk | low | `file:tests/CMakeLists.txt,symbol:find_package / FetchContent` | [A-A8-system.md](../reports/t061/A-A8-system.md) |
| A8-011 | recommendation | low | `file:src/services/import/plan.cpp,symbol:parse_plan_view,lin` | [A-A8-system.md](../reports/t061/A-A8-system.md) |
| A8-012 | recommendation | low | `file:src/services/analyze/schema_data.hpp,symbol:analysis_sc` | [A-A8-system.md](../reports/t061/A-A8-system.md) |

Номера строк в отчётах относятся к `76e65da`. Перед правкой исполнитель сверяет их с текущим `main`.

## Решения управляющего

- **A7-002** (`verify` с выбором несуществующего FileID даёт успех) и **A7-004** (ошибка записи в stdout не меняет код выхода) — сначала: это ложный успех.
- **A7-001** — экспорт диагностики не публикует документ, который не проходит собственную схему.
- **A8-001** (обработчик CLI сам собирает запрос сервиса) — К-15: логика переносится в `application`, тот же вызов будет у GUI.
- **A8-003, A8-004, A8-005, A8-007** — сборка и тесты: `arch_check` проверяет весь граф, отсутствие GTest не скрывает тесты молча, CTest-цели не склеивают разные проверки.
- **INS-001** — исправление теста (объект `verification()` сохраняется в локальную переменную).
- **A7-013** (в описании опубликованной схемы 1.0 осталось «Not a published schema»): схема 1.0 неизменна. Исправление — только решением управляющего, отдельной строкой в `versioning.md` (например, опечатка в `description` без изменения правил). До решения — остановка-сверка.
- Документация (A7-009…A7-012, A7-014): исправления текста `docs/user/cli.md` и `--help`.

## Вне объёма первой передачи (2026-12-24)

Эти пункты затрагивают опубликованные контракты и ждут решения владельца. Исполнитель их не делает и из-за них не останавливается, в таблице отчёта — «перенесено»:

- **A7-013** — описание в опубликованной схеме 1.0;
- **Д-5** — новая `minor` для `diagnostics.v1`.

Если другая находка требует изменить опубликованный контракт, исполнитель переносит её так же, с причиной, и продолжает остальные.

## Дополнения управляющего после аудита

Замечания приёмок T-063…T-065 и пробы параллельного CTest на сервере (2026-12-17). Номер — для отчёта исполнителя.

- **Д-1. Медленная подготовка теста заданий.** `JobsExecutor.IdleSchedulingSelectsSameRowsWithTenThousandCompletedJobs/true` (`tests/unit/test_jobs.cpp`) делает 30 000 отдельных фиксаций SQLite (10 000 × `enqueue` + 2 `transition`). На сервере с ext4 тест идёт 880–915 с из ~4330 с всего прогона, в Windows — около 100 с. Это нижний предел параллельного прогона.
  - Подготовку 10 000 завершённых заданий выполнить одной транзакцией (тестовый помощник или прямой SQL в тестовой базе) так, чтобы записи были неотличимы от созданных через `IJobStore`.
  - Проверка теста (число запросов и строк планировщика, отсутствие выборки без фильтра) не меняется.
  - Замерить время до и после в Windows; на Linux — управляющий.
- **Д-2. Тесты `FaultProcess.*` под параллельной нагрузкой.** При `ctest -j 16` вспомогательный `seed` не укладывается в 30 с (`tests/unit/run_fault_process.py`). Серверная приёмка запускает метку `fault` последовательно. Достаточно записать это правило в `docs/plan/` (раздел о прогонах) и в комментарий у `add_test`. Предел 30 с не увеличивать без замера.
- **Д-3. GCC-предупреждения в тестах** (`-Wmisleading-indentation`, `-Wdangling-else`, `-Wconversion`, неиспользуемые функции) — в `test_commit_protocol.cpp`, `test_import_archive.cpp`, `test_backup_epoch.cpp` и др. Исправить без изменения проверок.
- **Д-4. `add-ready` и ZIP без бита 11** (замечание приёмки T-063): `am add-ready` принимает ZIP, имена которого не помечены как UTF-8, а затем `features build` даёт `source_changed`. Сверить с ADR-0041 и правилами V1 формата 1.0; исправление или остановка-сверка.
- **Д-5. Каталог настроек в экспорте диагностики** (решение С-5 сверки T-070): добавить в `diagnostics.v1` путь каталога настроек пользователя и причину выбора (`--config-dir` / `portable.flag` / каталог ОС), обезличенно (относительно exe или с `~`). Схема закреплена (`versioning.md`, строка 11) и запрещает дополнительные поля, поэтому нужна новая `minor` по `versioning.md`; точка вызова — CLI и окно. Проверки — `tests/unit/test_logging_services.cpp`, `tests/cli/test_logging_cli.py`.

### Наблюдения владельца на реальном импорте (2026-12-19)

- **Нет хода выполнения.** *(Перенесено в T-090, Р-3, 2026-12-19.)* `am import run` печатает только «Job started … running»; у задания `import.asset` поле `progress` пустое (`done/total/stage` = null) всё время сборки ZIP. Ассет 26 ГБ исходников (19 архивов, 1064 записи) собирается минутами без единого вывода. Нужно: стадии и счётчики `import.asset` (файлы/байты, текущий архив) в `progress` задания и строка хода в CLI (на TTY — перезаписываемая, в `--json` — события). Окно импорта (T-075) использует тот же `progress`.
- **Целая папка стала одним ассетом без предупреждения.** Профиль `default` предлагает один кандидат на корень; корень из 10 моделей и 19 архивов ушёл одним кандидатом 26 ГБ. Нужно: предупреждение сканирования при крупном кандидате (порог-гипотеза — много подкаталогов верхнего уровня или архивов, крупный объём) с подсказкой `--profile telegram` или передачи подкаталогов; в справке `import scan` — пример «по ассету на подкаталог». Не автоделение: правило границ ассета остаётся за профилем.

### Пустые каталоги и файлы блокировок после удаления (владелец, 2026-12-23)

В библиотеке владельца 74 каталога в `assets/`, 29 из них пустые; все 29 соответствуют 42 ассетам, удалённым из корзины навсегда (каталог — последние два символа AssetID). Там же, в `.am/locks`, остались 42 файла блокировок этих ассетов по 0 байт. Данные не повреждены, место не занято, но пользователь видит лишнее.

- После успешного `purge` и после перемещения в корзину удалять каталог ассета в `assets/`, если он пуст. Только удаление пустого каталога (`rmdir`), без проверки «пуст» отдельным шагом и без рекурсии: каталог с любым содержимым, в том числе чужим, остаётся.
- Гонка: создание ассета или восстановление из корзины в тот же каталог не должно падать, если каталог исчез между его созданием и записью файла, — повторить создание.
- Уже накопленные пустые каталоги убираются при открытии библиотеки на запись; ошибка уборки не мешает открытию и не выводится пользователю (запись в журнал уровня `debug`).
- Файлы блокировок удалённых ассетов убирать только там, где доказано, что их никто не держит и не ждёт: удаление файла, который другой процесс уже открыл для блокировки, ломает взаимное исключение. Если безопасного места нет — оставить как есть и записать причину в отчёт.
- Тесты: удаление последнего и не последнего ассета каталога, чужой файл в каталоге, одновременные создание и удаление в одном каталоге, сбой между удалением ZIP и каталога, библиотека только для чтения.

### Открытие ассета с тысячами файлов (приёмка T-106, 2026-12-23)

Ассет на 10 000 файлов: от выбора до полного списка Files — 9,0 с в Release, 130 с в Debug (синтетика, Windows, по одному прогону; T-106 замедления не добавила). В Debug из 74 с на чтение подробностей заполнение списка заняло меньше 2 с, то есть основное время — `CatalogSession::details`. Найти, что растёт быстрее числа файлов, и исправить; если рост линейный — показывать список частями или ход загрузки. Норматив не назначается; замер до и после через `filesTiming`.

### Разделитель строк в `--json` на Windows (С-2 T-089, 2026-12-19)

- `am find --json` (и, вероятно, остальные команды с JSON/JSONL) пишет через текстовый `std::cout`: в Windows строки оканчиваются на CRLF, в Linux — LF. Одна и та же библиотека даёт разные байты выдачи на двух ОС. Решить для CLI целиком: двоичный stdout (LF) для машинной выдачи `--json` во всех командах при старте программы, тест разделителя для нескольких команд; человекочитаемый вывод — по решению при подготовке. Проверить, не опирается ли на CRLF какой-либо опубликованный тест или документ.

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

- `src/application/cli/**`, `src/application/common/**`, `include/am/storage/repository/repository.hpp` (только A7-005), `tests/**` (A8, INS), `tools/arch_check/**`, `vcpkg.json` (A8-005, решение — в отчёт), `docs/user/cli.md`, `docs/specifications/versioning.md`.
- `docs/tasks/README.md` (статус), этот файл (отчёт).

## Отчёт исполнителя

### Первая передача. Сверка 2026-12-25

Ветка `codex/T-084`, HEAD и `main` совпадают на `9e32331`. Патч `.cache/t084/01-preflight.patch` содержит отчёт и два статуса. Коммитов нет. Статус `review` относится к сверке по п. 2 и 4 `AGENTS.md`. Код и тесты не менялись.

### Вопросы

#### Сверка

| Пункт задачи | Что в текущем коде или контракте | Предлагаемое уточнение |
|---|---|---|
| A7-002, A7-005 | Вне «Файлов» остался `src/storage/repository/repository.cpp`. В нём общие для CLI и API `check_container` и `verification_json`. В выборке `registered()` смешаны FileID и AttachmentID. При отказе до `classify` отчёт по умолчанию содержит `supported`, а сериализатор всякое другое значение превращает в `newer_minor`. | Разрешить этот файл и `include/am/storage/repository/repository.hpp` для обеих находок. Для A7-002 считать только текущие `files[].id`, повторы объединять, отсутствующие ID показывать по одному как `v4[].{id,path:"",status:"unverifiable"}`, итог `partial` и выход 3 при отсутствии других ошибок. Подтвердить представление, поскольку §12 определяет V4 по потокам, а у отсутствующего ID потока нет. Для A7-005 предложено `format_support:"unknown"` до классификации, прежние ошибки неподдерживаемой версии сохранить. Словарь для раннего отказа не задан. |
| A7, Д-1…Д-4, уборка, Files, LF | Разрешение `tests/**` ограничено A8 и INS. Нужны также проверки CLI и хранилища, подготовка SQLite, правки предупреждений и замер GUI. В указаниях владельца отдельно названы журнал изменений и локализация. | Распространить `tests/**` на все пункты T-084, включая `tests/CMakeLists.txt`, `tests/cli/`, `tests/unit/`, `tests/gui/`. Внести в перечень уже указанные владельцем `CHANGELOG.md`, `resources/messages/en.toml`, `src/application/gui/i18n/am_gui_en.ts` и результат работы генератора `src/application/gui/i18n/messages_catalog.cpp`. |
| A7-001 | T-054 и `tests/unit/test_logging_services.cpp:LogsRemovedAfterListingAreSkippedAndReported` требуют два пропуска в отчёте с `reason=disappeared` и размер 2 у `diagnostics.json.unavailable`. Схема v1 допускает только `cloud_placeholder` и запрещает пустой массив. В `docs/architecture/logging.md` списки отчёта и ZIP совпадают. | Сохранить оба пропуска в `DiagnosticReport`, CLI и текстовой сводке. В ZIP включать только допустимые v1 причины, при отсутствии таких причин опускать поле. Согласовать изменение именно ожидания `metadata["unavailable"]` в тесте и уточнение в `docs/architecture/logging.md` управляющим. Проверять готовый ZIP при ротации и смешанном случае. Если списки должны оставаться одинаковыми, перенести по правилу опубликованных контрактов. |
| A7-010, A7-011 | `docs/specifications/versioning.md` назван в задаче, но п. «Неизменяемые правила» оставляет спецификации управляющему. В матрице одновременно есть «≥ 2.0» и «major ≠ 1» с разным `recognize`. В строке 5 указан `assets.format_version`, фактически в `schemas/sql/index.sql` есть `format_major` и `format_minor`. | Правку реестра оставить управляющему. Разделить чужой FormatID и известный FormatID с неподдерживаемым major, указать действительные столбцы. Исполнителю оставить CLI и проверки. |
| A8-001 | В `main.cpp:1354–1374` создаётся `am::analyze::Request`, вызывается `run` и собирается `AssetOutcome`. Публичного объявления в `include/am/application/` нет. `src/application/CMakeLists.txt` перечисляет исходники явно. | Разрешить `include/am/application/import_service.hpp` для общей операции анализа рядом с `load_import_profile`. Реализация в существующем `common/import_service.cpp` обойдётся без правки CMake приложения. |
| A8-005 | `cli11` и `gtest` безусловны в `vcpkg.json`. В корневом `CMakeLists.txt` вызов `project()` запускает toolchain раньше `include(AmOptions)`. В `CMakePresets.json` заданы списки функций архивов и изображений. Один манифест не знает значений опций CMake. | Разрешить корневой `CMakeLists.txt` для выбора функций vcpkg до `project()` по `AM_BUILD_TESTS` и `AM_BUILD_CLI AND AM_WITH_CONTAINER` с действующими умолчаниями. Сохранить остальные функции пресетов и проверить переключение опций в том же каталоге сборки. |
| A8-007 | В `tests/cli/test_import_run_cli.py` теперь пять методов. Четыре вызывают `prepare()` с пропуском вне Windows, включая новый `test_redirected_progress_is_text_on_stderr`. Только `test_invalid_and_overlapping_plan` независим от записи. В `tests/ci_allowed_skips.json` этих имён нет. | Выделить пять CTest с префиксом `cli_import_run_`. Для `linux-cli` добавить только четыре точных допуска по суффиксам `redirected_progress_is_text_on_stderr`, `run_and_repeat`, `enqueue_and_jobs_run`, `deferred_and_failed_results`. Сохранить обязательный запуск `invalid_and_overlapping_plan` и трассировку. |
| A8-011, A8-012 | Обе рекомендации требуют выхода в services. У `PlanView::archive_for_entry` нет вызовов в дереве, но метод публичный. Литерал `analysis_schema` всё ещё дублирует файл схемы. | Для A8-011 разрешить `src/services/import/plan.cpp` и `include/am/services/import/plan_view.hpp`, сохранить метод с поиском по требованию. Для A8-012 разрешить `src/services/CMakeLists.txt`, `src/services/analyze/schema.cpp` и удаление `src/services/analyze/schema_data.hpp` в пользу генерации как у relations. Нормативный JSON не меняется. Альтернатива — перенести рекомендации. |
| Д-2, Д-3 | Раздел «Файлы» не включает `docs/plan/`. В T-064 упомянут также `tests/unit/test_import_zip.cpp`. GCC под WSL здесь недоступен. | Разрешить `docs/plan/fault_matrix.md` для правила последовательного запуска метки `fault` вместе с комментарием в `tests/CMakeLists.txt`. Сохранить 30 с. По Д-3 ограничиться предупреждениями тестов, включая `test_import_zip.cpp`, итог GCC проверит управляющий. |
| Д-4 | ADR-0041 касается входных архивов. Для готового ассета бит 11 обязателен по ADR-0035 п. 6 и §1 спецификации. `src/storage/asset_zip/profile.cpp` уже диагностирует отсутствие бита, но `repository.cpp:1187–1209` принимает копию без этой проверки. `reader.cpp:137` не заполняет `utf8_name`, по которому строится карта в `src/services/match/image_features.cpp:66`. | Разрешить проверку бита 11 в верификаторе копии `import_ready` до публикации с `v1=failed`, `am.repo.import_invalid`. Сохранить отказ `not_own` для чужого ZIP и правила декодирования входных архивов. Не расширять отказ на другие нарушения профиля или все команды без отдельного решения. |
| Крупный кандидат | T-111 и ADR-0055 добавили `folders`, сохранив `default`, `telegram` и план v6. В `import_service.cpp` и `main.cpp:1337–1342` есть сводка уверенности, отдельного предупреждения о размере нет. `telegram` считает первый уровень контекстом, модели ищет уровнем ниже. Пороги, сочетание признаков и действие при `--single` не заданы. | Уточнить пороги-гипотезы для числа непосредственных подпапок, архивов и объёма, способ подсчёта байтов и профили. Предлагается любой из признаков для `default` без явного `--single`, предупреждение в stderr без правки плана и JSON. Для одного ассета на подпапку показать передачу подпапок отдельными корнями. |
| Пустые каталоги | Создание, восстановление, перемещение и удаление реализованы в `src/storage/commit/protocol.cpp` (`ensure_directory`, `replace_file`, `move_no_replace`, `commit_lifecycle`). Владелец записи определяется в `src/storage/library/library.cpp:Library::open`. Оба файла вне перечня. §7 `fs_support.md` требует сброса родителя на POSIX. | Разрешить оба файла. Убирать только каталоги вида `assets/<два шестнадцатеричных символа>` после успешной операции и при открытии на запись, с защитой от ссылок и сбросом родителя. Повторить создание при исчезновении каталога до публикации. Для гонки и сбоя использовать существующие `before_replace` и `after_replace`. Файлы блокировок оставить по условию задачи, поскольку открытый дескриптор ожидающего процесса исключить нельзя. |
| Files на 10 000 файлов | В `catalog_session.cpp:39` есть снимок, затем `draft_suggestions` через `src/services/metadata/suggestions.cpp:533` повторно открывает снимок. `preview_sources` в `src/services/catalog/query_service.cpp:838` сортирует все файлы ради использования одного хеша. Это наблюдения по коду, характер роста ещё не измерен. `filesTiming` находится в `tests/gui/test_gui.cpp:5812`. | Разрешить по результату замера затронутые функции этих сервисов и соответствующие объявления в `include/am/services/`. Для линейного случая согласовать вариант показа хода в `src/application/gui/inspector.cpp`, `inspector.hpp`, справку `docs/user/gui/`, `help.hpp` и GUI-тесты по ADR-0047. Проверки ревизии, хеша и поколения сохранить. |
| LF в `--json` | `tests/cli/test_diagnostic_placeholders_cli.py:61–67` в `cli_diagnostic_placeholders_unchanged` требует в Windows CRLF и для `normal_json`, и для `actual` основной программы и драйвера. В документах требования CRLF для JSON не найдено. | Уточнить исключение к критерию 4 для последнего разделителя машинной выдачи. Сравнивать все прежние байты JSON с LF на обеих ОС, текст по-прежнему с системным окончанием. Добавить проверки JSON и JSONL, включая `find`. |

### Находки и критерии приёмки

Состояние до исправлений. В таблице указаны фактические пробы либо места проверки кода. Пробы выполнены существующим `build/win-cli/bin/am.exe` с журналами и временной библиотекой в `.cache/t084/`. Они не заменяют тесты после сборки.

| Находка | Проверка или свидетельство | Исход сверки | Коммит |
|---|---|---|---|
| A7-002 | `asset verify` на `pos-minimal` с текущим FileID и `eeeeeeee-eeee-4eee-8eee-eeeeeeeeeeee` | Воспроизведено. Выход 0, `full`, в V4 только существующий ID. Один отсутствующий даёт 3 без его ID. | — |
| A7-004 | `asset inspect pos-minimal/asset.zip --json` со stdout, открытым только для чтения | Воспроизведено. Выход 0, записано 0 байт, контроль 556 байт с CRLF. | — |
| A7-001 | `diagnostics.cpp:538–625`, схема v1:110 | Подтверждено расхождение при ротации. | — |
| A7-003 | `library add-ready`, по порядку `pos-newer-minor`, `neg-v1-missing-manifest` | Воспроизведено. Выход 4, в корне `am.repo.import_newer_minor`, у отказа `am.repo.not_own_format`. | — |
| A7-005 | `asset verify` на `neg-v1-missing-manifest` | Воспроизведено. Выход 1, `v1=failed`, `format_support=supported`. | — |
| A7-006 | `asset extract` на `neg-v3-asset_times` | Воспроизведено. Выход 1, поля V1–V3 в корне, нет `verification`, `extracted`, `failed`. | — |
| A7-007 | `print_text`, `run_import`, `match_service.cpp` | Нет веток текстовой сводки постановки и сохранения review. T-090 добавила ход выполнения отдельно. | — |
| A7-008 | `asset inspect --json -- --version` и `-- ./--version` для отсутствующего файла | Выходы 2 и 4. Часть про журнал уже исправлена, `--version --json --log-dir .` вернул 0. Сохранить обе перестановки из `test_archive_version_cli.py`. | — |
| A7-009 | `lookup --help` | Обещан один объект для JSON Lines. | — |
| A7-010 | Матрица `versioning.md` | Противоречие сохраняется. | — |
| A7-011 | `cli.md:688`, DDL index 5 и state 3 | Текст про замену индекса уже обновлён. Остались schema 2 у расписания и имя столбца в реестре. | — |
| A7-012 | `cli.md:291–325,401,884` | Раздел журнала обновлён. Осталось обещание независимых копий в будущем. | — |
| A7-013 | Вне первой передачи | Перенесено по постановке. | — |
| A7-014 | `cli.md:795`, `test_backup_restore_assets.cpp:468` | В справке `am.backup.import_current_changed`, в тесте и каталоге `am.repo.import_current_changed`. | — |
| A8-001 | Обработчик `analyze` | Вызов сервиса остался в CLI. | — |
| A8-002 | `src/application/cli/CMakeLists.txt` | Нет зависимости цели от включённого `am_archive_host`. | — |
| A8-003 | `check_cmake_graph` | Полный обход для 7-Zip, для Qt только прямое ребро. | — |
| A8-004 | `tests/CMakeLists.txt:5–10,263` | Ранний выход при отсутствии GTest предшествует проверкам CI. | — |
| A8-005 | Манифест vcpkg и порядок CMake | Обе зависимости обязательны. | — |
| A8-006 | `Error.CodeNamesAreUniqueAndStable` | Отсутствует независимая фиксация кодов 1–9. | — |
| A8-007 | `cli_import_run` | Пять сценариев в одном результате. | — |
| A8-008 | `tests/schema/schema_check.py:936–955`, зависимости CI | Для `date-time` нет обязательной проверки невозможного дня в феврале. | — |
| A8-009 | `CommandRegistry.GrantedPermissionLevelIsEnforced`, `req_report.md` | Нет меток `K-79` и `NFR-14.6.4`. | — |
| A8-010 | `tests/CMakeLists.txt:5–16`, два локальных архива 1.17.0 | Версия поиска и URL_HASH не закреплены. SHA-256 обоих архивов совпал, `65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c`. | — |
| A8-011 | `plan.cpp:773`, `plan_view.hpp:163` | Индекс заполняется, вызовов метода в проекте нет. | — |
| A8-012 | `schema_data.hpp`, `test_analyze.cpp:579` | Две копии, есть проверка семантического равенства. | — |
| A8-013 | `test_analyze_real.cpp:20–90` | Есть размер и mtime, отсутствует сверка SHA-256. Для воспроизведения нужен синтетический том с неверным ожидаемым хешем. | — |
| INS-001 | `test_archive_input.cpp:179–182` | Цикл по подэлементу временного результата сохраняется. | — |
| Д-1 | `test_jobs.cpp:1074–1082` | Цикл с тремя вызовами на запись остаётся. Ветвь SQLite `/true` в min не входит. Замеры до и после предстоят. | — |
| Д-2…Д-4 | См. сверку | Ожидают уточнения границ. | — |
| Д-5 | Вне первой передачи | Перенесено по постановке. | — |
| Крупный кандидат, пустые каталоги, Files, LF | См. сверку | Ожидают уточнения. Ход импорта отдельно закрыт T-090. | — |

### Проверки и отклонения

- Windows, `AM_PYTHON_EXTRA_PATH` указывает на `.cache/pylib`. Исходный `tools\build_min.cmd --offline --ci` дал `99% tests passed, 1 tests failed out of 207`, 206 PASS, 1 FAIL, 50,80 с. Единственный отказ — `schema_check`, `AttributeError: module 'jsonschema' has no attribute 'Draft202012Validator'`. В песочнице отказано в чтении каталога модуля. `arch_check`, `sql_check` и `golden_regen_check` прошли. Журнал `.cache/t084/preflight-min.log`.
- С доступом к модулю `tools\build_min.cmd --offline --ci -R "^schema_check$"` вместе с шестью зависимостями дал `100% tests passed, 0 tests failed out of 7`, 54,13 с. `req_report: 50 IDs, 207 tests, 47 without req, 0 invalid IDs`. Журнал `.cache/t084/preflight-schema.log`.
- Критерии 1–4 остаются открыты до реализации. Исходные схемы, корпус, golden ZIP и эталоны не изменены. У `neg-v1-*/expected.json` нет ожидания `format_support=supported`, у `pos-newer-minor` сохраняется `newer_minor`. Изменения эталонов не требуются.
- По п. 2 `AGENTS.md` работа остановлена до первой правки кода. Итоговые `build_cli`, `golden_zip`, GUI и замеры не выполнялись. WSL недоступен в песочнице, Linux и повторы ×10 выполняет управляющий. Реальные источники и пользовательские библиотеки не открывались.

## Ответы управляющего на сверку (2026-12-25)

Отдельная повторная сверка не нужна. Файлы из колонки «уточнение» разрешены, если ниже не сказано иначе. Пункт, который упёрся в новое препятствие, перенести с причиной и продолжить остальные.

| Пункт | Решение |
|---|---|
| A7-002 | Как предложено: выбираются только текущие `files[].id`, повторы объединяются, отсутствующий ID — `v4[]` с `path: ""` и `unverifiable`, итог `partial`, выход 3 |
| A7-005 | Как предложено: `format_support: "unknown"` до классификации |
| Тесты, `CHANGELOG.md`, сообщения и перевод | `tests/**` и перечисленные файлы разрешены для всех пунктов. Новое сообщение — и в `am_gui_en.ts` с заполненным текстом |
| A7-001 | Как предложено. В отчёте и CLI остаются оба пропуска, в ZIP — только причины, допустимые v1. Ожидание теста и `docs/architecture/logging.md` правит исполнитель. Недостающая причина в v1 — вместе с Д-5, у владельца |
| A7-010, A7-011 | `versioning.md` исправлен управляющим в этой ветке. Исполнителю — CLI, справка и проверки |
| A8-001 | Как предложено: `import_service.hpp` и `.cpp` |
| A8-005 | **Иначе.** В `vcpkg.json` — функции `tests` (gtest) и `cli` (cli11), включённые через `default-features`: обычная сборка и состав пакетов не меняются. Отключение — `VCPKG_MANIFEST_NO_DEFAULT_FEATURES=ON` вместе с опциями CMake; описать рядом с опциями. `project()` и порядок в корневом `CMakeLists.txt` не трогать. Проверка — состав манифеста, без скачивания пакетов |
| A8-007 | Как предложено: пять CTest, четыре точных допуска только для `linux-cli` |
| A8-011 | Метод без вызовов и его индекс удалить: это внутренний интерфейс |
| A8-012 | Как предложено: генерация из файла схемы, сам JSON не меняется |
| Д-2, Д-3 | Как предложено |
| Д-4 | **Иначе.** Приём готового ZIP не ужесточать: `asset verify` такой файл принимает, отказ был бы новым правилом для формата 1.0. Исправить чтение: в нашем контейнере имя — UTF-8, поэтому `features build` и `src/application/common/thumbnail.cpp` сопоставляют записи по имени так же, как проверка потоков, и без бита 11. Тест: ASCII- и не-ASCII-имя без бита, `add-ready` → `features build`. Правила входных архивов (ADR-0041) не меняются |
| Крупный кандидат | Закрыто T-111: границы даёт профиль `folders`, порогов и предупреждения не вводить. В `cli.md`, раздел `import scan`, — пример с `--profile folders` для папки с несколькими моделями, если его ещё нет |
| Пустые каталоги | Разрешены `protocol.cpp` и `library.cpp`. Удаляются только `assets/<2 hex>` через `rmdir`, без рекурсии и без перехода по ссылкам. Файлы блокировок оставить |
| 10 000 файлов | Сначала замер. Если есть рост быстрее линейного или повторное открытие снимка — исправить в указанных сервисах. Если рост линейный — только записать числа; показ хода не делать |
| LF в `--json` | Разрешено изменить ожидание CRLF в `test_diagnostic_placeholders_cli.py`. Остальные байты JSON прежние. Относится и к JSON Lines, и к ошибкам в JSON. Текстовый вывод — с системным окончанием |

A7-013 и Д-5 по-прежнему не делать.

**Порядок патчей:** ложный успех (A7-002, A7-004, LF) → остальные A7 → A8 и INS → Д-1…Д-4 → пустые каталоги → 10 000 файлов → отчёт.
