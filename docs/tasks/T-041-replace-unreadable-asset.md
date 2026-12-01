# T-041. Замена нечитаемого ассета из резервной копии (P1, часть 4)

**Исполнение:** по `AGENTS.md` в ветке `codex/T-041`. Если у Codex нулевой лимит, задачу выполняет управляющий по процедуре T-032/T-033.

**Статус:** done · **Веха:** P1, резервирование · **Основание:** ТЗ v1.8 §4 п. 3 и 4 («повреждённые ассеты автоматически не удаляются»), §14.3 п. 7, 9, §15 п. 22, 110, 120; ADR-0006 (протокол фиксации), ADR-0025, ADR-0030 п. 6 (+ уточнения 2026-11-29); `fs_support.md` (замена одним переименованием); решение В-4 T-039; замечание 3 приёмки T-040

## Зачем

Главный сценарий восстановления — «ассет испорчен, починить его из копии». В T-039 замена работает, только пока манифест цели читается: она сверяет ревизию и SHA манифеста. Если у цели повреждён EOCD, центральный каталог или манифест (`current_unreadable`), `restore-assets --on-conflict replace` отказывает с `am.backup.current_unreadable` (код 4). Пользователю остаётся `copy`: новый ID, испорченный ассет остаётся рядом.

## Что выяснено при уточнении (2026-12-01)

1. **`.am-bak` не используется.** По `fs_support.md` замена выполняется одним атомарным переименованием поверх цели (`FileRenameInfoEx` с POSIX-семантикой на Windows, `rename()` + `fsync(dir)` на POSIX). Предпосылка черновика о «нечитаемом `.am-bak`» неверна: отдельного файла, который `recover` должен был бы разбирать, нет.
2. **Настоящий разрыв — форма базы.** `commit::matches_base` всегда сравнивает размер, mtime и **SHA манифеста** цели (`manifest_hash` открывает ZIP). Для нечитаемой цели это исключение `corrupt_data`:
   - в `commit_zip` — перед заменой (проверки после `after_verified_journal` и `before_replace`);
   - в `recover` — для строки в состоянии `verified` с временным файлом. Это хуже всего: вместо отката получается `failed`, и строка журнала остаётся.
3. **Ревизия при замене неизвестна, а ZIP копии менять нельзя.** Верификатор `restore_backup` требует, чтобы ZIP совпадал с копией побайтно (SHA файла и ревизия по `backup-manifest.json`). Значит, след замены нельзя записать в `history` ZIP — только в журнал библиотеки.
4. **Атомарное переименование уничтожает старые байты.** Без явной меры испорченный файл исчезает безвозвратно. Это противоречит ТЗ §4 п. 3 («повреждённые ассеты автоматически не удаляются»): замена делается по `--yes`, но порча могла быть частичной и представлять ценность для разбора.
5. **План уже знает размер и SHA всего файла.** `restore_assets` для нечитаемой цели вычисляет `current.size`/`current.sha256` (если байты читаются на уровне ОС). Это и будет база.

## Решения

### 1. Вторая форма базы — «файл целиком»

- В `db::BaseSnapshot` добавить `std::optional<std::string> file_sha256`. Если поле задано, база — **файл целиком**: сравниваются размер, mtime и SHA-256 всего файла, ZIP не открывается. `manifest_sha256` и `revision` в этой форме пусты.
- `matches_base` выбирает форму по наличию `file_sha256`. Прежняя форма не меняется ни в коде, ни в поведении.
- Форма «файл целиком» допускается только для `kind = restore_backup` с явным флагом запроса (п. 3). Остальные операции её не создают; попытка — `am.commit.invalid_operation` (защита от тихого ослабления проверки).
- Проверки под `AssetLock` — в тех же точках, что сейчас: в `prepare` (через `copy_source->prepare`), после `after_verified_journal` и перед заменой. Каждая читает файл целиком. Это осознанная цена (до трёх чтений испорченного файла); замер не требуется, но отчёт приводит время для ZIP 100 МиБ.

### 2. Журнал и `recover`

- `pending_ops` получает столбец `base_file_sha256 TEXT` (NULL — прежняя форма). Это аддитивная миграция `state` 2 → 3 по существующему циклу T-040 (резервная копия, `integrity_check`, откат; read-only не мигрирует). Записать в `versioning.md`.
- **Замечание 3 приёмки T-040 закрыть здесь же.** Шаг v3 — явный `ALTER TABLE pending_ops ADD COLUMN base_file_sha256 TEXT` в коде миграции. Шаг v2 перевести с подстроки `state.sql` на явную константу DDL того же содержания. `state.sql` остаётся полной схемой свежей базы (`user_version = 3`, столбец в `CREATE TABLE pending_ops`). Тест сверяет, что база, созданная из `state.sql`, и база, мигрированная 1 → 2 → 3, дают одинаковую схему (`sqlite_schema` без учёта порядка).
- `StateJournal` пишет и читает новый столбец. База версии 2 открывается только после миграции (существующее правило записи).
- `recover` для строки с `base_file_sha256` использует ту же развилку, что и сейчас, но `matches_base` в форме «файл целиком»:
  - `prepared` → откат;
  - `verified` с временным файлом: временный файл равен `verified` **и** цель совпадает с базой по SHA файла → довести замену, иначе откат без изменения цели;
  - `committed`/`indexed` → как сейчас (цель сверяется с `verified`).
  - Ни одна ветка не открывает испорченный ZIP как ZIP. Исход `failed` для этой формы допустим только при ошибке ввода-вывода или ресурсов, не из-за порчи цели.

