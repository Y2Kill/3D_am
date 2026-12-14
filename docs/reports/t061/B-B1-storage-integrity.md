# T-061. Независимый сеанс B — B1 «Целостность хранения»

Дата: 2026-12-14. Базовый коммит: `76e65da75d44dc466b608e3ce5f69c2931f2909f`.
Ветка рабочей папки: `codex/T-061`; HEAD совпадал с базой до и после чтения.
Проход выполнен в отдельном чате B. Использован Codex на базе GPT-6; настройки модели владельца не менялись. Вспомогательные параллельные чтения выполнялись внутри контекста B.

Выполнен только независимый повтор A1. B3 и C не выполнялись. Материалы A, ветки с результатами A, разделы «Приёмка» других задач и roadmap не читались. Каталог `.cache/t061/` не перечислялся и его содержимое не читалось; выполнена только запись этого собственного отчёта по точному пути. `tests/audit/` не использовался, чтобы не открыть возможные результаты A.

Продуктовый код, схемы, golden, файлы сборки, задачи, ADR и статусы не изменялись. Новых коммитов нет: промежуточный отчёт B по постановке остаётся вне git до сведения C. Существующая ветка повторно не создавалась, поскольку уже находилась ровно на указанной базе. Реальные ассеты не использовались.

## Вопросы

### Сверка

Вопросов, блокирующих выполнение B1, нет. Требуемые каталоги, API фиксации и восстановления, тесты и документы на базе существуют. Изменения вне разрешённого объёма для аудита не нужны; ожидания существующих тестов и golden не меняются. Конкретный путь собственного промежуточного отчёта прямо разрешён поручением владельца. Находки ниже являются результатом аудита, а не основанием самостоятельно исправлять код или ADR.

## Охват

Полностью прочитаны код и заголовки `storage/asset_zip` (включая source/sink, reader/stream/probe, writer, SHA-256, профиль и внутренние примитивы), `storage/commit`, `storage/repository`, `storage/fs`, `storage/library`. Для восстановления дополнительно прослежены `Catalog::open`, `AssetRepository::recover`, состояние writer_session, взаимодействие с журналом и восстановлением индекса/заданий. Код DB рассматривался как зависимость этого пути; самостоятельный проход A2 не выполнялся.

Прочитаны связанные тесты:

- `test_commit_protocol.cpp`, `test_asset_repository.cpp`, `test_library.cpp`, `test_open_recovery.cpp`, `test_trash.cpp`, `test_import_ready.cpp`, `test_independent_copy.cpp`, `test_state_journal.cpp`;
- `test_zip_reader.cpp`, `test_zip_probe.cpp`, `test_zip_stream.cpp`, `test_zip_writer.cpp`, `test_zip_writer_large.cpp`, `test_zip_writer_interop.cpp`, `zip_builder.hpp/.cpp`;
- fault-тесты состояния и конвейера, `fault_vfs.hpp`, crash helpers фиксации и репозитория, библиотечные CLI-тесты и `test_state_recovery_cli.py`;
- проверки замены нечитаемого ZIP и сохранения `.am/damaged` из `test_backup_restore_assets.cpp`; низкоуровневые библиотечные снимки `test_backup_database.cpp`, `test_backup_merge_stream.cpp` и связанные проверки эпохи. Это чтение зависимостей B1, без отдельного аудита сервисов резервирования A4.

Документы: `CLAUDE.md`, `AGENTS.md`, реестр задач, текущая задача целиком, ADR-0006/0025/0031/0033 и ADR-0035…0039; спецификация контейнера 1.0 и `fs_support.md`. Строки в находках относятся исключительно к базовому коммиту.

## Сводка

Всего 5 находок: **3 defect, 2 risk, 0 recommendation**.

| Класс | critical | high | medium | low |
|---|---:|---:|---:|---:|
| defect | 2 | 0 | 1 | 0 |
| risk | 1 | 1 | 0 | 0 |

Для B1-001 и B1-002 доказательство — точная цепочка вызовов с конкретным входом по п. 4 задачи; новые тесты на них не запускались. B1-003 дополнительно воспроизведён локальной CLI-пробой через существующий helper базы. Потеря питания для B1-004/005 не моделировалась, поэтому они оставлены рисками.

