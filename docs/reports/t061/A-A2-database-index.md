# T-061 · Сеанс A · A2 «База и индекс»

Ветка `codex/T-061`, базовый коммит `76e65da75d44dc466b608e3ce5f69c2931f2909f`, 14 декабря 2026. Номера строк относятся к этому коммиту. Это продолжение сеанса A после A1 в новом чате.

**17 находок** — 12 дефектов, 4 риска и 1 рекомендация. У четырёх дефектов серьёзность `high`. После исчерпания места в индексе подтверждённый ZIP исчезает из выдачи пережившего перезапуск каталога. При внешней замене файла индексатор может записать манифест одной ревизии со временем и размером другой. Быстрая проверка снимает подтверждённую ошибку SHA-256. Неполная схема v3 может заблокировать саму команду восстановления индекса.

| Класс | critical | high | medium | low |
|---|---:|---:|---:|---:|
| defect | 0 | 4 | 8 | 0 |
| risk | 0 | 0 | 4 | 0 |
| recommendation | 0 | 0 | 1 | 0 |

## Область и контрольные проверки

| Область | Что проверено |
|---|---|
| SQLite | Все шесть модулей `src/storage/db/` и их заголовки. Владение и заимствование соединений, время жизни busy handler, первичные и расширенные коды ошибок, `BEGIN IMMEDIATE`, commit/rollback, передача ошибок. |
| Индекс v3 | `schemas/sql/index.sql`, `IndexStore`, `Indexer`, `Catalog` и их заголовки. Выбор ZIP и дубликатов, V1–V4, пропущенные и исчезнувшие файлы, проекция манифеста, значения uint64, FTS и таблицы владельцев, MinHash/LSH, поколения индекса и проекция кэша изображений. |
| Постоянные БД | `schemas/sql/{state,userdata}.sql`, открытие, проверка схемы, смена версии и переоткрытие в `src/storage/library/library.cpp`. Журнал и свидетельства фиксации, очередь с родителями, условные переходы и сохранение прогресса, журнал операций. Прочитаны стыки с восстановлением, обработкой событий репозитория и CLI. |
| Контракты и тесты | ADR-0006, ADR-0007, ADR-0025, ADR-0031, ADR-0032, ADR-0035…0038, ADR-0042. ТЗ §§4.7–4.9, 14.7, пользовательский CLI, реестр версий, описание совпадений и заданий. Сверены тесты SQLite/занятости, журнала, миграций, проверок БД, индекса и синхронизации, CLI и SQL-контрактов. |

На Windows дополнительно открыты схемы **из истории основной ветки**: `17eff39:schemas/sql/state.sql` (v1) и `fd6aeef:schemas/sql/state.sql` (v2). В каждом случае до открытия добавлена одна строка `op_log` с сообщением `kept`. Обе БД перешли на v3 с сохранением строки. В каждой точке восстановления новая проверка обнаружила исходную версию и ту же строку. Обратный путь при отказе второго шага и сохранение старой записи `pending_ops` проверены также штатными тестами `Library.StateV3MigrationFailureRollsBackBothSteps` и `Library.StateV3MigrationMatchesFreshSchemaAndPreservesLegacyPendingRows`. [Журнал опыта](A2-first-sync-migrations.log)

### Вопросы · Сверка

Вопросов к постановке нет. Код миграций находится в `storage/library`, координация транзакций с обходом ZIP — в `services/catalog`. Для A2 достаточно чтения этих компонентов, штатных тестов и опытов на синтетических библиотеках в `.cache/t061/`. Продуктовые файлы, тестовые ожидания и формат данных менять не потребовалось.

## Реестр

Имена журналов указаны относительно этого отчёта. В шагах ниже `ROOT` обозначает новую синтетическую библиотеку на локальном NTFS, `am` и тестовые помощники — программы из `build/win-cli/bin/`. ZIP из golden помещается под именем `<asset.id>.zip` в `assets/<последние два знака ID>/`. Для A2-002 и A2-011 доказательство — конкретное чередование по исходникам согласно п. 4 задачи. Остальные десять дефектов проверены запуском.

### A2-001. После ошибки записи в индекс следующий сеанс считает неполную выдачу актуальной