### 3. Запрос и план

- `RestoreBackupRequest`: новое поле `std::optional<FileEvidence> expected_unreadable` (размер + SHA файла). Оно взаимоисключающее с парой `expected_revision`/`expected_manifest_sha256`; оба задания сразу — `am.repo.invalid_operation`.
- `copy_source->prepare` для `expected_unreadable`:
  - цель существует в ожидаемом расположении (`assets/` или `trash/`), второго расположения нет;
  - размер и SHA файла совпадают с ожидаемыми, иначе `am.repo.import_current_changed`. Это касается и случая, когда цель «починилась» или стала читаемой: план устарел;
  - возвращает `BaseSnapshot` в форме «файл целиком».
- `restore_assets`:
  - для `current_unreadable` с вычисленным `current.sha256` в `actions` добавляется `replace`;
  - `--on-conflict replace` требует `--yes` (как обычный `replace`); `--dry-run` показывает план без записи;
  - если байты цели не читаются на уровне ОС (`current.sha256 = null`), `replace` по-прежнему отказывает с `am.backup.current_unreadable`, код 4, до первой записи;
  - строка плана для такого ассета содержит `current.size`, `current.sha256`, `current_unreadable: true`, `preserve: "hardlink" | "copy"` (ожидаемый способ, п. 4).
- `restore-userdata` и слияние userdata при `--with-userdata` работают как в T-039: замена ZIP не меняет правил слияния.

### 4. Судьба испорченного файла — сохраняется

- Перед заменой испорченный файл сохраняется в `.am/damaged/<asset_id>.<op_id>.zip`:
  - жёсткая ссылка на текущий файл цели (тот же том, без копирования байтов);
  - если ссылки не поддерживаются (`EXDEV`, `EPERM`, `ENOTSUP`, `ERROR_NOT_SAME_DEVICE`, `ERROR_INVALID_FUNCTION`, `ERROR_NOT_SUPPORTED`; на drvfs — по факту ответа) — копия через временное имя `.partial` + `fsync` + переименование;
  - результат сверяется с базой по размеру и SHA файла; расхождение → отказ до замены, сохранённая копия удаляется.
- Сохранение выполняется под `AssetLock`, после проверки базы в `prepare` и до перехода журнала в `verified`. Нехватка места при копии → `am.storage.insufficient_space`, цель не меняется.
- `.am/damaged/` не входит в резервную копию (состав ADR-0030 п. 1 не меняется), не индексируется, `rebuild` и `sync` его не читают. Программа **ничего оттуда не удаляет автоматически** (ТЗ §4 п. 3); удаляет владелец вручную. Команда очистки — вне задачи.
- `library verify` и экспорт диагностики сообщают число и суммарный размер файлов в `.am/damaged/` как информацию (`am.library.damaged_preserved`, info), без имён ассетов в диагностике.
- `recover` при откате операции удаляет `.am/damaged/<asset_id>.<op_id>.zip` **только** если цель по-прежнему совпадает с базой по SHA файла: испорченные байты остались на месте, дубль не нужен. Иначе сохранённый файл остаётся.

### 5. Ревизия нового ассета и журнал

- Новый ассет — ZIP копии без изменений, его ревизия — ревизия из копии. Монотонность не проверяется: ревизия испорченной цели неизвестна. Это фиксируется в `backup.md`, раздел про `replace`.
- Индекс обновляется через `on_indexed`, как для обычного `restore_backup`.
- `op_log` получает запись `asset.replaced_unreadable`: `asset_id`, `op_id`, прежние размер и SHA файла, новая ревизия, способ сохранения (`hardlink`/`copy`), относительный путь сохранённого файла. Имя ПК, пользователя и абсолютные пути не пишутся.
- Результат команды для такого ассета: `result: "replaced"`, `replaced_unreadable: true`, `preserved: "<относительный путь>"`.

### 6. Документация

- `docs/specifications/backup.md` — абзац про `current_unreadable` (сейчас «Replace отказывает до записи»): новое поведение, сохранение в `.am/damaged/`, ревизия из копии.
- `docs/user/cli.md` — `restore-assets`: `replace` для нечитаемой цели, `--yes`, сохранённый файл, ручная очистка.
- `docs/specifications/fs_support.md` — жёсткая ссылка и запасная копия для сохранения.
- `docs/plan/fault_matrix.md` — строки для новых точек сбоя.
- `versioning.md` — `state` 3.