## B1-001. Подмена проверенного temp может уничтожить последнюю корректную версию ZIP

```yaml
id: B1-001
class: defect
severity: critical
confidence: high
category: integrity
location: {file: src/storage/commit/protocol.cpp, symbol: replace_file, lines: "272-307"}
violated: "ADR-0006:129: «в любой момент на диске существует хотя бы один корректный ZIP»; ADR-0025 п. 6"
expected: "После обнаруженной подмены временного файла остаётся корректная старая либо проверенная новая версия."
actual: "POSIX и Windows fallback заменяют старый target до проверки идентичности опубликованного объекта. Ошибка SHA обнаруживается после утраты старого имени; recovery его не восстанавливает."
evidence: "protocol.cpp:515-535 → 557-560 → 299-306 (POSIX) / 286-293 (Windows fallback) → cleanup:431-439 → recover:834,855-862"
reproduction: "Обычный update существующего корректного target; после проверки нового ZIP записать в temp строку 'not a ZIP' в before_replace (POSIX) либо before_fallback при ERROR_NOT_SUPPORTED (Windows)."
impact: "commit_zip возвращает am.commit.replace_failed, target уже не ZIP, корректной предыдущей копии нет. Следующий recover удаляет verified-запись как rollback, оставляя повреждённый target."
fix_direction: "Удерживать непрерывную защиту проверенного объекта до публикации либо сохранять прежнюю корректную версию до подтверждения новых байтов и завершения recovery."
```

Точная последовательность:

1. На диске корректный `target`, выполняется обычное обновление с соответствующим `base`.
2. `commit_zip:515–535` открывает temp, хеширует его и полностью проверяет. На POSIX `NativeFile::open:151–154` использует `O_RDONLY`; `flock` берётся только при `exclusive=true`, здесь этот аргумент не установлен.
3. В `FaultHooks::point(before_replace)` (`557`) записать в путь `.am/.am-tmp/<asset>.<op>.zip` байты `not a ZIP` с усечением файла.
4. `replace_file:299–300` закрывает исходный handle и выполняет заменяющий `rename`. `moved=true` устанавливается до сверки SHA (`301–306`). Старого target уже нет.
5. Проверка сообщает `am.commit.replace_failed`. `cleanup:431–439` при `moved=true` не откатывает файл.
6. Журнал остался в `verified`; temp отсутствует, target не совпадает с evidence. `recover:861–862` вызывает `rollback:834`: удаляет запись журнала, повреждённый target остаётся.

Windows fallback имеет то же окно: защищённый handle закрывается в `286`, hook `before_fallback` может переписать temp; `MoveFileExW` заменяет target в `287`, проверка следует в `292–293`. Основной путь Windows с `FileRenameInfoEx` защищён дескриптором от записи; этот вывод относится именно к fallback. `fs_support.md:54` описывает fallback как предусмотренный путь.

Предусловие существенно: требуется изменение temp после проверки. Это не доказательство порчи при одном лишь завершении процесса. Такой fault surface уже принят существующими тестами: `test_commit_protocol.cpp:123–139` и `380–383` подставляют **другой корректный ZIP**, затем принимают ошибку/rollback. Поэтому они не обнаруживают исход с отсутствием последней корректной версии. Воспроизводящий тест со строкой `not a ZIP` не запускался; доказательство приведено цепочкой по п. 4 задачи.

## B1-002. Rebase через неизвестный changes.kind может затереть актуальные метаданные