```yaml
id: A2-001
class: defect
severity: high
confidence: high
category: integrity
location: {file: src/services/catalog/indexer.cpp, symbol: "Catalog::Impl::observe / ~Impl", lines: "799–828"}
violated: "ТЗ §4.8 п. 2 и требование «Необходимо распознавать состояние „ZIP зафиксирован, индекс не обновлён“» (ТЗ §12.7 п. 9, строка 914)."
expected: "После подтверждённого ZIP остаётся долговечный признак незавершённой индексации. При следующем открытии каталог может восстановить строку либо сообщить о неполноте."
actual: "На диске два ZIP, в assets одна строка, pending_ops пуст, rebuild_required=0 и writer_session=closed. Следующий писатель открывается успешно и выдаёт прежний список. Явный sync находит один добавленный ZIP."
evidence: "При обычном create вызов commit_zip заканчивается до on_indexed (src/storage/repository/repository.cpp:1851–1864, src/storage/commit/protocol.cpp:560–571). Если replace и запись rebuild_required не удались, observe сохраняет предупреждения текущего вызова. Закрытие позднее пишет closed. Catalog::open:963–976 пропускает стартовый sync. Реальный SQLITE_FULL через штатный тестовый VFS, A2-recovery-probes.log."
reproduction: "Задать AM_TEST_SCRATCH_PARENT равным новому абсолютному каталогу внутри .cache/t061. Запустить am_unit_tests.exe --gtest_filter=FaultSqlitePipeline.IndexFullAfterConfirmedCommitWarnsAndRemainsRecoverable. Тест снимает инъекцию до закрытия (tests/unit/test_fault_pipeline.cpp:69–92). В оставшейся библиотеке сравнить число ZIP с library list --json, открыть через am_writer_process_helper try ROOT - и повторить list. Лишь последующий library sync сообщает added=1."
impact: "Из обычной выдачи и основанного на ней поиска пропадает подтверждённый ассет. Архив и его содержимое сохранены."
fix_direction: "Сохранять обязанность доиндексировать независимо от отказавшей БД либо сохранять журнал до подтверждения индекса. Переход к чистому сеансу должен учитывать ошибку записи самого маркера."
```

### A2-002. Старый манифест может получить размер и время новой ревизии

```yaml
id: A2-002
class: defect
severity: high
confidence: high
category: concurrency
location: {file: src/services/catalog/indexer.cpp, symbol: "Indexer::read", lines: "458–469"}
violated: "ТЗ §§4.8.1–2, 4.9.2 — приоритет актуального ZIP и обнаружение внешнего изменения по наблюдаемым признакам."
expected: "Строка, SHA манифеста, размер и время относятся к одному экземпляру файла. После внешней замены следующая обычная синхронизация обнаруживает новую ревизию."
actual: "Манифест читается через открытый дескриптор, а размер и время затем запрашиваются по имени. У смешанной строки быстрый sync видит полное совпадение с новой версией файла."
evidence: "src/storage/repository/repository.cpp:422–441 возвращает ContainerContents прочитанного ZIP. src/storage/asset_zip/source.cpp:75–81 допускает переименование при чтении на Windows. indexer.cpp:466–469 привязывает stat пути к ранее прочитанному манифесту, 284–291 записывает обе части, 548–570 пропускает повторное чтение. AssetRepository::load отдельно сопоставляет базу и прочитанный манифест (repository.cpp:784–794)."
reproduction: "Чередование по п. 4. A выполняет rebuild с ревизией 1. Сразу после возврата verify_container в строке 464 внешняя файловая синхронизация публикует по этому имени ревизию 2 того же AssetID с иными размером и mtime. A продолжает со строки 466 и фиксирует строку. Следующий обычный sync видит stat ревизии 2 и оставляет ревизию 1. Принудительная подгонка mtime не требуется. Межпоточное окно в запуске не внедрялось."
impact: "Старые название, состав, SHA и ревизия остаются актуальными для индекса до следующего фактического изменения или принудительного перечитывания."
fix_direction: "Связать stat с открытым источником. Если идентичность пути изменилась во время чтения, повторить чтение либо оставить ассет кандидатом на ближайшую сверку."
```

### A2-003. Быстрая проверка снимает подтверждённую ошибку содержимого

```yaml
id: A2-003
class: defect
severity: high
confidence: high
category: integrity
location: {file: src/services/catalog/indexer.cpp, symbol: "Indexer::verify", lines: "682–685, 707–725"}
violated: "ТЗ §4.7 п. 3 — «Обнаруженные повреждения отражаются в состоянии библиотеки/БД». docs/user/cli.md:222–225 ограничивает quick уровнями V1–V3."
expected: "Отметка о несовпадении SHA сохраняется до успешной перепроверки соответствующего потока или замены файла с последующей проверкой."
actual: "На неизменном ZIP полный проход дал corrupt=1. После quick команда list показала health=ok. Следующий полный проход снова нашёл повреждение."
evidence: "V4 выполняется только при full. При quick map даёт ok и ветка 724–725 заменяет прежнюю строку corrupt результатом read, у которого streams=false (461–467). В A2-index-probes.log один и тот же ZIP с префиксом SHA-256 6846bd65773f6371 проходит последовательность corrupt → ok → corrupt."
reproduction: "Поместить tests/fixtures/golden/neg-v4-sha/asset.zip в ROOT. Выполнить library rebuild, library verify --full, library list, library verify, library list, library verify --full с ROOT и --json. Коды двух полных проверок равны 1, быстрой — 0. Эталон потока — neg-v4-sha/expected.json."
impact: "Каталог возвращает заведомо повреждённому ассету статус ok. Читатели индекса могут включить его в результаты как исправный."
fix_direction: "Хранить основание отрицательной проверки и уровень, достаточный для её снятия. При quick сохранять установленные V4-ошибки неизменного ZIP."
```