## Файлы

Ожидаемые (отклонения — в отчёт, раздел «Отклонения от раздела „Файлы“»):

- `include/am/storage/db/commit_journal.hpp`, `src/storage/db/state_journal.cpp` — форма базы, столбец.
- `include/am/storage/commit/protocol.hpp`, `src/storage/commit/protocol.cpp` — `matches_base`, разрешение формы, точка сбоя `after_preserve`, `recover`.
- `include/am/storage/repository/repository.hpp`, `src/storage/repository/repository.cpp` — `expected_unreadable`, сохранение в `.am/damaged/`, `op_log`.
- `src/storage/library/library.cpp` — миграция `state` 2 → 3, явная константа шага v2.
- `schemas/sql/state.sql` — `user_version = 3`, столбец.
- `src/services/backup/restore_assets.cpp`, CLI `restore-assets` — план и действие.
- `src/services/catalog/…` или `src/application/common/diagnostics.cpp` — информация о `.am/damaged/` в `library verify` и диагностике.
- Тесты: `tests/unit/test_commit_protocol*.cpp`, `test_state_journal.cpp`, `test_library.cpp`, тесты T-039 для `restore-assets`, процессный тест убийства (по образцу `BackupProcess`/`FaultProcess`).
- Документы из п. 6, `acceptance_matrix.md` (K-119, K-120).

## Тесты

Все тесты помечаются `req` (`K-119`, `K-120`, `ADR-0030`; протокол — также `ADR-0006`).

1. **U-1 замена.** Три вида порчи цели: EOCD, центральный каталог, манифест (байты читаются). `restore-assets --on-conflict replace --yes` → цель побайтно равна ZIP копии; индекс равен `rebuild` (оракул T-035); `.am/damaged/<id>.<op>.zip` побайтно равен прежнему файлу; запись `asset.replaced_unreadable` в `op_log`; ассет в корзине заменяется в корзине.
2. **U-2 устаревший план.** После плана цель меняется: другие байты, тот же размер с другим SHA, стала читаемой, перемещена в корзину, удалена. Во всех случаях — `am.repo.import_current_changed`, цель и `.am/damaged/` не изменены, временных файлов нет.
3. **U-3 подтверждение и отказ.** Без `--yes` → отказ до записи. `--dry-run` → план с `replace` в `actions`, `preserve`, без записи. Байты цели не читаются на уровне ОС (тестовая подмена чтения) → прежний отказ `am.backup.current_unreadable`, код 4.
4. **U-4 точки сбоя (T-009/T-036).** Внедрённый отказ в каждой `FaultPoint`, включая новую `after_preserve`. Затем повторное открытие → `recover`:
   - до `committed` — откат, цель равна испорченному файлу по SHA, дубль в `.am/damaged/` удалён;
   - после `committed` — завершение, цель равна копии, сохранённый файл на месте;
   - исход `failed` не встречается; `recovery_pending` после открытия нет;
   - повтор команды после отката проходит.
5. **U-5 процессный kill.** Настоящий процесс убивается после сохранения и после замены (по образцу `BackupProcess`) → после повторного открытия цель и `.am/damaged/` соответствуют U-4.
6. **U-6 сохранение.** Жёсткая ссылка недоступна (внедрённый отказ) → копия, сверка SHA. Нехватка места при копии (внедрённая) → `insufficient_space`, цель не тронута, частичной копии нет. Сохранённый файл расходится с базой (внедрённая подмена) → отказ до замены.
7. **U-7 защита формы.** Форма «файл целиком» в запросе фиксации другого `kind` → `am.commit.invalid_operation`. Оба вида ожидаемой базы в `RestoreBackupRequest` → `am.repo.invalid_operation`.
8. **M-1 миграция.** База `state` версии 1 и 2 мигрирует в 3; строки `pending_ops` версии 2 читаются с `base_file_sha256 = NULL` и восстанавливаются прежним путём. Схема свежей базы из `state.sql` равна схеме мигрированной 1 → 2 → 3. Read-only не мигрирует. Библиотека, восстановленная `restore-backup`, получает `state` 3.
9. **V-1 диагностика.** `library verify` и экспорт диагностики сообщают число и размер файлов `.am/damaged/` (info), без имён; `rebuild`/`sync` их не видят; `backup` их не копирует.
10. Все прежние тесты зелёные: `Backup.*`, `BackupEpoch.*`, `BackupProcess`, T-039, `golden_zip`, `import_corpus.*`, `e2e-*`, `small_volume`, `WriterProcess.*`, `FaultProcess.*`. `check_skips.py` без неожиданных пропусков. Правило В-3 T-038 и проба удерживаемого дескриптора T-040 для drvfs действуют. На ext4 в CI положительные сценарии выполняются.