```yaml
id: B1-002
class: defect
severity: critical
confidence: high
category: concurrency
location: {file: src/storage/repository/repository.cpp, symbol: rebase, lines: "1520-1543"}
violated: "ADR-0025 п. 5: переприменяются коммутирующие изменения разных полей; ADR-0039 п. 5 и container_manifest_v1.md:410: неизвестные/plugin changes.kind имеют неизвестную ядру семантику."
expected: "При неизвестном изменении после expected_rev коммутативность не считается доказанной; требуется am.repo.revision_conflict."
actual: "Проверяется словарь operation, но неизвестный kind с непустым target проходит. Пересечение метаданных обнаруживается только для точного kind=metadata_set."
evidence: "repository.cpp:1987-1992 → rebase:1530-1542 → apply:1493-1497 → commit:1997-2000; semantics.cpp:712-715 допускает неизвестный kind."
reproduction: "Корректный ZIP rev2 с title='B', последняя operation='session_committed', changes=[{kind:'plugin:org.test.editor:set_title',target:'asset',field:'title'}]. Передать SetMetadata(asset,title,'A') с expected_rev=1."
impact: "Запрос успешно фиксирует rev3 и title='A', хотя актуальное значение B относилось к тому же полю и требовало разрешения конфликта."
fix_direction: "Запрещать rebase через неизвестные виды изменений до появления явного контракта, доказывающего область воздействия и коммутативность."
```

Конкретный вход: формат 1.0, один AssetID, полный корректный охват истории ревизий 1…2; ревизия 1 — `asset_created`, ревизия 2 — `session_committed`; времена и UUID согласованы. `asset.metadata.title="B"`. В записи rev2:

```json
{"kind":"plugin:org.test.editor:set_title","target":"asset","field":"title"}
```

Такой вид изменения разрешён форматом: `schemas/manifest-1.0.schema.json:1146–1158`; V3 в `src/domain/manifest/semantics.cpp:712–715` пропускает проверку неизвестного вида. Остальные поля ZIP и манифеста должны оставаться корректными. Его можно получить от совместимого внешнего писателя и импортировать как готовый ассет.

Запрос: тот же `AssetRef`, новый `op_id`, `expected_rev=1`, `ops=[SetMetadata{scope="asset",field="title",value="A"}]`.

В `rebase:1536` операция `session_committed` проходит whitelist. `1538–1539` принимает непустые kind/target; обе проверки `1541` ложны, поскольку kind не равен `metadata_set` или `file_remove`. `apply:1493–1497` заменяет B на A; `change:1997–2000` фиксирует rev3 и возвращает `rebased_from=1`. Защита opaque history сохраняет исходную историю, но не устанавливает коммутативность её эффекта.

Серьёзность critical выбрана по определению T-061: теряется актуальное значение пользовательских метаданных. Тест `UnknownHistoryCompactedRangesAndMissingChangesRejectRebase` (`test_asset_repository.cpp:230–239`) проверяет неизвестную **operation**, но не неизвестный **changes.kind**. Новый тест на этот вход не запускался; приведена точная цепочка по п. 4.

## B1-003. POSIX cleanup считает открытый orphan незанятым

```yaml
id: B1-003
class: defect
severity: medium
confidence: high
category: resources
location: {file: src/storage/commit/protocol.cpp, symbol: recover, lines: "874-890"}
violated: "ADR-0006:127: orphan .am-tmp удаляются только если старше 24 часов и не открыты."
expected: "Открытый старый orphan сохраняется до освобождения владельцем."
actual: "Проверка занятости использует advisory flock, которого обычные file_source/file_sink на POSIX не удерживают; открытый файл удаляется по имени."
evidence: "source.cpp:85-92 и sink.cpp:145-147 → protocol.cpp:151-154,880-888; дополнительно выполнена CLI-проба на WSL с existing recovery-helper базы."
reproduction: "После чистого закрытия библиотеки создать .am/.am-tmp/open-old.zip с mtime now-25h, держать rb handle без flock; открыть Catalog на запись через am_open_recovery_helper."
impact: "Имя файла исчезает при живом читателе; удерживаемый дескриптор ещё читает байты. Обещанный контракт очистки нарушен."
fix_direction: "Согласовать реальных владельцев временных файлов и очистку единым lease/lock-контрактом; удерживать защиту до завершения удаления."
```

`asset_zip::file_source` на POSIX использует `std::ifstream`, `file_sink` — `open(O_CREAT|O_EXCL|O_WRONLY)`; `flock` они не ставят. Очистка берёт `LOCK_EX|LOCK_NB` и считает успех признаком отсутствия открытого владельца. `test_commit_protocol.cpp:574–578` вручную ставит `LOCK_SH` вместо реального `file_source`, поэтому не проверяет этот разрыв.