### A2-004. Команда rebuild не восстанавливает неполную схему v3

```yaml
id: A2-004
class: defect
severity: high
confidence: high
category: integrity
location: {file: src/storage/library/library.cpp, symbol: "schema_present / open_database", lines: "250–258, 343–355, 381–391"}
violated: "ТЗ §4.8 п. 3 — полное перестроение «без обращения к исходным архивам или прежней базе». docs/user/cli.md:186–194 предусматривает восстановление несовместимого индекса."
expected: "Недостроенная схема производной БД распознаётся. Штатная команда пересоздаёт структуру и восстанавливает строки из ZIP."
actual: "При отсутствии таблицы asset_lsh команда info возвращает state=ok, quick_check возвращает ok, а rebuild завершается с кодом 4. После прерывания последовательности DDL возможен тот же результат с отсутствующим asset_minhash."
evidence: "Схема объявляет user_version=3 в schemas/sql/index.sql:12. Семь проверяемых таблиц уже созданы к строке 170, asset_lsh и asset_minhash идут с 207 и далее. open_database выполняет DDL без общей транзакции создания. Совместимый файл переоткрывается без создания таблиц. В IndexStore::begin_rebuild очищаются строки, а put обращается к таблицам признаков (src/storage/db/index_store.cpp:129–143, 217–224). A2-schema-probes.log и A2-index-probes.log."
reproduction: "В закрытой тестовой библиотеке с pos-full сохранить исходный индекс отдельно. Создать пустой index.sqlite и выполнить префикс штатного schemas/sql/index.sql до CREATE TABLE asset_lsh, как при остановке создания схемы. PRAGMA integrity_check выдаёт ok, library info — v3/ok, library rebuild — am.db.prepare, no such table: asset_minhash. Во втором опыте исключение одной таблицы из полного v3 дало no such table: asset_lsh."
impact: "Библиотека с исправными ZIP не восстанавливается рекомендованной командой. От пользователя потребуется ручная работа со служебным файлом."
fix_direction: "Публиковать версию завершённой схемы атомарно и проверять обязательные объекты v3. Предусмотреть восстановление по ZIP при структурной несовместимости."
```

### A2-005. Временная занятость кэша удаляет индексные признаки изображений

```yaml
id: A2-005
class: defect
severity: medium
confidence: high
category: concurrency
location: {file: src/services/catalog/indexer.cpp, symbol: "Indexer::sync", lines: "520–529, 548–569"}
violated: "docs/user/cli.md:1067–1074 — успешные хеши кэшируются, rebuild/sync копируют существующие признаки. docs/architecture/matching.md, раздел «Индекс v3»."
expected: "При временно недоступном кэше sync сохраняет подтверждённую проекцию неизменных файлов или сообщает о невозможности обновления."
actual: "Занятый кэш превратился в пустой набор. При неизменных ZIP успешный sync сообщил updated=2 и удалил все строки image_hashes. После освобождения кэша следующий sync вернул их."
evidence: "src/services/match/image_features.cpp:218–226 сводит ошибку открытия или чтения к nullopt. indexer.cpp:551–565 передаёт пустой вектор в IndexTransaction::images, которая удаляет строки (src/storage/db/index_store.cpp:266–287). A2-cache-lock.log: две строки и поколение 4 → ноль и поколение 5 → две и поколение 6. В исходном кэше всё время четыре записи алгоритмов."
reproduction: "Создать библиотеку командой am_image_fixture_helper WORK/fixture, затем вызвать тот же помощник с build ROOT. На отдельном соединении к .am/cache/features.sqlite выполнить BEGIN EXCLUSIVE, удерживать до возврата am library sync ROOT --json. Проверить SELECT count(*) FROM image_hashes в индексе. Снять блокировку и повторить sync."
impact: "Визуальный поиск теряет уже вычисленные основания на время до повторной синхронизации. Первый sync завершается с кодом 0."
fix_direction: "Различать отсутствие кэша и ошибку его чтения. При временной ошибке сохранить доступную проекцию неизменных строк и передать диагностику."
```