## Критерии приёмки

1. `replace` для `current_unreadable` работает по пп. 1–5; прежние формы замены не изменились.
2. `recover` никогда не открывает испорченную цель как ZIP; U-4/U-5 без `failed`.
3. Испорченный файл сохраняется и автоматически не удаляется (кроме дубля при откате по п. 4).
4. Миграция `state` 2 → 3 записана в `versioning.md`, `sql_check` зелёный; замечание 3 приёмки T-040 закрыто. `backup.v1`, схема и golden 1.0, корпус T-034, сценарии T-035 не изменены.
5. K-119, K-120 в `acceptance_matrix.md` — по фактам прогонов.
6. Отчёт по `AGENTS.md`: прогоны min, cli (normal/offline), WSL; отклонения от раздела «Файлы».

## Вне задачи

- Ремонт ZIP «на месте» (восстановление центрального каталога, извлечение уцелевших записей).
- Команда очистки `.am/damaged/` и её отображение в GUI (M5).
- Изменение формата 1.0 и `backup.v1`.
- Замена нечитаемой цели при импорте `add-ready` и в других путях, кроме `restore-assets`.
- Класс ошибки `am.backup.source_changed` и режим `owner_lock` на drvfs (замечания 1–2 приёмки T-040) — отдельная доработка резервирования.

## Отчёт исполнителя

Ветка `codex/T-041` создана от текущего `main`, SHA `bbcf145`.
T-040 принята и слита управляющим. Прочитаны AGENTS.md, CLAUDE.md и задача;
начато изучение протокола фиксации, восстановления и слияния из копии.
Файлы владельца не меняются.

### Вопросы

**В-4. Агрегаты сохранённых файлов в CLI verify.** Проверка реального пути
вывода показала: `Catalog::verify` передаёт информационную диагностику, но
`application::verify_library` не сериализует её в JSON, а обычный текст печатает
только message_id без count/bytes. Для выполнения V-1 требуется точечно добавить
структурный агрегат в `include/am/services/catalog/indexer.hpp`, перенести его
в необязательный `damaged_preserved` в `src/application/common/library_service.cpp`
и вывести число/байты в текстовом `library verify` в `src/application/cli/main.cpp`.
Поля/строка появляются только при ненулевом числе файлов; обычный вывод не меняется.
Ядро не формирует текст, CLI использует английское сообщение.
**Решение управляющего:** разрешено. Ядро отдаёт только структуру count/bytes,
без путей, имён и текста. Необязательный JSON `damaged_preserved: {count, bytes}`
и одна английская строка появляются только при ненулевом count. Код выхода не
меняется. Диагностика в library.json сообщает те же count/bytes без имён.
Тест сравнивает оба CLI-вывода до/при/после наличия файла; единственное
нормализованное прежнее значение — отдельно измеряемое duration_ms.

**В-3. Совместимость расписания со state 3.** Первый целевой Windows-прогон
выявил отказ `LogContext.JobAndWorkerProgressHaveJobAndLibraryIdentity`:
`state: newer schema version`. В `src/storage/library/backup.cpp`, функция
`require_schedule`, жёстко разрешена только версия 2. Требуется точечная
адаптация: расписание доступно для 2 и 3, версии выше 3 — прежний отказ
`am.library.db_version`, ниже 2 — `am.backup.schedule_unavailable`.
**Решение управляющего:** изменение разрешено. Проверяется диапазон от 2 до
общей `db::state_schema_version`, той же константы, что задаёт цель миграции
в `library.cpp`; ниже — schedule_unavailable, выше — db_version. Тест проверяет
расписание на read-only v2 без миграции и после миграции в v3. Проверки миграции
`Library.StateV3MigrationMatchesFreshSchemaAndPreservesLegacyPendingRows` и
`Library.StateV3MigrationFailureRollsBackBothSteps` фактически прошли.

**В-1. Восстановление после `verified`.** П. 2 требует довести замену,
если временный файл совпадает с `verified`, а цель — с базой. Это текущий
контракт `recover` (`protocol.cpp`): после `after_verified_journal` и
`before_replace` — завершение; после `after_replace` при совпадении цели с
`verified` — `already_committed`. U-4 одновременно требует откат во всех
точках до `committed`, а U-5 ссылается на это правило. Предлагается приоритет
п. 2: `prepared` (включая `after_preserve`) — откат; `verified` с доказанной
базой и временным файлом — завершение; после замены — завершение по SHA нового
файла.
**Решение управляющего:** приоритет п. 2 подтверждён. Ошибка формулировки
«до committed — откат» относится к U-4/U-5. Prepared откатывается (включая
after_preserve); verified с доказанной базой/временным файлом завершается;
after_replace узнаётся по SHA нового файла, committed/indexed завершаются.
Сохранённый дубль удаляется при откате только при наличии старых байтов в цели.
Живое прерывание новой whole-file операции после verified сохраняет строку и
доказанные файлы для этого восстановления; явная отмена/конфликт базы откатывают
попытку. Прежняя форма фиксации не меняется.

