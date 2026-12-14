# T-079. Аудит: индекс и библиотека — согласованность с ZIP, миграции, блокировки

**Исполнение:** по `AGENTS.md` в ветке `codex/T-079`.

**Статус:** review (сверка до реализации) · **Веха:** укрепление перед M5 (итог аудита T-061) · **Когда:** до M5, после T-078; раньше T-062 (те же файлы) · **Основание:** [отчёт 10](../reports/10_audit_before_M5.md), разделы 3 и 5; ADR-0007, ADR-0042, T-017/T-018/T-049; `schemas/sql/index.sql`, `state.sql`, `userdata.sql`

**Модель Codex:** GPT-6.2, Extra High. Новый чат на задачу.

## Зачем

Независимый аудит T-061 нашёл в этой области 17 находок (с повторами сеанса B). Подробности каждой — нарушенный контракт, ожидание, факт, доказательства, воспроизведение, направление исправления — в исходном отчёте под тем же ID. Серьёзность — после пересмотра управляющим (отчёт 10, раздел 3).

## Находки

| ID | Класс | Серьёзность | Место (база `76e65da`) | Подробности |
|---|---|---|---|---|
| A2-001 | defect | high | `src/services/catalog/indexer.cpp, Catalog::Impl::observe / ~` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-002 | defect | high | `src/services/catalog/indexer.cpp, Indexer::read, lines: 458–` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-003 | defect | high | `src/services/catalog/indexer.cpp, Indexer::verify, lines: 68` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-004 | defect | high | `src/storage/library/library.cpp, schema_present / open_datab` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-005 | defect | medium | `src/services/catalog/indexer.cpp, Indexer::sync, lines: 520–` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-006 | defect | medium | `src/storage/db/index_store.cpp, mark_row, lines: 184–196` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-007 | defect | medium | `src/services/catalog/indexer.cpp, list_candidates, lines: 18` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-008 | defect | medium | `src/storage/library/library.cpp, open_database, lines: 371–3` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-009 | defect | medium | `src/storage/library/library.cpp, Library::open / open_databa` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-010 | defect | medium | `src/storage/library/library.cpp, open_database, lines: 348–3` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-011 | defect | medium | `src/application/common/library_service.cpp, list_library, li` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-012 | defect | medium | `src/application/common/library_service.cpp, sync_library, li` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-013 | risk | medium | `src/storage/library/library.cpp, Library::check_database / m` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-014 | risk | medium | `src/storage/library/library.cpp, stale, lines: 310–317` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-015 | risk | medium | `src/storage/db/index_store.cpp, IndexTransaction::observed /` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-016 | risk | medium | `include/am/services/catalog/indexer.hpp, Indexer::features_ ` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-017 | recommendation | medium | `src/application/common/library_service.cpp, rebuild_library,` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |

Номера строк в отчётах относятся к `76e65da`. Перед правкой исполнитель сверяет их с текущим `main`.

## Решения управляющего

- **A2-001** (два ZIP — одна строка индекса, `rebuild_required=0`) и **A2-002** (сверка `sync` по имени после чтения через дескриптор) — сначала. Индекс не должен считать себя согласованным, когда это не так.
- **A2-003** (`quick` скрывает найденное полной проверкой повреждение): статус `health` не понижается до `ok` проверкой более слабого уровня.
- **A2-004, A2-009, A2-010, A2-013, A2-014** (неполная схема, частичная миграция, отсутствующие строки `meta`): одно правило проверки схемы при открытии вместо разных ответов `info`, `list`, `sync`, `rebuild`.
- **A2-008** (`database is locked` без `open_read_only`) — в духе T-058: занятая база даёт ожидание или `am.library.locked`, а не сырую ошибку SQLite.
- **A2-011, A2-012** — `list` читает одним снимком (одна транзакция чтения).
- Схема `index.sqlite` не меняется без остановки-сверки.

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

- `src/services/catalog/**`, `src/storage/db/index_store.cpp`, `src/storage/library/library.cpp`, `src/application/common/library_service.cpp`; тесты рядом.
- `docs/tasks/README.md` (статус), этот файл (отчёт).

## Отчёт исполнителя

Ветка `codex/T-079` создана от `main` на `44d4c97`, после слияния T-078 (`a122991`). Коммит сверки — `docs(T-079): submit index audit preflight for review`.

### Вопросы

#### Сверка