### A2-006. После перемещения нечитаемого ZIP в индексе остаётся старый путь

```yaml
id: A2-006
class: defect
severity: medium
confidence: high
category: integrity
location: {file: src/storage/db/index_store.cpp, symbol: "mark_row", lines: "184–196"}
violated: "docs/user/cli.md:155–165 — перенос между assets и trash меняет местоположение, нечитаемый ZIP сохраняет последнюю сводку и получает новые признаки файла."
expected: "Даже когда содержимое не читается, каталог знает новый путь и принадлежность к корзине из обхода ФС."
actual: "Строка имеет health=corrupt и новый размер, но rel_path по-прежнему ведёт в assets, in_trash=0. Каждый следующий sync опять сообщает updated=1."
evidence: "Indexer::sync заносит найденный ID в present (indexer.cpp:544–549), затем передаёт только размер и время в IndexMark (572–581). Столбцы rel_path и in_trash отсутствуют в UPDATE mark_row. При следующем проходе старый путь не совпадает с новым. A2-paths-probes.log."
reproduction: "После rebuild с pos-full переместить тестовый ZIP в trash/<id>.zip и заменить его содержимое десятью байтами unreadable. Дважды запустить library sync ROOT --json. SELECT rel_path,in_trash,zip_size,health FROM assets в обоих случаях даёт старый путь, 0, '10', 'corrupt'."
impact: "Активный список содержит ассет, который лежит в корзине. Сводка корзины занижена, обычные проходы повторно выполняют ту же работу."
fix_direction: "Сохранять проверенные обходом поля местоположения вместе с отметкой здоровья, отдельно от последних прочитанных метаданных манифеста."
```

### A2-007. Проиндексированный ZIP из другой подпапки нельзя открыть по AssetID

```yaml
id: A2-007
class: defect
severity: medium
confidence: high
category: contract
location: {file: src/services/catalog/indexer.cpp, symbol: "list_candidates", lines: "181–205"}
violated: "ADR-0007, docs/decisions/ADR_log.md:137 — «xx = последние 2 hex-цифры uuid». docs/user/cli.md:136–142 описывает более широкий шаблон обхода."
expected: "Если каталог публикует строку со статусом ok, штатная операция по её AssetID может открыть тот же файл. Нарушение файловой раскладки получает диагностику."
actual: "Исправный ZIP в assets/wrong-shard/ принимается без замечаний. Команда copy по ID из list возвращает am.repo.not_found."
evidence: "list_candidates обходит произвольные подпапки; read сравнивает ID только с именем файла (468–469). AssetRepository строит путь из суффикса ID (src/storage/repository/repository.cpp:515, 770–783, 1899–1903). В A2-paths-probes.log rebuild дал indexed=1, skipped=[], ignored=[], list — health=ok, copy — код 4."
reproduction: "Поместить pos-full с правильным именем в assets/wrong-shard/ вместо assets/00/. Выполнить library rebuild, library list и library copy ROOT ffa545ed-332d-4889-be8c-43a2d3b8f800 --json."
impact: "Ассет показывается готовым к работе, хотя действия репозитория по показанному ID завершаются отказом."
fix_direction: "Согласовать правила обнаружения с адресацией репозитория. Для внешнего ZIP вне установленной раскладки явно отразить состояние и его путь."
```

### A2-008. При занятости индекса открытие теряет код locked

```yaml
id: A2-008
class: defect
severity: medium
confidence: high
category: contract
location: {file: src/storage/library/library.cpp, symbol: "open_database", lines: "371–383"}
violated: "docs/user/cli.md:99–101 — SQLite contention при открытии писателя даёт locked, open_read_only и исходную причину."
expected: "По истечении бюджета ошибка сообщает о блокировке SQLite и доступном режиме чтения."
actual: "Для index.sqlite приложение выдаёт am.library.db_error, detail='database is locked', без open_read_only. Такой же захват state или userdata возвращает am.library.locked с действием open_read_only."
evidence: "database_failure:201–207 классифицирует BUSY/LOCKED правильно. При проверке индекса open_database превращает ошибку в unavailable и на 381–383 создаёт io_error. Обёртка Library::open:627–632 обрабатывает только сохранившийся Errc::locked. A2-recovery-probes.log показывает контроль на всех трёх БД в WAL."
reproduction: "Закрыть библиотеку после am_writer_process_helper seed ROOT - 1. Через отдельное SQLite-соединение выставить PRAGMA locking_mode=EXCLUSIVE и BEGIN EXCLUSIVE в index.sqlite. Выполнить am_writer_process_helper busy_change ROOT MARKER 150, затем освободить соединение. Для сравнения повторить с userdata и state."
impact: "Клиент не различает временную занятость индекса и неисправность ввода-вывода, теряет предписанное действие."
fix_direction: "Передавать исходную структурированную ошибку занятости через этап проверки индекса до общей обработки ошибок открытия."
```