### Отклонения от раздела «Файлы»

**В-2 (разрешено управляющим).** Точечные изменения за перечнем:
`tests/unit/test_backup_schedule.cpp` (фикстура старой state без нового столбца,
ожидание текущей версии 3 и будущей 4), `tests/cli/test_library_cli.py`
(только ожидаемая версия state 3), `resources/messages/en.toml` (английские
сообщения `am.library.damaged_preserved`, `am.commit.invalid_operation`,
`am.storage.insufficient_space`), `docs/research/libraries.md`
(существующие SQLite/OS hardlink и запасная копия; требование CLAUDE.md).
Новые зависимости и изменения min не требуются. Libraries.md изменён только
в описании SQLite/файловых операций; строки libarchive, 7-Zip и 7z.dll не тронуты
(параллельный спайк S1).

**В-3 (разрешено управляющим).** `src/storage/library/backup.cpp`: диапазон
поддержки расписания по общей константе версии из уже разрешённого
`include/am/storage/db/commit_journal.hpp`, без дублирования номера в backup.cpp.

**В-4 (разрешено управляющим).** `include/am/services/catalog/indexer.hpp`,
`src/application/common/library_service.cpp`, `src/application/cli/main.cpp`:
структурный агрегат и оба представления verify, без изменения обычного вывода.

Процессные проверки расширяют существующие `tests/integration/commit_crash_helper.cpp`,
`tests/unit/backup_process_helper.cpp`, `tests/cli/test_backup_process.py`
(предусмотренные задачей процессный kill и сквозной оракул T-035). CMake и новые
цели не потребовались. Опубликованные схемы manifest/backup, golden, корпус
T-034 и прогонщик/сценарии T-035 не изменены.

### Реализация и проверки

Начата независимая часть: `BaseSnapshot.file_sha256`, сериализация в журнале,
свежая state 3, встроенная миграция 2 → 3 и явный неизменяемый DDL шага 1 → 2.
Добавлены проверки равенства свежей/мигрированной схемы, сохранения старых строк,
отката обоих шагов при сбое и round-trip двух форм базы. Добавлены выбор
целого файла в `matches_base` и явный запрет формы для других операций.
Реализованы сохранение, whole-file prepare/проверки/восстановление, план и
подтверждённая замена, информационные агрегаты в Catalog и ZIP диагностики.
Вывод агрегатов CLI по В-4 реализован. Основная часть — коммит `20458c2`,
агрегаты и проверки CLI по В-4 — `b88b02e`, дополнение каталога сообщений —
`8e502bc`. Финальные обязательные прогоны завершены на последнем SHA.

Метод сохранения фиксируется до verified отдельным фактическим событием
`asset.preserved_unreadable` в существующем op_log. Это сохраняет hardlink/copy
через убийство без дополнительного столбца или изменения схемы backup.
Завершение идемпотентно добавляет `asset.replaced_unreadable`; при откате
предварительное событие остаётся историей выполненного сохранения.

Предварительные фактические прогоны (2026-12-01; обязательные финальные прогоны
будут после завершения реализации):

- `tools\build_cli.cmd --offline --ci -R Library.` —
  `97% tests passed, 1 tests failed out of 31`, `Total Test time (real) = 59.34 sec`.
  Единственный отказ — `LogContext.JobAndWorkerProgressHaveJobAndLibraryIdentity`,
  причина и требуемое согласование записаны в В-3. Лог `.cache/t041-migration-win.log`.
- После полной пересборки текущих изменений:
  `cmake --build --preset win-cli --target am_unit_tests`, затем
  `build\win-cli\bin\am_unit_tests.exe --gtest_filter=Library.*:StateJournal.* --gtest_output=xml:.cache/t041-migration-unit.xml` —
  `[==========] 19 tests from 2 test suites ran. (15083 ms total)`,
  `[  PASSED  ] 19 tests.` Лог `.cache/t041-migration-target.log`;
  новых предупреждений компилятора не обнаружено.
- `python -I tests/schema/sql_check.py --root .` — `OK: 0 failure(s)`.
- `git diff --check` — код 0, без вывода.

После реализации согласованных В-1…В-3:

- Целевой Windows-прогон `.cache/t041-target-win.cmd`:
  `[==========] 54 tests from 5 test suites ran. (178491 ms total)`;
  `[  PASSED  ] 54 tests.` Лог `.cache/t041-target-win2.log`.
- Отдельно новые проверки legacy verified и подмены доказательств:
  `[==========] 2 tests from 2 test suites ran. (800 ms total)`;
  `[  PASSED  ] 2 tests.` Лог `.cache/t041-legacy-evidence-win.log`.