Фактически выполненная проба использует существующий `build/linux-cli/bin/am_open_recovery_helper`: `tests/unit/test_open_recovery.cpp:41–42,49–74`. Helper открывает настоящий `Catalog` с тестовым `StorageMode::full`, затем для неизвестного kind `b1_probe` возвращает ожидаемый код 92. Это позволяет проверить низкоуровневую POSIX-ветвь на drvfs, где обычная запись CLI запрещена матрицей ФС.

Команда:

```text
wsl.exe -d Ubuntu -- python3 -I /mnt/d/!!!_USER_FOLDERS/General_projects_folder/3D_am/.cache/B1-orphan-repro.py
```

Итог:

```json
{"before": true, "after": false, "retained_read": "B1 open orphan bytes", "helper_exit": 92}
```

Скрипт создаёт новую синтетическую библиотеку в `.cache/B1-orphan-repro/<UUID>/library`, выполняет `am library init`, один раз открывает/закрывает helper, затем создаёт старый файл и удерживает обычный POSIX `rb` handle без flock во время второго вызова helper. Первый clean open нужен, чтобы установить `writer_session=closed`: без него штатная защита `journal_may_be_lost` сохраняет orphan (`indexer.cpp:838–851,924–925`, `protocol.cpp:882`).

Обычный `am library sync` в первоначальной пробе вернул `am.library.storage_read_only` на drvfs; это ожидаемое ограничение среды, не находка. Первое открытие helper сохранило orphan по политике неопределённой сессии; повтор после clean close подтвердил удаление. Лог успешной пробы: `.cache/B1-orphan-repro.log`. Проба использует OS-handle с тем же отсутствием advisory flock; поведение самого C++ `file_source` дополнительно установлено чтением кода.

## B1-004. Для нового shard-каталога не фиксируется ссылка в родительском assets

```yaml
id: B1-004
class: risk
severity: critical
confidence: high
category: integrity
location: {file: src/storage/commit/protocol.cpp, symbol: layout / replace_file, lines: "93-94,299-304"}
violated: "ADR-0006 п. 3,6 и ADR-0025 п. 6 — протокол сброса/фиксации; фактическая потеря питания не воспроизведена."
expected: "До удаления восстановительного журнала закреплены файл и все новые directory entries, необходимые для доступа к нему."
actual: "layout создаёт assets/<hh> по требованию; после rename fsync вызывается только для самого shard-каталога, родитель assets после mkdir не синхронизируется."
evidence: "Library::init library.cpp:502-503 создаёт только assets; protocol.cpp:93-94 создаёт shard; replace_file:301-304 fsync(shard); commit_zip:561-571 очищает журнал."
reproduction: "Не воспроизведено: нужен power-cut либо fault model устойчивости метаданных. Windows/WSL kill-тесты такое событие не моделируют."
impact: "При потере ссылки assets/<hh> после питания успешно опубликованный ZIP становится недоступен; pending_ops для его восстановления уже удалён."
fix_direction: "Задать и обеспечить порядок fsync новых каталогов и их родителей перед подтверждением фиксации и очисткой журнала."
```

Сценарий риска: в существующей библиотеке ещё нет `assets/ab`. Создаётся первый ассет с соответствующим shard. Новый ZIP полностью записан/сброшен; rename и `fsync(assets/ab)` выполнены, journal удалён, вызов вернул успех. При сбое питания до закрепления directory entry `assets/ab` в `assets` сохранность пути к ZIP этим порядком не обеспечена. Это вывод о неполноте протокола, не утверждение о реально измеренной потере на ext4 или drvfs.

## B1-005. POSIX операции корзины очищают журнал без fsync затронутых каталогов