### A2-009. Будущая версия постоянной БД с переименованной таблицей объявляется испорченной

```yaml
id: A2-009
class: defect
severity: medium
confidence: high
category: contract
location: {file: src/storage/library/library.cpp, symbol: "Library::open / open_database", lines: "575–585, 343–370"}
violated: "docs/user/cli.md:115–122 различает newer и incompatible. tests/unit/test_library.cpp:208–216 требует am.library.db_version и open_read_only для более новой версии постоянной БД."
expected: "Старое приложение сообщает о более новой схеме и отказывается писать. Для классификации версии не требуется сохранение старых имён таблиц."
actual: "Для физически исправной state v4, где jobs переименована, info выдаёт incompatible вместо newer. Открытие для записи сообщает am.corrupt_data / am.library.db_error."
evidence: "После чтения user_version предикат schema_present выполняется до сравнения с поддерживаемой версией (580–585). В read-only ветке newer зависит от intact по старому списку (346, 370). Штатный тест увеличивает только user_version. A2-index-probes.log содержит оба ответа."
reproduction: "В отдельной свежей закрытой библиотеке выполнить в state.sqlite ALTER TABLE jobs RENAME TO work_items и PRAGMA user_version=4. Вызвать library info и library rebuild. Это модель будущего формата, данные владельца не используются."
impact: "Исправная библиотека более нового приложения получает сообщение о повреждении и лишается предусмотренной подсказки открытия."
fix_direction: "Сначала классифицировать прочитанный номер более новой версии. Проверку обязательных имён и полей применять только к схемам, которые приложение понимает."
```

### A2-010. Команды расходятся в признаке необходимости перестроения

```yaml
id: A2-010
class: defect
severity: medium
confidence: high
category: contract
location: {file: src/storage/library/library.cpp, symbol: "open_database", lines: "348–355, 406–410"}
violated: "docs/user/cli.md:115–123, 167–181 — info и list сообщают состояние индекса, sync отказывает при обязательном rebuild."
expected: "Значение rebuild_required в машинном ответе согласуется с доступностью индекса и решением sync."
actual: "Без строки rebuild_required команда info указывает false, list — true, sync отказывает. При несовместимом алгоритме и сохранённом значении '0' уже list указывает false при state=incompatible из info. Текст предупреждения и булево поле расходятся."
evidence: "Library сравнивает значение с '1', IndexStore::rebuild_required считает всё кроме '0' неполным (src/storage/db/index_store.cpp:371–376). list_library читает строки и этот второй признак без проверки DatabaseState (src/application/common/library_service.cpp:311–321). Catalog::open:889–896 отдельно формирует предупреждение. A2-index-probes.log, A2-schema-probes.log."
reproduction: "В первой копии библиотеки удалить только запись meta.rebuild_required и вызвать info, list и sync. Во второй оставить значение '0' и изменить meta.name_key_algo на 'old'. Сравнить info и list --json --verbose. Во втором случае stdout list содержит false, stderr содержит The library index needs rebuilding."
impact: "Автоматизация по одному и тому же полю принимает противоположные решения о пригодности индекса."
fix_direction: "Вычислять доступность и эффективный признак rebuild одной функцией, учитывающей схему, алгоритмы и отсутствие маркера. Использовать её в info, list и sync."
```

### A2-011. Строки list и флаг их пригодности читаются из разных состояний WAL

```yaml
id: A2-011
class: defect
severity: medium
confidence: high
category: concurrency
location: {file: src/application/common/library_service.cpp, symbol: "list_library", lines: "313–321"}
violated: "docs/user/cli.md:136–139, 176–181 — читатель видит предыдущее состояние до commit, получает assets и rebuild_required текущего индекса."
expected: "Выданные строки и их признак rebuild_required происходят из одного зафиксированного состояния."
actual: "Два законченных SELECT выполняются в autocommit. Писатель может опубликовать rebuild между ними; тогда устаревшие строки сопровождаются флагом из нового индекса."
evidence: "IndexStore::list (src/storage/db/index_store.cpp:384–402) копирует строки в вектор и завершает свой SELECT. Потом list_library:316 вызывает rebuild_required (index_store.cpp:371–376). Rebuild атомарно публикует новые строки и '0' в IndexTransaction::commit (297–305). Между запросами читающей транзакции нет."
reproduction: "Чередование по п. 4. Имеются корректный ZIP A и ожидающий rebuild индекс с нулём строк и флагом '1'. Читатель завершает SELECT строк. Писатель завершает rebuild и получает одну строку и флаг '0'. Читатель выполняет второй SELECT. Его JSON содержит пустой assets и false — этого сочетания не было ни в одном из двух снимков. Барьер между SELECT в CLI не внедрялся."
impact: "При параллельном просмотре и перестроении клиент может принять заведомо неполную выборку за актуальную."
fix_direction: "Охватить получение строк и признаков готовности одной читающей транзакцией на одном соединении либо одним запросом к одному снимку."
```