- `tools\build_cli.cmd --offline --ci -R BackupRestoreProcess`:
  `1/1 Test #820: BackupRestoreProcess ... Passed 29.72 sec`,
  `100% tests passed, 0 tests failed out of 1`; всего 31.78 sec.
  Шесть замен (EOCD/CD/manifest × assets/trash) побайтно сохраняют старую цель;
  каждый новый индекс строго равен своему rebuild оракулом T-035, с mtime.
- WSL: `bash .cache/t041-preflight-linux.sh` (offline, реальные кэши,
  request-local capabilities): `100% tests passed, 0 tests failed out of 20`,
  `Total Test time (real) = 103.99 sec`; фактически 19 PASS и 1 прежний SKIP
  `Backup.UnreadableAssetIsPartialButDamagedPayloadIsCopiedExactly` по пробе
  публикации каталога (В-3 T-038). Все новые проверки, включая процессный kill,
  legacy recovery и BackupRestoreProcess, выполнены. Новых предупреждений GCC
  нет; прежние предупреждения неизменённых строк не исправлялись попутно.
- Замер Windows Debug: ZIP 104857943 байта (100 МиБ Stored payload), полная
  whole-file фиксация 2.70996 с. Это три SHA-прохода цели под AssetLock и проверки
  сохранённых байтов; норматив не назначается. Метрика записана в свойствах
  `CommitProtocol.UnreadableHundredMiBWholeFileChecksAreMeasured`.
- Первый min-прогон: 161 PASS, 1 FAIL (`schema_check`, AttributeError из-за
  доступа песочницы к `.cache/pylib`). Повтор запущен с явным
  `AM_PYTHON_EXTRA_PATH=.cache/pylib` и разрешённым чтением существующего кэша
  согласно AGENTS.md: `100% tests passed, 0 tests failed out of 162`,
  `Total Test time (real) = 80.38 sec`. `check_skips.py --job win-debug-min`:
  `Skip check win-debug-min: 0 skipped; 0 unexpected`.
  Зависимости не скачивались, тест не ослаблялся.

Начальный отказ фикстуры `UnreadableByteReadFailureStillRefusesBeforeWriting`
исправлен заменой неподходящего `on_hash` на существующий `on_open`: это подмена
ошибки открытия ОС, и в повторе проверены код 4/отсутствие публикации.

В-4: Windows `BackupRestoreProcess` с проверками обоих представлений прошёл:
`100% tests passed, 0 tests failed out of 1`, 44.46 с (полный прогон 46.58 с),
лог `.cache/t041-v4-win.log`. API/диагностика:
`PreservedDamageIsInformationAndDiagnosticPathsAreRedacted` — 1 PASS, 8345 мс,
лог `.cache/t041-v4-api-win.log`. Ядро отдаёт только два uint64 в структуре;
JSON содержит count и точную десятичную строку bytes; текст строит CLI.

Первый полный Windows normal на `b88b02e`: 906 случаев, 904 PASS,
1 прежний SKIP (`import_corpus.ch-links`), 1 FAIL (`message_catalog_check`),
`Total Test time (real) = 3658.85 sec`. Пропущены только два новых сообщения
задачи: `am.commit.invalid_operation`, `am.storage.insufficient_space`.
Они добавлены в разрешённый по В-2 en.toml; отдельная реальная проверка:
`message_catalog_check: 509 messages; missing=0`.
Сырые результаты сохранены в `.cache/t041-gates/b88b02e-before-messages/`.
Все функциональные проверки, включая новый BackupRestoreProcess, повреждённые
цели, старые WriterProcess/FaultProcess, golden и сквозные сценарии, прошли.
Обязательные прогоны повторяются на окончательном SHA с полным каталогом.

### Итог по критериям приёмки

1. Реализован подтверждённый `restore-assets --on-conflict replace --yes`
   для `current_unreadable`: план сохраняет размер/SHA всего файла, под AssetLock
   проверяются прежние байты и placement. U-1…U-3 проверяют EOCD, центральный
   каталог и манифест в assets/trash, устаревшую цель и ошибку чтения ОС.
   Новая цель побайтно равна ZIP копии, старый файл сохранён побайтно.
   Обычная замена по ревизии/SHA манифеста сохраняет прежний контракт.
2. Whole-file ветка recovery сравнивает SHA файла без открытия повреждённого
   ZIP. Все точки U-4 и процессные убийства U-5 прошли с исходами по В-1:
   prepared — откат, verified с доказательствами — завершение, опубликованный
   файл узнаётся по SHA. Проверены изменённая база, временный файл и сохранённый
   дубль; legacy verified после миграции восстанавливается прежним путём.