```yaml
id: B1-005
class: risk
severity: high
confidence: high
category: integrity
location: {file: src/storage/commit/protocol.cpp, symbol: move_no_replace / commit_lifecycle, lines: "649-673,764-784"}
violated: "ADR-0025 п. 6 отсылает к шагам ADR-0006; ADR-0006 п. 6 требует rename()+fsync(dir). Наблюдаемое последствие потери питания не проверено."
expected: "Подтверждённые trash/restore/purge закреплены в namespace до очистки журнала."
actual: "renameat2 либо link/unlink для trash/restore возвращают без fsync; purge выполняет unlink без fsync. Затем committed/indexed и удаление pending_ops."
evidence: "protocol.cpp:659-671,768 → 774-784; аналогичный путь recovery использует move_no_replace."
reproduction: "Не воспроизведено: нужен сбой питания/модель записи каталогов между filesystem action и очисткой журнала."
impact: "После питания положение ассета или факт purge могут откатиться, хотя операция была подтверждена, индекс обновлён и восстановительный журнал очищен."
fix_direction: "Фиксировать затронутые исходный/целевой каталоги и созданных родителей; удалять журнал после установленной durable-границы."
```

Здесь риск отличается от B1-004: новые shard не обязательны. Достаточно обычного перемещения между существующими `assets/<hh>` и `trash` либо удаления из корзины. Существующие `Trash.FaultsBeforeAndAfterActionRecoverEveryOperation`, `RecoveryExplicitPresenceMatrixAndFailedRowsRemain` и crash-тесты проверяют сбои процесса и матрицу присутствия имён, но не потерю несброшенных изменений namespace.

## Проверки и фактические результаты

Среда: Windows/MSVC 14.44 и WSL Ubuntu на drvfs; зависимости использованы офлайн. Все временные файлы и логи находятся внутри проекта. Финальные команды вернули код 0.

| Запуск | Фактический итог | Время |
|---|---|---:|
| Windows `tools\build_min.cmd --offline --ci` (повтор с доступом к локальному jsonschema) | 189 PASS, 0 FAIL | 52,54 с |
| Windows `tools\build_cli.cmd --offline --ci --tests-from-file "<root>/.cache/B1-selected-tests-win.txt"` | 188 PASS, 0 FAIL | 600,85 с |
| Windows `ctest --preset win-cli --output-on-failure --tests-from-file "<root>/.cache/B1-extra-tests-win.txt"` | 37 PASS, 0 FAIL | 132,11 с |
| WSL `tools/build_linux.sh cli --offline --ci -R '<R1>'` | 187 выбрано: 177 PASS, 10 SKIP, 0 FAIL | 858,62 с |
| WSL CLI-проба B1-003 | открытый orphan удалён; ожидаемый helper exit=92; скрипт exit=0 | около 3 с |

Здесь `<root>` — `D:/!!!_USER_FOLDERS/General_projects_folder/3D_am`. Для Windows перед сборкой задан `AM_PYTHON_EXTRA_PATH=<root>/.cache/pylib`.

Основной фильтр R1 (Windows-список выбран тем же выражением из `ctest --preset win-cli --show-only=json-v1`):

```text
^(ZipReader|ZipWriter|ZipProbe|ZipStream|CommitProtocol|AssetRepository|Library|OpenRecovery|Trash|IndependentCopy|WriterOwner|StateJournal|FaultState|FaultSqlite|FaultSqlitePipeline|FaultPipeline)\.|^cli_(library|state_recovery)$
```

Дополнительный Windows-список из того же каталога CTest:

```text
^(ImportReady|LibraryVerify|SelfSufficiency|JobRecovery|BackupDatabase)\.|^BackupRestoreAssets\.(Unreadable|RepositoryRejectsAmbiguous|PreservedDamage|ReplacementReportsCurrent)
```

Точные итоговые строки:

```text
# Windows minimal
100% tests passed, 0 tests failed out of 189
Total Test time (real) =  52.54 sec
req_report: 43 IDs, 189 tests, 47 without req, 0 invalid IDs

# Windows B1 main
100% tests passed, 0 tests failed out of 188
Total Test time (real) = 600.85 sec
req_report: 102 IDs, 1163 tests, 47 without req, 0 invalid IDs

# Windows B1 additional
100% tests passed, 0 tests failed out of 37
Total Test time (real) = 132.11 sec

# WSL B1 main
100% tests passed, 0 tests failed out of 187
Total Test time (real) = 858.62 sec
req_report: 102 IDs, 1158 tests, 69 without req, 0 invalid IDs
```

Числа 1163/1158 из `req_report` относятся ко всему обнаруженному набору соответствующей сборки; число реально выбранных B1-тестов — 188/187. Строка CTest «100%» для WSL включает разрешённые пропуски; фактически выполнены 177 проверок.