### A2-012. Первый явный sync не сообщает о добавленном им ассете

```yaml
id: A2-012
class: defect
severity: medium
confidence: high
category: contract
location: {file: src/application/common/library_service.cpp, symbol: "sync_library", lines: "325–343"}
violated: "docs/user/cli.md:155–173 — отчёт команды содержит добавленные, обновлённые и неизменённые ZIP и новые missing."
expected: "Если индекс до вызова был пуст, пользователь видит добавление найденного ZIP или отдельный отчёт о том, что добавление сделал этап открытия."
actual: "До команды list возвращал пустой массив, после неё — один ассет. Единственный итог sync дал added=0, unchanged=1."
evidence: "Library::init устанавливает маркеры индекса, но не writer_session (src/storage/library/library.cpp:504–509). Его отсутствие запускает sync при открытии (src/services/catalog/indexer.cpp:963–976). Результат сохраняется в OpenReport::sync. Затем sync_library выполняет второй проход и возвращает только его счётчики. A2-first-sync-migrations.log."
reproduction: "Выполнить library init ROOT. Скопировать pos-full в правильный путь. До первого открытия писателем выполнить library list, затем library sync ROOT --json и снова list. В опыте индекс перешёл с 0 строк к 1 при added=0."
impact: "Скрипт, который реагирует на новые ассеты по результату sync, пропускает добавление. Похожая потеря счётчиков возможна после незакрытого сеанса."
fix_direction: "Сохранить восстановление при открытии, но согласовать с явно запрошенной операцией и вернуть полный результат вызова. Учесть различие обычного sync и --full."
```

### A2-013. Полная проверка БД не замечает нарушенные внешние ключи

```yaml
id: A2-013
class: risk
severity: medium
confidence: high
category: integrity
location: {file: src/storage/library/library.cpp, symbol: "Library::check_database / migrate", lines: "303–305, 441–466"}
violated: "Нет отдельного требования запускать foreign_key_check. ТЗ §14.7.7 требует проверять результат миграции постоянных данных; schemas/sql/userdata.sql:34 задаёт проверяемую связь."
expected: "Пользователь может отличить физическую исправность БД от целостности связей между постоянными записями."
actual: "Полный verify вернул status=ok для userdata с элементом отсутствующей коллекции. Шаги миграции также проверяют только integrity_check и номер версии."
evidence: "В A2-index-probes.log PRAGMA foreign_key_check вернула ('collection_items',1,'collections',0), а library verify --full — код 0 и userdata.status=ok. Физическая проверка страниц в данном случае действительно успешна."
reproduction: "Пропуск диагностики воспроизведён. В отдельной тестовой копии при foreign_keys=OFF вставлен один collection_items для отсутствующего coll_id. Не воспроизведено образование такого сироты штатным писателем; проверенный путь открытия включает foreign_keys=ON."
impact: "Логически повреждённая или перенесённая из другой программы БД может пройти полную проверку и проверку результата миграции."
fix_direction: "Для полной проверки постоянных БД и проверки результата миграции рассмотреть отдельный foreign_key_check с указанием таблицы и ключа. Быстрое открытие не требует полного сканирования."
```

### A2-014. Замена несовместимого индекса при активном читателе зависит от трёх переименований

