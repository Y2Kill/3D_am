# 10. Независимый аудит перед M5 (T-061): сводка

**Базовый коммит:** `76e65da` (`main` при создании `codex/T-061`). **Дата:** 2026-12-14.

**Кто выполнял:**
- Сеанс A — Codex, GPT-6.2 Extra High: проходы A1–A8 и проход с санитайзерами.
- Сеанс B — Codex, GPT-6, максимальный уровень: независимый повтор A1 и A3 без доступа к результатам A.
- Сеанс C (сведение) — **управляющий**. Codex дважды не смог его начать: ответ модели скрывал фильтр OpenAI по кибербезопасности («This content can't be shown»), вероятно из-за материалов прохода по недоверенному вводу. Независимость аудита обеспечивают сеансы A и B. Сведение — работа с их готовыми отчётами, и при приёмке управляющий всё равно перепроверяет находки.

**Исходные отчёты:** [`docs/reports/t061/`](t061/) — 11 файлов, перенесены из `.cache/t061/` без изменений. Ссылки внутри них на сырые журналы (`*.log`, `*.tsv`, каталоги сборок) ведут в `.cache/t061/` рабочей машины и в git не входят.

## 1. Итог

- **134 записи, 126 уникальных находок** (8 записей сеанса B повторяют находки A).
- Серьёзность после пересмотра управляющим: **1 критическая, 42 высоких, 68 средних, 15 низких**.
- Классы (до объединения повторов): 88 дефектов, 42 риска, 4 рекомендации.
- **Санитайзеры** (ASan+UBSan и TSan, 353 теста заданий, импорта и архивного хоста):
  - гонок и ошибок памяти в коде проекта нет;
  - одна ошибка в тесте — INS-001, чтение уничтоженного временного объекта;
  - предупреждения TSan относятся к заголовку WAL внутри SQLite, а не к нашему коду (разбор в отчёте санитайзеров).
- **Тестов-воспроизведений в ветке нет**: сеанс A воспроизводил находки во временных каталогах и журналах, но тесты в `tests/audit/` не записал. Поэтому каждая задача на исправление начинает с теста, который воспроизводит находку (раздел 5).

Главный вывод: **хранение надёжно в штатной работе, но не на краях**. Это перенос библиотеки с незавершённым журналом, внешние программы в каталоге библиотеки, отказ питания между переименованием и сбросом каталога, расхождения между WSL и Windows. Единственная критическая находка (A1-002) — именно такой край: после переноса библиотеки восстановление удаляет проверенный ZIP. Перед M5 нужно закрыть хранение, индекс и задания: GUI сделает эти пути обычными для пользователя.

## 2. Полнота: сравнение независимых сеансов

| Область | A | B | Совпало | Нашёл только A | Нашёл только B |
|---|---:|---:|---:|---:|---:|
| Хранение (A1 / B1) | 12 | 5 | 3 (A1-005, A1-007, A1-008) | 9, в том числе A1-001, A1-002 | **B1-001** (замена цели до проверки идентичности), **B1-004** (сброс родителя `assets/` после `mkdir`; близко к A1-009, но другой каталог) |
| Недоверенный ввод (A3 / B3) | 16 | 6 | 5 (A3-006, A3-008, A3-011, A3-013, A3-015) | 11, в том числе все четыре высоких и критическую A3-001…004 | **B3-005** (подмена источника ссылкой между проверкой типа и открытием) |

Вывод: один проход находит заметно не всё. Сеанс B нашёл 3 новые находки в 11 записях, но пропустил самые серьёзные находки A3. Для изменений в хранении и разборе недоверенного ввода независимый повтор оправдан и дальше: в приёмке таких задач управляющий может назначать отдельный проход другой моделью.

**Сверка с известным управляющему** (замечания приёмок и пункты roadmap, которые сеансам показывать было нельзя). Аудит сам нашёл:
- пустые проходы признаков изображений, перечитывающие ZIP (A5-014, A5-015);
- поведение `--hide-decided` (A5-002, A5-010) — оно оказалось не только неописанным, но и неверным (раздел 4);
- срок архивного хоста (A3-006);
- рост `lookup` на копиях (A5-013);
- чтение плана до проверки предела (A3-011, B3-001).

Не нашёл: медленный `rebuild` (T-062, не дефект), память плана импорта на больших входах (T-064), отчёт `rolled_back` у `recover` для изменённой цели (замечание T-041). Последнее, возможно, исправлено T-054; проверить в T-078.

## 3. Пересмотр серьёзности управляющим

«Критическая» оставлена только за находкой, которая **при обычной работе пользователя без посторонних процессов** может привести к потере данных пользователя:

| ID | Аудит | Управляющий | Почему |
|---|---|---|---|
| A1-002 | critical | **critical** | перенос библиотеки с незавершённой фиксацией — обычное действие; восстановление удаляет проверенный ZIP |
| A1-001 | critical | high | нужен второй создатель того же AssetID; в библиотеке один писатель (T-037), значит, речь о внешней программе |
| A1-009, B1-004 | critical | high | потеря имени каталога при отказе питания сразу после первого создания каталога; реальная, но узкая |
| B1-001 | critical | high | сверено по коду (`protocol.cpp` `replace_file`): SHA проверяется до закрытия дескриптора, а переименование идёт по имени. Нужна посторонняя запись в `.am-tmp` в этом окне |
| B1-002 | critical | high | неизвестный `operation` из истории не учитывается при перебазировании. Сейчас такие операции создают только будущие плагины |
| A3-001 | critical | high | расхождение записей плана, а не потеря данных |
| A4-001 | critical | high | резервная копия отказывает на ассете, который сам по себе проходит проверку: отказ в обслуживании, данные целы |
| A5-001 | critical | high | импорт реестра заключений меняет местами стороны пары — порча пользовательских решений, восстановимая повторным импортом |
| A6-010, A7-001 | critical | medium | журнал и экспорт диагностики нарушают свою схему при обрезке строк; на данные не влияет |

Пересмотр сделан по описанию воздействия в отчётах и, для B1-001, по коду. Повторно управляющий находки не прогонял. Остальные оценки аудита приняты; задачи на исправление начинают с воспроизведения, и там оценку можно уточнить.

## 4. Что меняется в уже написанных задачах

- **T-065 п. 2** («описать `--hide-decided`, поведение не менять») **отменяется**. A5-002 и A5-010 показывают, что заключение остаётся `current` после замены содержимого. Это дефект устаревания заключений (ADR-0042, «устаревание выводится при чтении»), его исправляет T-082.
- **T-063** получает A5-004, A5-008, A5-014, A5-015 (признаки изображений).
- **T-064** получает A3-011 и B3-001 (план читается до проверки предела).
- **T-065 п. 1** получает A5-013 (рост `lookup` на копиях с одним SHA).
- **T-062** не меняется. Находки A2 о согласованности индекса идут в T-079, она выполняется раньше T-062 в тех же файлах.

## 5. Задачи на исправление и порядок

| Задача | Область | Находок | Когда |
|---|---|---:|---|
| [T-078](../tasks/T-078-audit-storage.md) | Хранение: протокол фиксации, восстановление, сброс каталогов, перенос библиотеки | 17 | **до M5**, первой |
| [T-079](../tasks/T-079-audit-index.md) | Индекс и библиотека: согласованность с ZIP, миграции, блокировки, `list`/`sync` | 17 | до M5 |
| [T-083](../tasks/T-083-audit-jobs.md) | Задания, ресурсы, журналы, реестр команд, основа | 17 | до M5 (GUI строит центр заданий и реестр команд на этом коде) |
| [T-080](../tasks/T-080-audit-import.md) | Импорт: план, исполнение, скан, архивный хост | 20 | до T-075 (импорт из окна) |
| [T-081](../tasks/T-081-audit-backup-export.md) | Резервные копии, восстановление, экспорт | 18 | до T-074 (резервная копия из окна) |
| [T-082](../tasks/T-082-audit-match.md) | Совпадения, `lookup`, реестр заключений | 10 | до T-073 |
| [T-084](../tasks/T-084-audit-cli-docs-build.md) | Контракты CLI, документация, сборка, тесты | 28 | до T-077 (приёмка M5); раньше — по возможности |
| T-063, T-064, T-065, T-062 | см. раздел 4 | 7 | как было, после T-061 |

Рабочая очередь: **T-078 → T-079 → T-083 → T-062 → T-066 (M5) → T-067 → T-068 → T-080 → T-063 → T-064 → T-065 → T-070 → T-071 → T-081 → T-082 → …** Задачи аудита и M5 перемежаются: каждая задача аудита идёт раньше задачи M5, которая выводит её код в окно.

**Общие правила задач T-078…T-084:**
1. **Сначала воспроизведение.** Для каждой находки — тест, который падает на текущем коде (кроме рисков, где падение требует отказа питания или ОС-гонки: для них — тест на внедрённый сбой по образцу T-036 либо обоснование, почему тест невозможен).
2. Затем исправление и тот же тест, но уже зелёный.
3. Находку можно **отклонить**: доказать, что её нет, тестом или ссылкой на код и контракт. Отклонение — строка в отчёте задачи.
4. Опубликованные контракты (схема 1.0, golden ZIP, `backup.v1`, планы v1–v6, `match-result.v1`, `relations.v1`, `lookup-result.v1`) не меняются. Если исправление требует нового поведения в опубликованном формате, исполнитель останавливается по п. 4 `AGENTS.md`.
5. В отчёте задачи — таблица «находка → тест → исход» (исправлено, отклонено, перенесено с причиной).

## 6. Реестр

Подробности каждой находки (нарушенный контракт, ожидание, факт, доказательства, воспроизведение, направление исправления) — в исходных отчётах [`t061/`](t061/) под тем же ID.

| ID | Класс | Серьёзность: аудит → управляющий | Место | Повтор находки | Задача |
|---|---|---|---|---|---|
| A1-001 | defect | critical → **high** | `src/storage/commit/protocol.cpp, commit_zip, lines: 552–561` |  | T-078 |
| A1-002 | defect | critical | `src/storage/commit/protocol.cpp, recover, lines: 832–838, 87` |  | T-078 |
| A1-003 | defect | high | `src/storage/commit/protocol.cpp, commit_zip, lines: 429–439,` |  | T-078 |
| A1-004 | defect | high | `src/storage/commit/protocol.cpp, recover, lines: 822–825, 87` |  | T-078 |
| A1-005 | defect | medium | `src/storage/commit/protocol.cpp, recover, lines: 878–890, 90` |  | T-078 |
| A1-006 | defect | high | `src/storage/repository/repository.cpp, AssetRepository::copy` |  | T-078 |
| A1-007 | risk | high | `src/storage/repository/repository.cpp, rebase, lines: 1520–1` |  | T-078 |
| A1-008 | risk | high | `src/storage/commit/protocol.cpp, commit_lifecycle, lines: 64` |  | T-078 |
| A1-009 | risk | critical → **high** | `src/storage/commit/protocol.cpp, preserve_file, lines: 218–2` |  | T-078 |
| A1-010 | risk | high | `src/storage/repository/repository.cpp, AssetRepository::open` |  | T-078 |
| A1-011 | defect | medium | `src/storage/fs/publish.cpp, publish_no_replace, lines: 73–88` |  | T-078 |
| A1-012 | risk | high | `src/storage/commit/protocol.cpp, recover, lines: 835–838, 85` |  | T-078 |
| A2-001 | defect | high | `src/services/catalog/indexer.cpp, Catalog::Impl::observe / ~` |  | T-079 |
| A2-002 | defect | high | `src/services/catalog/indexer.cpp, Indexer::read, lines: 458–` |  | T-079 |
| A2-003 | defect | high | `src/services/catalog/indexer.cpp, Indexer::verify, lines: 68` |  | T-079 |
| A2-004 | defect | high | `src/storage/library/library.cpp, schema_present / open_datab` |  | T-079 |
| A2-005 | defect | medium | `src/services/catalog/indexer.cpp, Indexer::sync, lines: 520–` |  | T-079 |
| A2-006 | defect | medium | `src/storage/db/index_store.cpp, mark_row, lines: 184–196` |  | T-079 |
| A2-007 | defect | medium | `src/services/catalog/indexer.cpp, list_candidates, lines: 18` |  | T-079 |
| A2-008 | defect | medium | `src/storage/library/library.cpp, open_database, lines: 371–3` |  | T-079 |
| A2-009 | defect | medium | `src/storage/library/library.cpp, Library::open / open_databa` |  | T-079 |
| A2-010 | defect | medium | `src/storage/library/library.cpp, open_database, lines: 348–3` |  | T-079 |
| A2-011 | defect | medium | `src/application/common/library_service.cpp, list_library, li` |  | T-079 |
| A2-012 | defect | medium | `src/application/common/library_service.cpp, sync_library, li` |  | T-079 |
| A2-013 | risk | medium | `src/storage/library/library.cpp, Library::check_database / m` |  | T-079 |
| A2-014 | risk | medium | `src/storage/library/library.cpp, stale, lines: 310–317` |  | T-079 |
| A2-015 | risk | medium | `src/storage/db/index_store.cpp, IndexTransaction::observed /` |  | T-079 |
| A2-016 | risk | medium | `include/am/services/catalog/indexer.hpp, Indexer::features_ ` |  | T-079 |
| A2-017 | recommendation | medium | `src/application/common/library_service.cpp, rebuild_library,` |  | T-079 |
| A3-001 | defect | critical → **high** | `src/services/import/zip_execution.cpp, append_zip_execution,` |  | T-080 |
| A3-002 | defect | high | `src/services/import/zip_scan.cpp, Inventory, обработка вложе` |  | T-080 |
| A3-003 | defect | high | `src/services/import/run.cpp, формирование FileInput для файл` |  | T-080 |
| A3-004 | defect | high | `src/services/import/run.cpp, deferred, lines: 120–132` |  | T-080 |
| A3-005 | defect | medium | `src/services/import/run.cpp, формирование problem для EntryD` |  | T-080 |
| A3-006 | defect | medium | `docs/specifications/archive_host.md, Transport / ошибки хост` |  | T-080 |
| A3-007 | defect | medium | `src/services/import/scan.cpp, scan_sources / ScanEnd, lines:` |  | T-080 |
| A3-008 | defect | medium | `src/services/import/scan.cpp, Scanner::file, lines: 332–348` |  | T-080 |
| A3-009 | risk | medium | `src/application/common/import_service.cpp, run_import, lines` |  | T-080 |
| A3-010 | risk | medium | `src/services/import/plan.cpp, source_path, lines: 619–630` |  | T-080 |
| A3-011 | risk | medium | `src/services/import/run.cpp, bytes / validate_run_plan / enq` |  | T-064 |
| A3-012 | risk | medium | `src/services/import/scan.cpp, Scanner::file, lines: 291–307` |  | T-080 |
| A3-013 | risk | medium | `src/services/import/scan.cpp, Scanner::walk, lines: 382–391,` |  | T-080 |
| A3-014 | risk | medium | `src/storage/archive/host_client.cpp, ArchiveHostClient::open` |  | T-080 |
| A3-015 | risk | medium | `src/storage/asset_zip/reader.cpp, parse_archive, lines: 99–1` |  | T-080 |
| A3-016 | risk | medium | `src/services/import/zip_scan.cpp, inventory_zip_entries, lin` |  | T-080 |
| A4-001 | defect | critical → **high** | `src/services/backup/verify.cpp, structure, lines: 14–28` |  | T-081 |
| A4-002 | defect | high | `src/application/common/export_service.cpp, export_assets, li` |  | T-081 |
| A4-003 | defect | high | `src/services/backup/verify.cpp, structure / check, lines: 23` |  | T-081 |
| A4-004 | defect | high | `src/storage/library/library.cpp, schema_present / inspect_us` |  | T-081 |
| A4-005 | defect | high | `src/services/backup/restore_assets.cpp, restore_assets, line` |  | T-081 |
| A4-006 | defect | high | `src/services/export/run.cpp, relative_file / execute, lines:` |  | T-081 |
| A4-007 | defect | high | `src/services/export/run.cpp, ExportAsset::run / validate_req` |  | T-081 |
| A4-008 | defect | low | `src/services/backup/verify.cpp, check, lines: 47–67` |  | T-081 |
| A4-009 | defect | medium | `src/services/export/run.cpp, execute / validate_request, lin` |  | T-081 |
| A4-010 | risk | medium | `src/storage/library/backup.cpp, queue_backup_schedule, lines` |  | T-081 |
| A4-011 | risk | high | `src/services/backup/restore.cpp, detail::restore_impl, lines` |  | T-081 |
| A4-012 | risk | medium | `src/services/backup/restore.cpp, detail::restore_impl, lines` |  | T-081 |
| A4-013 | risk | high | `src/services/backup/create.cpp, create / публикация копии, l` |  | T-081 |
| A4-014 | risk | medium | `src/services/backup/restore.cpp, damaged_assets / detail::re` |  | T-081 |
| A4-015 | risk | medium | `src/storage/export/prepare.cpp, prepare, lines: 204–215, 243` |  | T-081 |
| A4-016 | defect | low | `docs/specifications/backup.md, Задание и расписание, lines: ` |  | T-081 |
| A4-017 | defect | low | `src/services/backup/create.cpp, create / checkpoint публикац` |  | T-081 |
| A4-018 | defect | medium | `src/application/common/export_service.cpp, outcome / export_` |  | T-081 |
| A5-001 | defect | critical → **high** | `src/services/match/relations.cpp, import_document, lines: 33` |  | T-082 |
| A5-002 | defect | high | `src/services/match/relations.cpp, decisions / Relations::run` |  | T-082 |
| A5-003 | defect | high | `src/services/match/lookup.cpp, objects / Service::find_for_o` |  | T-082 |
| A5-004 | defect | high | `src/services/match/image_features.cpp, inventory, lines: 75–` |  | T-063 |
| A5-005 | defect | high | `src/services/match/lookup.cpp, objects / Service::find_for_o` |  | T-082 |
| A5-006 | defect | medium | `src/services/match/lookup.cpp, objects, lines: 107–121, 216–` |  | T-082 |
| A5-007 | defect | medium | `src/services/match/lookup.cpp, objects, lines: 280–289` |  | T-082 |
| A5-008 | defect | medium | `src/processing/image/image.cpp, recognizes, lines: 54–66` |  | T-063 |
| A5-009 | defect | medium | `src/services/match/relations.cpp, import_document / Relation` |  | T-082 |
| A5-010 | risk | high | `src/services/match/relations.cpp, Relations::verdict / Relat` |  | T-082 |
| A5-011 | risk | medium | `src/services/match/relations.cpp, Relations::run, lines: 531` |  | T-082 |
| A5-012 | risk | high | `src/services/match/match.cpp, Engine::connect / Engine::run,` |  | T-082 |
| A5-013 | risk | medium | `src/services/match/lookup.cpp, Service::find_for_object, lin` |  | T-065 |
| A5-014 | risk | medium | `src/services/match/image_features.cpp, inventory / feature_s` |  | T-063 |
| A5-015 | recommendation | low | `src/services/match/image_features.cpp, inventory, lines: 127` |  | T-063 |
| A6-001 | defect | high | `src/jobs/executor.cpp, ExecutorState::run / shutdown, lines:` |  | T-083 |
| A6-002 | defect | high | `src/services/match/image_features.cpp, FeatureJob::run, line` |  | T-083 |
| A6-003 | defect | high | `src/jobs/executor.cpp, ExecutorState::control, lines: 638–68` |  | T-083 |
| A6-004 | defect | high | `src/jobs/executor.cpp, ExecutorState::run, lines: 514–528` |  | T-083 |
| A6-005 | defect | medium | `src/jobs/executor.cpp, ExecutorState::shutdown / run, lines:` |  | T-083 |
| A6-006 | defect | medium | `src/application/common/library_service.cpp, run_jobs / JobSe` |  | T-083 |
| A6-007 | defect | medium | `src/jobs/resources.cpp, ResourceManager::acquire, lines: 145` |  | T-083 |
| A6-008 | defect | low | `src/jobs/executor.cpp, ExecutorState::report / launch, lines` |  | T-083 |
| A6-009 | defect | medium | `src/automation/command_registry.cpp, CommandRegistry::invoke` |  | T-083 |
| A6-010 | defect | critical → **medium** | `src/foundation/log.cpp, error_json / serialize, lines: 126–1` |  | T-083 |
| A6-011 | defect | low | `src/foundation/text_encoding.cpp, text::encode, lines: 173–1` |  | T-083 |
| A6-012 | risk | medium | `src/foundation/paths.cpp, windows_node_data, lines: 195–209,` |  | T-083 |
| A6-013 | risk | medium | `src/application/common/logging.cpp, quota, lines: 55–100` |  | T-083 |
| A6-014 | risk | medium | `src/application/common/logging.cpp, FileLog::emit / open_fil` |  | T-083 |
| A6-015 | risk | medium | `src/application/common/diagnostics.cpp, export_diagnostics, ` |  | T-083 |
| A6-016 | risk | medium | `src/automation/command_registry.cpp, CommandRegistry::invoke` |  | T-083 |
| A6-017 | risk | medium | `src/storage/db/job_store.cpp, StateJobStore::remove_finished` |  | T-083 |
| A7-001 | defect | critical → **medium** | `src/application/common/diagnostics.cpp, export_diagnostics, ` |  | T-084 |
| A7-002 | defect | high | `src/storage/repository/repository.cpp, check_container, line` |  | T-084 |
| A7-003 | defect | high | `src/application/cli/main.cpp, render, lines: 478-490` |  | T-084 |
| A7-004 | defect | high | `src/application/cli/main.cpp, render / main, lines: 475-495` |  | T-084 |
| A7-005 | defect | medium | `include/am/storage/repository/repository.hpp, VerificationRe` |  | T-084 |
| A7-006 | defect | medium | `src/application/common/asset_service.cpp, extract_asset, lin` |  | T-084 |
| A7-007 | defect | medium | `src/application/cli/main.cpp, print_text, lines: 351-404` |  | T-084 |
| A7-008 | defect | medium | `src/application/cli/main.cpp, main, lines: 412-425` |  | T-084 |
| A7-009 | defect | low | `src/application/cli/main.cpp, presentation, lines: 495-498` |  | T-084 |
| A7-010 | defect | low | `docs/specifications/versioning.md, Матрица возможностей форм` |  | T-084 |
| A7-011 | defect | low | `docs/user/cli.md, Recovery and library verification / Backup` |  | T-084 |
| A7-012 | defect | low | `docs/user/cli.md, Library operation log / Import a ready ass` |  | T-084 |
| A7-013 | defect | low | `schemas/manifest-1.0.schema.json, description, lines: 3-5` |  | T-084 |
| A7-014 | defect | medium | `docs/user/cli.md, Restore selected assets or user data, line` |  | T-084 |
| A8-001 | defect | medium | `file:src/application/cli/main.cpp,symbol:analyze callback,li` |  | T-084 |
| A8-002 | defect | medium | `file:src/application/cli/CMakeLists.txt,symbol:am_cli,lines:` |  | T-084 |
| A8-003 | defect | medium | `file:tools/arch_check/arch_check.py,symbol:check_cmake_graph` |  | T-084 |
| A8-004 | defect | medium | `file:tests/CMakeLists.txt,symbol:поиск GTest и досрочный ret` |  | T-084 |
| A8-005 | defect | medium | `file:vcpkg.json,symbol:dependencies,lines:7–20` |  | T-084 |
| A8-006 | defect | medium | `file:tests/unit/test_error.cpp,symbol:Error.CodeNamesAreUniq` |  | T-084 |
| A8-007 | defect | medium | `file:tests/CMakeLists.txt,symbol:cli_import_run,lines:441–4` |  | T-084 |
| A8-008 | defect | medium | `file:tests/schema/schema_check.py,symbol:relations_validator` |  | T-084 |
| A8-009 | defect | low | `file:tests/unit/test_command_registry.cpp,symbol:CommandRegi` |  | T-084 |
| A8-010 | risk | low | `file:tests/CMakeLists.txt,symbol:find_package / FetchContent` |  | T-084 |
| A8-011 | recommendation | low | `file:src/services/import/plan.cpp,symbol:parse_plan_view,lin` |  | T-084 |
| A8-012 | recommendation | low | `file:src/services/analyze/schema_data.hpp,symbol:analysis_sc` |  | T-084 |
| A8-013 | defect | medium | `tests/unit/test_analyze_real.cpp, real, lines: 20–90` |  | T-084 |
| INS-001 | defect | medium | `tests/unit/test_archive_input.cpp, ArchiveInput.ExistingZipO` |  | T-084 |
| B1-001 | defect | critical → **high** | `src/storage/commit/protocol.cpp, replace_file, lines: 272-30` |  | T-078 |
| B1-002 | defect | critical → **high** | `src/storage/repository/repository.cpp, rebase, lines: 1520-1` | A1-007 | T-078 |
| B1-003 | defect | medium | `src/storage/commit/protocol.cpp, recover, lines: 874-890` | A1-005 | T-078 |
| B1-004 | risk | critical → **high** | `src/storage/commit/protocol.cpp, layout / replace_file, line` |  | T-078 |
| B1-005 | risk | high | `src/storage/commit/protocol.cpp, move_no_replace / commit_li` | A1-008 | T-078 |
| B3-001 | risk | medium | `src/services/import/run.cpp, bytes, lines: 46-51` | A3-011 | T-064 |
| B3-002 | risk | medium | `src/services/import/scan.cpp, Scanner::file, lines: 332-348` | A3-008 | T-080 |
| B3-003 | risk | medium | `src/services/import/scan.cpp, Scanner::walk, lines: 383-440` | A3-013 | T-080 |
| B3-004 | risk | medium | `src/storage/asset_zip/reader.cpp, parse_archive, lines: 100-` | A3-015 | T-080 |
| B3-005 | risk | medium | `src/services/import/scan.cpp, Scanner::walk / Scanner::file,` |  | T-080 |
| B3-006 | defect | low | `docs/specifications/archive_host.md, Limits and process life` | A3-006 | T-080 |