| Пункт задачи | Что в коде и действующем контракте | Предлагаемое уточнение |
|---|---|---|
| A2-001. Подтверждённый ZIP после отказа индекса | В пути создания `repository.cpp` вызывает наблюдателя после возврата из `commit_zip`. Обработчик не может вернуть ошибку в протокол. Если и обновление строки, и запись `rebuild_required` получили `SQLITE_FULL`, деструктор каталога после освобождения места всё же ставит `writer_session=closed`. Отдельно возможен отказ записи начального `open` ещё при сохранённом `closed`. | Использовать маркер сеанса до разрешения изменений. При невозможности надёжно открыть сеанс вернуть ошибку открытия, при двойном отказе после подтверждения оставить сеанс открытым для восстановления следующим писателем. Уточнить ожидаемый флаг и предупреждение `list` до первого восстанавливающего писателя. Так можно сохранить протокол T-078: строки журнала разрешаются под текущим корнем, восстановление и переиндексация по AssetID сохраняют прежний порядок. |
| A2-002. Происхождение размера и времени | `verify_container` возвращает в `ContainerContents::archive` открытый источник ZIP. У него доступен размер, но нет времени модификации. `modified_time` обращается по имени. У проверки идентичности T-078 в `protocol.cpp` свой приватный дескриптор. `IndexerHooks::before_read` вызывается до открытия источника. | Разрешить `include/am/storage/asset_zip/source.hpp`, `src/storage/asset_zip/source.cpp` и `include/am/services/catalog/indexer.hpp`. Получать stat у того же открытого файла, в прежних единицах и эпохе `zip_mtime_ns`. Для теста заменить ZIP после открытия, до формирования строки, затем проверить ревизию, SHA и результат следующего обычного sync. Сохранить T-018: для внешней замены с тождественными размером и mtime предусмотрен `--full`. |
| A2-003. Снятие повреждения | В `Indexer::verify` успешный quick при прежнем `corrupt` вызывает повторный `read` и записывает результат V1–V3. В `assets.health_detail` есть причина, но уровень проверки отдельно не хранится. При `sync --full` также вызывается `read` без V4. CLI описывает восстановление после успешной проверки без указания уровня. | Для неизменного ZIP сохранять причину V4 до успешного full verify, в том числе при перечитывании строки через sync. Счётчики quick должны описывать фактически проверенные V1–V3. Уточнить, распространяется ли сохранение отметки на явный rebuild, который по T-017 строит индекс из ZIP без чтения потоков и может начинать без прежней БД. Согласовать формулировку в `docs/user/cli.md`. |
| A2-004, A2-009, A2-010. Совместимость и признак перестройки | `schema_present` проверяет семь имён для индекса, не проверяет `asset_lsh` и `asset_minhash`. Есть две проверки state: до захвата владельца и внутри `open_database`. Обе могут проверить старые имена раньше будущей версии. Для отсутствующего маркера Library сравнивает значение с `"1"`, IndexStore — с `"0"`. DDL начинается с PRAGMA, затем версия устанавливается до таблиц. | Согласовать состав проверки: требуемые объекты и поля известной версии, маркеры алгоритмов, `index_instance`, `index_generation`, допустимые значения `rebuild_required`. Пропавший `writer_session` означает незакрытый сеанс. Для постоянной БД будущую версию классифицировать до проверки имён; для известных старых версий учитывать состав до миграции. Создавать таблицы, версию и начальные meta атомарно после настроек соединения. Для неполной БД уточнить результат read-only `list`: предлагается вернуть доступные строки прежней проекции с `rebuild_required=true`, при отсутствии читаемой таблицы — пустой массив с предупреждением. |
| A2-005, A2-016. Кэш и время жизни снимка | `load_feature_snapshot` в `src/services/match/image_features.cpp` сворачивает отсутствие файла, ошибку открытия и ошибку чтения в `nullopt`. Неизменный ZIP получает пустую проекцию. Поля `Indexer::features_` и `features_pass_` в публичном заголовке указывают на локальное состояние прохода. Прямой вызов через `Catalog::indexer()` обходит мьютекс каталога. | Разрешить `include/am/services/match/image_features.hpp`, `src/services/match/image_features.cpp` и заголовок индексатора. Вернуть ошибку чтения отдельно от отсутствия файла, при ошибке завершать проход до записи индекса; снимок передавать в `read` как параметр прохода. Сохранить прямые вызовы и тест с нулём открытий неизменных ZIP. Изменение схемы кэша относится к T-063. |
| A2-006, A2-015. Данные для UPDATE и состояние транзакции | В `include/am/storage/db/index_store.hpp` структура `IndexMark` несёт только id, здоровье, причину и необязательный stat размера/времени. Для unreadable отсутствуют новые `rel_path` и `in_trash`. Флаг `IndexTransaction::corrupt_` одновременно запрещает commit и помечает всю БД повреждённой после отката. Ошибка ограничения в дочерней строке сейчас допускает commit. | Включить этот заголовок. Передавать наблюдаемое местоположение в mark, у missing сохранять последнее известное. Отдельно запретить обе формы commit после ошибки составной записи; долговечный маркер повреждения оставлять только для ошибки повреждения БД. |
| A2-007. Правило выбора пути | ADR-0007 задаёт `assets/<последние две hex-цифры>/<id>.zip`. T-017/T-018 и CLI перечисляют `assets/*/*.zip` и при повторе выбирают первый относительный путь по сортировке. Неверная подпапка может оказаться первой даже при наличии правильного файла. В словаре T-017 причины `wrong_shard` нет. | Сначала проверить раскладку, затем разрешать дубликаты среди допустимых путей. Одинокий ZIP в неверной подпапке предложено помещать в `skipped` с его путём, `reason=wrong_shard` и `message_id=am.catalog.wrong_shard`. Утвердить значения и включить `resources/messages/en.toml` и `docs/user/cli.md`. Для правильных копий в assets и trash сохранить прежний приоритет. |
| A2-008, A2-014. Блокировка и сохранение старого индекса | При ошибке чтения схемы `open_database` превращает структурированную занятость в `unavailable`, затем в `am.library.db_error`. Функция `stale`, также вызываемая из `reset_index`, по очереди переименовывает WAL, SHM, основную БД. Замок владельца исключает другого писателя приложения, но читатель SQLite может удерживать старый снимок. | Для временной занятости сохранить ожидание T-058 и `am.library.locked` с действием `open_read_only`. Определить допустимый способ сохранения группы: удержать действующего читателя на согласованной версии либо отложить замену. Уточнить гарантию при прерывании между переименованиями. Проверить занятость одним соединением, отказ после первого перемещения и повторное открытие; при использовании инъекции в `OpenOptions` включить `include/am/storage/library/library.hpp`. |
| A2-011, A2-012, A2-017. Читающий снимок и отчёт явной команды | В решениях A2-012 отнесён к снимку list. В исходном отчёте A2-012 — потерянный `added` первого **sync**. `OpenReport::sync` уже есть; результат автоматического `rebuild` отбрасывается. После открытия обе CLI-команды делают второй проход, в том числе при `sync --full`. В list два самостоятельных SELECT. | Снимок строк и эффективного флага ограничить A2-011. Для A2-012/A2-017 согласовать один проход запрошенного уровня после обязательного recovery: обычный sync возвращает добавления, `--full` действительно читает все ZIP, rebuild возвращает собственные skipped и время. Разрешить изменение `OpenReport` или параметра открытия в `include/am/services/catalog/indexer.hpp`. Для обычного открытия сохранить автоматическую починку. |
| A2-013. Целостность постоянных БД | В решениях находка сгруппирована с открытием схемы. Исходный пример — сирота `collection_items` при успешном `integrity_check`. Сегодня `Library::check_database` не делает `foreign_key_check`, миграция верифицирует только страницы и номер версии. | Применить дополнительную проверку к full для state/userdata и перед подтверждением их миграции. Возвращать таблицу и ключ в существующем `detail`, сохранить значения CLI-поля `check`. При обычном чистом открытии оставить только проверку структуры. Уточнить применение при полном автоматическом контроле после незакрытого сеанса. |