```yaml
id: A2-014
class: risk
severity: medium
confidence: high
category: concurrency
location: {file: src/storage/library/library.cpp, symbol: "stale", lines: "310–317"}
violated: "Риск на границе гарантии из docs/user/cli.md:136–139. Обычная перестройка в одной SQLite-транзакции покрыта тестом Indexer.RebuildRollbackPreservesRowsFlagAndReaderView."
expected: "При конкурирующем читателе старая группа файлов остаётся целой и читаемой до безопасной смены либо операция сообщает о временной занятости."
actual: "Для несовместимой схемы writer пытается по очереди переименовать WAL, SHM и основной файл. В Windows удалось подтвердить отказ на первом имени при работающем читателе. Успешно перемещённые до возможной поздней ошибки имена функция обратно не переносит."
evidence: "library.cpp:381–391 закрывает только собственное соединение и вызывает stale. A2-paths-probes.log: читатель с BEGIN/SELECT продолжил видеть прежний title, rebuild завершился am.io_error при rename WAL; все три исходных имени сохранились. После завершения читателя тот же rebuild прошёл."
reproduction: "Не воспроизведено разделение набора файлов при ошибке на втором или третьем rename. Проверенная граница: закрытая библиотека с индексом v2, отдельный читатель BEGIN и SELECT title FROM assets, параллельно library rebuild. Отказ после успешного первого rename в ОС не внедрялся."
impact: "На Windows длительный читатель может отложить обновление индекса. При более поздней ошибке на другой ФС есть риск неполного набора для последующего открытия или разбора."
fix_direction: "Координировать замену с действующими читателями и обработать частичный перенос всего набора. Сохранять признак временной занятости, когда причина известна."
```

### A2-015. Публичная транзакция индексатора допускает commit после незавершённой вставки

```yaml
id: A2-015
class: risk
severity: medium
confidence: high
category: integrity
location: {file: src/storage/db/index_store.cpp, symbol: "IndexTransaction::observed / insert / commit", lines: "248–258, 290–305"}
violated: "Нет отдельного контракта продолжения после ошибки insert. ТЗ §4.8 связывает строки индекса с одним состоянием ZIP."
expected: "Повторный или обобщённый вызывающий код может безопасно отреагировать на ошибку insert без публикации части записи."
actual: "Только Errc::corrupt_data блокирует дальнейший commit. Ошибка ограничения в одном из дочерних INSERT оставляет ранее выполненные SQL в транзакции."
evidence: "put добавляет assets, затем дочерние files (86–120); каждый insert_row — отдельный statement. Два файла с одинаковым file_id конфликтуют по schemas/sql/index.sql:67–68 (первичный ключ files). SQLITE_CONSTRAINT преобразуется в io_error (src/storage/db/sqlite.cpp:17–24). После такой ошибки commit(rebuilt_at) всё ещё может установить готовность индекса."
reproduction: "Не воспроизведено через CLI. Для проверки API: begin_rebuild, затем IndexRecord с двумя одинаковыми file_id и допустимыми остальными полями. Если вызывающий обработал отказ insert как пропуск и затем вызвал commit(time), незавершённая часть записи может быть опубликована. Текущие rebuild и sync распространяют ошибку через take и откатывают транзакцию."
impact: "Новый клиент storage API может опубликовать неполную проекцию с признаком завершённого rebuild."
fix_direction: "После любой ошибки составной записи запретить commit этой транзакции либо изолировать одну запись savepoint, если пропуск строки входит в контракт."
```

### A2-016. Прямой доступ к Indexer обходит сериализацию временного снимка признаков

```yaml
id: A2-016
class: risk
severity: medium
confidence: medium
category: concurrency
location: {file: include/am/services/catalog/indexer.hpp, symbol: "Indexer::features_ / Catalog::indexer", lines: "106–108, 134"}
violated: "Нет явно заявленной потокобезопасности самостоятельного Indexer. Актуально для общего Catalog с несколькими потребителями перед M5."
expected: "Состояние снимка признаков принадлежит одному проходу, либо требования к сериализации вызовов явно заданы API."
actual: "sync и rebuild записывают в общие поля указатель на локальный снимок и флаг прохода. Catalog::sync берёт mutex, но публичный Catalog::indexer() возвращает ссылку, через которую вызывается rebuild."
evidence: "src/services/catalog/indexer.cpp:482–495, 520–535 — запись полей до начала транзакции SQLite и сброс в PassReset. read:470–473 обращается к ним. Catalog::sync:1014–1018 берёт mutex, прямой доступ:995 его не удерживает. application/common/library_service.cpp:299–303 иллюстрирует прямой вызов в рамках отдельной команды."
reproduction: "Не воспроизведено в штатном CLI: команды открывают отдельные каталоги и писатели защищены owner lock. Для проявления нужны два одновременных прохода на одном объекте Indexer в одном процессе. Инструментальный этап сеанса A проводится отдельно."
impact: "В многопоточном клиенте один проход может изменить или очистить состояние другого до завершения его работы."
fix_direction: "Передавать снимок как параметр конкретного прохода либо обеспечить одну явно выраженную границу сериализации доступа к индексатору."
```

### A2-017. Явный rebuild повторяет только что завершённую перестройку несовместимого индекса

