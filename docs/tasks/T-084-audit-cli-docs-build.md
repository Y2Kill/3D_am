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