3. `.am/damaged/` сохраняет старую версию через hardlink либо разрешённую
   запасную копию. U-6 проверяет недоступную ссылку, ENOSPC и сверку копии;
   U-7 — запрет whole-file формы для других операций и одновременно двух баз.
   При откате дубль удаляется только при доказанном наличии прежних байтов
   в цели; последняя сохранённая копия не удаляется. Фактический метод и итог
   замены остаются в журнале библиотеки, ZIP history не меняется.
4. State 2 → 3 и nullable `base_file_sha256` описаны в versioning.md.
   M-1 проверяет миграции 1/2 → 3, старые строки с NULL, read-only, откат при
   сбое и равенство свежей/мигрированной схемы. Неизменяемый DDL шага 1 → 2
   закрывает замечание 3 приёмки T-040. `sql_check`, golden_zip,
   golden_regen_check прошли в полных CLI-прогонах. Backup.v1, опубликованная
   схема/golden 1.0, корпус T-034 и сценарии/оракул T-035 не изменены.
5. K-119/K-120 обновлены по этим прогонам. V-1 проверяет необязательные
   count/bytes в обоих выводах verify и диагностике, без имён; обычный вывод
   сохранён. Sync/rebuild/backup сохранённые повреждения не включают.
   Сквозной BackupRestoreProcess проверяет все шесть замен и каждый индекс
   против rebuild неизменённым оракулом T-035, включая SHA, размер и mtime ZIP.
6. Четыре обязательных прогона и проверка пропусков завершены; факты ниже.
   В-1…В-4 согласованы, незакрытых вопросов нет. Внешние зависимости, состав
   min и матрица уровней не изменены; arch_check прошёл без исключений.

### Финальные обязательные прогоны

Проверен один неизменный исходный SHA
`8e502bc5fc92a135980a54d03dd6a0a1edc6c308` (2026-12-01), ветка `codex/T-041`.
Коммиты реализации: `20458c2649a5dad842e27ddda54a834fbb137d2a`,
`b88b02e5942cac0889e2e33e7f46b787a3191f6e`, затем `8e502bc…`.
После прогонов изменены только отчёт, статусы и матрица приёмки; сдача
оформлена отдельным коммитом документации поверх проверенного SHA.

На Windows задан `AM_PYTHON_EXTRA_PATH=.cache/pylib`; на WSL используется
существующий `.cache/t005-pylib-linux`. В обоих окружениях `AM_SMALL_VOLUME`
снят: подключённый том владельца не создавался, не отключался и не изменялся.
Полные CLI-прогоны исключают только метку periodic, как в T-039.

| Прогон | Команда | Фактический итог | Время CTest / вся команда |
|---|---|---|---|
| min | `tools\build_min.cmd --ci` | 162 PASS, 0 SKIP, 0 FAIL | 41.55 / 45.768 с |
| Windows normal | `tools\build_cli.cmd --ci -LE periodic` | 905 PASS, 1 SKIP, 0 FAIL (906 случаев) | 3470.16 / 3485.986 с |
| Windows offline | `tools\build_cli.cmd --offline --ci -LE periodic` | 905 PASS, 1 SKIP, 0 FAIL (906 случаев) | 3626.87 / 3635.840 с |
| WSL drvfs | `env -u AM_SMALL_VOLUME AM_PYTHON_EXTRA_PATH="$PWD/.cache/t005-pylib-linux" bash tools/build_linux.sh cli --offline --ci -LE periodic` | 829 PASS, 73 SKIP, 0 FAIL (902 случая) | 4611.74 / 5321.753 с |

Фактические итоговые строки:

```text
min:     100% tests passed, 0 tests failed out of 162
normal:  100% tests passed, 0 tests failed out of 906
offline: 100% tests passed, 0 tests failed out of 906
WSL:     100% tests passed, 0 tests failed out of 902
```

Все четыре команды завершились с кодом 0. Драйвер сохранял свежие JUnit
каждого прогона, проверял неизменность исходного SHA и CI allowlist.
Логи/JUnit: `.cache/t041-gates/{min,win,offline,linux}.{log,xml}`;
команды, SHA, счётчики и время — `.cache/t041-gates/status.json`.

Проверка `tools/ci/check_skips.py` выполнена для каждого JUnit:

```text
Skip check win-debug-min: 0 skipped; 0 unexpected
Skip check win-cli: 1 skipped; 0 unexpected
Skip check win-cli: 1 skipped; 0 unexpected
Skip check linux-cli: 73 skipped; 0 unexpected
```

На Windows единственный прежний пропуск — `import_corpus.ch-links`
(привилегия создания symlink). На WSL 57 пропусков входят в действующий
CI allowlist. Ещё 16 — согласованные локальные пробы В-3 T-038/T-040:
15 положительных сценариев публикации каталога с фактическим `errno=22`
и один retained-descriptor с фактическим `fstat … follows its name`.
Строгий CI allowlist на drvfs закономерно дал код 1 для этих 16 случаев;
сырая диагностика сохранена в `linux-strict-skips.log`. Повтор той же проверки
с временным локальным перечнем только этих измеренных причин дал код 0,
0 неожиданных пропусков (`linux-local-skips.log`, `local-approved-skips.json`).
Файл `tests/ci_allowed_skips.json` не менялся. Положительные случаи на ext4
и строгий CI check_skips подтверждает управляющий при публикации/приёмке;
локальный drvfs-прогон не выдаётся за этот результат.