```yaml
id: A2-017
class: recommendation
severity: medium
confidence: high
category: performance
location: {file: src/application/common/library_service.cpp, symbol: "rebuild_library", lines: "299–307"}
violated: "ТЗ §4.8.3 требует полного восстановления из ZIP. Требования к числу проходов и к длительности этой команды не заданы."
expected: "Одна полная индексация доступных ZIP даёт отчёт явной команды, включая пропуски и время."
actual: "Catalog::open автоматически перестраивает пересозданный индекс, затем rebuild_library ещё раз запускает полный rebuild. В JSON попадает только длительность последнего прохода."
evidence: "src/services/catalog/indexer.cpp:937 запускает первый rebuild; library_service.cpp:302–305 — второй. Пересоздание выставляет index_generation=0 в library.cpp:387–390, каждый commit(rebuilt_at) увеличивает его в index_store.cpp:297–305. В A2-index-probes.log после одной CLI-команды на тестовом v2 поколение нового индекса равно 2."
reproduction: "Создать ROOT с pos-full и действующим индексом, закрыть библиотеку, выставить PRAGMA user_version=2 в тестовой копии индекса, один раз выполнить library rebuild ROOT --json; прочитать meta.index_generation у нового файла. Между проходами других писателей не было."
impact: "При обновлении схемы повторно читается вся библиотека, повторяются валидация и запись FTS/LSH. Замер времени на большой коллекции не проводился."
fix_direction: "Вернуть отчёт автоматической перестройки из этапа открытия и использовать его для явной команды либо поручить перестройку одному из двух этапов."
```


## Прогоны и журналы

| Платформа | Фактический итог | Время CTest |
|---|---|---:|
| Windows, минимальная сборка с CI, повтор с доступом на чтение к зависимостям | `100% tests passed, 0 tests failed out of 189`, JUnit 189 PASS | 67,57 с |
| Windows, область A2, имеющаяся CLI-сборка этой ветки | `100% tests passed, 0 tests failed out of 97`, JUnit 97 PASS | 175,11 с |
| WSL, сборка CLI в автономном режиме, область A2 | `100% tests passed, 0 tests failed out of 85`, JUnit 83 PASS, 2 SKIP | 456,07 с |

Команды запускались из корня проекта. В Windows `AM_PYTHON_EXTRA_PATH` указывал на абсолютный путь к `.cache/pylib`.

```powershell
tools\build_min.cmd --offline --ci
ctest --test-dir build/win-cli -j 3 -LE periodic -R '^(Sqlite\.|SqliteBusy|FaultSqlite|Indexer\.|IndexScale\.|Sync\.|StateJobs\.|OperationLog\.|CatalogLog\.|StateJournal\.|Library\.|DatabaseChecks\.|LibraryVerify\.|cli_state_recovery$|cli_library_(rebuild_list|sync|verify_database_pages)$|sql_check$)' --output-on-failure --output-log .cache/t061/A2-win-db.log --output-junit ../../.cache/t061/A2-win-db.xml
```

```bash
bash tools/build_linux.sh cli --offline --ci -LE periodic -R 'Sqlite|Indexer|IndexScale|Sync\.|StateJobs|OperationLog|CatalogLog|StateJournal|Library\.|cli_state_recovery|cli_sqlite_busy|sql_check'
```

Первый прогон Windows завершился строкой `99% tests passed, 1 tests failed out of 189`: `schema_check` не смог загрузить `jsonschema.Draft202012Validator` в песочнице. Повтор той же команды с доступом к установленному модулю завершился с кодом 0. WSL запускался после разрешения доступа к службе, поскольку первый запуск получил `Wsl/Service/CreateInstance/E_ACCESSDENIED` до сборки. Пропуски WSL — `Sync.FullDetectsEqualSizeAndRestoredMtime` (том не воспроизвёл точный mtime) и `SqliteBusyProcess.copy` (продуктовой записи требуется проверенный NTFS). Оба теста прошли в Windows. [Первый Windows-прогон](A2-win-min.log) · [Повтор](A2-win-min-retry.log) · [Выборка Windows](A2-win-db.log) · [Выборка WSL](A2-wsl.log)

Штатная выборка подтвердила откат транзакций sync/rebuild, чтение предыдущего зафиксированного индекса на отдельном соединении, атомарную запись свидетельств журнала и повтор после освобождения SQLite-писателя. Отдельный контроль с занятым индексом показал также нормальный путь предупреждения: когда `rebuild_required=1` успел сохраниться, следующий sync потребовал rebuild. Это иной результат, чем при отказе обеих записей в A2-001. [Контроль занятости](A2-contention.log)

## Передача сеанса

Завершены A1 и A2. Промежуточный отчёт A2 и журналы лежат в `.cache/t061/` вне Git. Изменений отслеживаемых файлов и новых коммитов нет. Следующий этап — A3 «Недоверенный ввод», в новом чате сеанса A по правилу объёма контекста.