Существующие WSL SKIP, без изменения тестов или списка разрешённых пропусков:

```text
CommitProtocol.FallbackOnlyForUnsupportedAndChecksTheMovedIdentity
CommitProtocol.ProtectedTemporaryFileDeniesAnotherWriter
CommitProtocol.LockHeldByAnotherProcessIsReleasedByKill
CommitProtocol.KillEveryCheckpointThreeTimesAndRecover
CommitProtocol.RecoveryUsesWholeFileIdentityNotOnlyManifest
CommitProtocol.OpenReaderKeepsOldBytesAndNewReadersSeeNewVersion
CommitProtocol.ConcurrentReadersNeverObserveAnIntermediateZip
CommitProtocol.WindowsAndFilesystemEvidence
AssetRepository.AnotherProcessLockPreventsLostRevisionAndIsReleasedByKill
AssetRepository.KillEveryRepositoryCheckpointThreeTimesWithOpenSnapshot
```

Логи: `.cache/B1-build-min-retry.log`, `.cache/B1-win-storage.log`, `.cache/B1-win-storage-extra.log`, `.cache/B1-wsl-storage.log`. Вспомогательные команды запуска: `.cache/B1-run-win.cmd`, `.cache/B1-run-linux.sh`; новая C++-цель или изменения корневой сборки не создавались.

Начальный минимальный прогон в песочнице завершился фактическим **FAIL**: `99% tests passed, 1 tests failed out of 189`, `schema_check` — `AttributeError: module 'jsonschema' has no attribute 'Draft202012Validator'`, 46,31 с. После предоставления доступа к локальному `.cache/pylib`, предусмотренного AGENTS.md, повтор той же офлайн-команды прошёл 189/189. Лог первого результата: `.cache/B1-build-min.log`; это ограничение доступа среды, в продуктовый реестр не включено.

Первые попытки передачи сложного regex через batch/WSL `-lc` завершались ошибками экранирования до запуска тестов. Успешный Windows-запуск использовал `--tests-from-file` с абсолютным путём, WSL — локальный bash-скрипт. Зависимости не скачивались и файлы сборки не исправлялись.

Финальная проверка `git diff --quiet 76e65da75d44dc466b608e3ce5f69c2931f2909f` вернула 0; HEAD остался `76e65da75d44dc466b608e3ce5f69c2931f2909f`. Отслеживаемые файлы базы не изменены.

Производственная POSIX-запись на drvfs по текущей матрице остаётся `read_only_default`. Низкоуровневые unit/helpers используют явные тестовые capabilities; их успешный прогон не переводит ФС в поддерживаемый производственный режим и не подтверждает долговечность при отключении питания.

Санитайзеры в B1 не запускались: отдельный инструментальный проход относится к сеансу A. Исправления не выполнялись. Существующие проверки не подтверждают отсутствие описанных непокрытых сценариев.

## Что подтверждено без отдельной находки

Код и тесты согласованы по полному V1–V4 перед публикацией, raw-copy с проверкой распакованного потока, защите непрозрачных JSON-значений, удержанию снимков, mutex/межпроцессной блокировке на ассет и owner lock библиотеки, обработке отмены и ошибок места до публикации, journal recovery между состояниями prepared/verified/committed/indexed, сохранению повреждённых байтов hardlink/copy и восстановлению индекса при потерянных уведомлениях.

Предположение о двух успешно завершившихся одновременных `Library::init` снято: второй инициализатор останавливается на существующей таблице meta. Документированные особенности drvfs со снимками повторно не засчитаны как новая находка. Разрешительная механика ZIP-чтения и опубликованные descriptor-golden учитывались при проверке; недостаточно обоснованные замечания о профиле чтения в реестр не добавлены.

## Пауза

B1 завершён. Следующий этап B — **B3 «Недоверенный ввод»**, в новом чате из-за объёма прочитанного контекста B1. Этот отчёт до сведения C не требует чтения материалов A или сопоставления с известными замечаниями. Статус всей T-061 не переводился в review: B3 и сеанс C ещё не выполнены.