Финальный замер производительности whole-file проверки: Stored ZIP
104857943 байта, Windows Debug — 1.67736 с, WSL — 5.34336 с. Это полная
фиксация с тремя SHA-проверками цели под блокировкой и проверками сохранения,
а не норматив на один SHA-проход. Значения взяты из system-out финальных
JUnit (`CommitProtocol.UnreadableHundredMiBWholeFileChecksAreMeasured`).
Числовой норматив не назначался.

## Приёмка (управляющий, 2026-12-02)

Принята. Слияние `codex/T-041` в `main` — `f6289ff` (проверенный код `8e502bc`, сдача `cfc3c66`).

Собственные прогоны управляющего на слитом коде (логи `.cache/acc41/`):

| Прогон | Итог | Время CTest |
|---|---|---|
| `tools\build_min.cmd --ci` | 162 PASS, 0 FAIL | 52.79 с |
| `tools\build_cli.cmd --ci -LE periodic` | 906 из 906, 0 FAIL | 4199.74 с |
| WSL drvfs, `build_linux.sh cli --offline --ci -LE periodic` | 902 из 902, 0 FAIL (пропуски — прежние пробы drvfs) | 3992.35 с |

Проверено по diff:

- U-4 по решению В-1: `prepared` и `after_preserve` — откат, старые байты в цели; `after_verified_journal`, `before_replace` — завершение при доказанных временном файле, базе и сохранённой копии; `after_replace` — по SHA нового файла; `committed`/`indexed` — завершение. `failed` в тесте не допускается ни в одной точке. Испорченный ZIP при восстановлении не разбирается: сравнивается SHA файла целиком.
- Последняя сохранённая копия испорченных байтов удаляется при откате только если цель всё ещё совпадает с базой (`cleanup_preserved`).
- Форма «файл целиком» разрешена только для `restore_backup` с явным `allow_unreadable_restore` и без SHA манифеста/ревизии.
- State 2 → 3: `ALTER TABLE ... ADD COLUMN base_file_sha256`; шаг 1 → 2 — неизменяемый DDL в коде (закрыто замечание 3 приёмки T-040). `StateJournal::open` требует ровно текущую версию; открывается только в режиме записи после миграции.
- V-1: ядро отдаёт два числа, текст строит CLI, без файлов вывод прежний.

Отклонения от раздела «Файлы» (В-2…В-4) разрешены управляющим. Узость раздела — недоработка управляющего при уточнении, а не исполнителя.

Замечания (на будущие задачи, приёмке не мешают):

1. В форме «файл целиком» при цели, изменённой снаружи на стадиях `committed`/`indexed`, `recover` сообщает `rolled_back`, хотя ничего не откатывается (замена уже состоялась, цель не тронута). В прежней форме тот же случай — `failed` с `base_changed`. Название исхода вводит в заблуждение; выровнять при следующей правке протокола.
2. Событие `asset.preserved_unreadable` остаётся в `op_log` и после отката попытки — как история фактически выполненного сохранения. Принято; в GUI показывать вместе с итоговым `asset.replaced_unreadable` или его отсутствием.
3. Замер: полная фиксация «файл целиком» для ZIP 100 МиБ — 1.68 с Windows Debug, 5.34 с WSL drvfs (три SHA-прохода под блокировкой). Норматив не назначен (§14.9.13).

## Публичный CI

Публикация `782e2ab` (main `d82c137`: T-041 и слияние S1), run 46759829209 — все 5 заданий зелёные: win-debug-min, win-cli, linux-min, linux-cli, portability-linux.

- linux-cli (ext4): 902 из 902. Все новые тесты T-041 выполнены, а не пропущены, включая `Backup.UnreadableAssetIsPartialButDamagedPayloadIsCopiedExactly` (на drvfs — SKIP по пробе публикации каталога), `CommitProtocol.Unreadable*` (U-4, убийство процесса, 100 МиБ) и `BackupRestoreProcess`.
- `check_skips.py`: 0 неожиданных пропусков во всех 5 заданиях (linux-cli — 55 разрешённых).
- Предупреждения «разрешённый пропуск больше не наблюдается» (`Sync.FullDetectsEqualSizeAndRestoredMtime`, `ImportScan.RawInvalidNamesArePreservedWhenTheFilesystemRetainsThem`, `import_corpus.ch-links` на win-cli) — тесты выполнились и прошли; перечень пропусков не сужается без отдельного решения.