**Тесты и контракты.** Новые воспроизведения можно разместить в существующих тестовых файлах, зарегистрированных в `tests/CMakeLists.txt`. При предложенном объёме изменения CMake, генерации схем и `tests/ci_allowed_skips.json` не требуются. При выборе решений важно сохранить следующие проверки.

- `tests/unit/test_fault_pipeline.cpp`, `IndexFullAfterConfirmedCommitWarnsAndRemainsRecoverable`: сохранность ZIP и предупреждение о нехватке места уже проверяются. Добавить отдельное открытие и проверку доступности второго AssetID до ручного sync. В `tests/unit/test_open_recovery.cpp` сохранить различие чистого и незакрытого сеансов и проверку переноса T-078.
- `tests/unit/test_sync.cpp` и `test_indexer.cpp`: канонические дубликаты в assets/trash дают `duplicate_id`; неизменный ZIP не открывается. Для неправильной подпапки нужен новый случай, включая коллизию с правильной. В `test_open_recovery.cpp` тест `QuickFullTrashDamageAndStickyIndexHealth` уже проверяет сохранение corrupt при stat-sync и восстановление после full verify исправленного ZIP. Добавить quick между двумя full на неизменном повреждённом ZIP.
- `tests/unit/test_library.cpp`, `IndexRecreationPreservesWalFileSet` ожидает отдельные старые main, WAL и существовавший SHM с одним суффиксом. Замена их одной резервной БД изменила бы это ожидание. `StateV3MigrationFailureRollsBackBothSteps` требует сохранённую точку восстановления даже у намеренно неконсистентной v1 с лишним столбцом v3. В проверке схемы учитывать требуемые объекты и допускать дополнительные. `MigrationBackupSuccessAndRollback` использует дополнительные пользовательские таблицы и тестовую миграцию.
- `tests/cli/test_library_cli.py::test_sync` требует `am.catalog.rebuild_required` после удаления индекса, а для уже построенного индекса — `(added,updated,unchanged)=(0,0,1)`. Для A2-012 нужен другой сценарий: внешний ZIP между init и первым писателем. В `test_verify` быстрая проверка V4-подмены даёт `corrupt=0`, полная — `corrupt=1`. В `test_verify_database_pages` ожидаются `quick_check` и `integrity_check`. В `tests/unit/test_database_checks.cpp` отсутствие `writer_session` включает три полные проверки, а ошибка повреждения внутри транзакции оставляет `database_check_failed=1` после отката.
- Для A2-005 `tests/unit/test_image_features.cpp` проверяет число строк `image_hashes` и неизменность `index_generation` на повторном sync. Для A2-003 использовать имеющийся `tests/fixtures/golden/neg-v4-sha/asset.zip` с прежним ожидаемым V4. Изменений полей опубликованных схем, ZIP, golden-ожиданий и корпуса импорта сверка не выявила.

### Критерии приёмки

По всем 17 находкам сверены код и исходный отчёт. По пп. 2 и 4 `AGENTS.md` реализация остановлена до решения управляющего. Таблица итоговых исходов и коммитов исправлений (критерий 1), новые красные и зелёные воспроизведения (критерий 2) и повтор ×10 новых конкурентных тестов (критерий 3) относятся к следующему этапу. На этом этапе изменены только отчёт и статус. Исходные прогоны для критериев 3–4 приведены ниже.

### Исходные проверки

Две находки воспроизведены последовательно имеющимся Windows CLI (`build/win-cli/bin/am.exe`) в новой библиотеке внутри `.cache/`. После `library init` в канонический путь помещён синтетический golden `neg-v4-sha/asset.zip`. Все команды ниже использовали `--json`.

| Находка | Команды | Наблюдение |
|---|---|---|
| A2-012 | `library list`, `library sync`, `library list` | Строк стало 1 вместо 0, но первый явный sync вернул `added=0, updated=0, unchanged=1`. |
| A2-003 | `library verify --full`, `library list`, `library verify`, `library list` | Full вернул код 1 и `corrupt=1`, список показал `health=corrupt`. Без изменения ZIP quick вернул код 0 и `corrupt=0`, список после него показал `health=ok`. |

Windows, `tools\build_min.cmd --offline --ci` с `AM_PYTHON_EXTRA_PATH`, указывающим на `.cache/pylib`: первый запуск в песочнице дал `99% tests passed, 1 tests failed out of 189` (`schema_check`). Повтор с доступом к установленному модулю дал `100% tests passed, 0 tests failed out of 189`, 72,11 с. Итог трассировки — `req_report: 43 IDs, 189 tests, 47 without req, 0 invalid IDs`.

WSL, `bash tools/build_linux.sh cli --offline --ci -R '^(Indexer\.|Sync\.|LibraryVerify\.|DatabaseChecks\.|Library\.|FaultSqlitePipeline\.IndexFull|golden_zip$)'`: после предоставления доступа к службе WSL итог CTest — `100% tests passed, 0 tests failed out of 54`, 271,83 с. Из них 52 PASS и 2 SKIP: `Sync.FullDetectsEqualSizeAndRestoredMtime` и `LibraryVerify.PurgeAllWithMissingTrashIsEmptySuccess`. Оба пропуска уже учтены в реестре CI. Прошли `golden_zip` в WSL и `golden_regen_check` в Windows (`79 cases, byte-identical`).
