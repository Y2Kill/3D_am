# Резервная копия библиотеки (T-038)

`backup.v1` опубликована при приёмке T-038, ADR-0030; единственный источник
структуры — `schemas/backup.v1.schema.json`. T-039 не меняет эту схему.
Формат ZIP-ассета 1.0 не меняется. T-040 добавляет операционную таблицу
backup_schedule: state.sqlite 1 → 2, с точкой восстановления и проверкой
результата миграции; userdata.sqlite остаётся версии 1.

## Согласованный снимок

`library backup` удерживает владельца записи Catalog на всё время операции,
включая штатное восстановление при открытии и публикацию. Другие писатели
получают locked/open_read_only; читатели видят writer_active. Внутри процесса
T-040 приостанавливает новые фиксации, дожидается уже начатых, открывает лёгкие
источники ZIP и копирует userdata через SQLite Backup API под write-reservation.
После снятия паузы фиксации продолжаются параллельно с копированием ZIP.
Ни ZIP, ни центральный каталог в паузе не разбираются. Revision и SHA манифеста
вычисляются позже из удерживаемого дескриптора; индекс и прежнее имя файла
не используются. Размер и file identity проверяются после чтения дескриптора.
Если предел удержания источников превышен или дескрипторов недостаточно,
используется режим T-038 с паузой на всё копирование и информационной
am.backup.epoch_unavailable. RAII снимает паузу при любом исходе.
Начальный предел — `backup_epoch_source_limit_hypothesis = 100000` источников:
это наибольшая проверенная точка M-1 T-040 (SSD/NTFS), не норматив формата.
На системе с меньшим лимитом дескрипторов запасной режим включится раньше.
Длительность паузы и память приведены в nfr_measurement_plan.md; предел можно
пересмотреть после новых измерений, не меняя формат копии.

Состав: точный `am-library.toml`, активные ZIP, по умолчанию ZIP корзины,
`userdata.sqlite`. Внутри копии пути начинаются с `library/`; активный ассет
находится в `assets/<последние два hex AssetID>/<AssetID>.zip`, корзина —
`trash/<AssetID>.zip`. Индекс, state, очередь, блокировки, журналы и временные
файлы не включаются. `--no-trash` исключает корзину и сохраняет этот выбор.
Порядок assets детерминирован: placement, затем AssetID.

ZIP читается побайтно через удерживаемый AssetSnapshot; SHA-256 считается
при копировании, затем закрытый файл перечитывается, сверяются SHA и размер.
SQLite копируется только Online Backup API из живого соединения, включая
зафиксированные страницы WAL. Закрытая копия проверяется integrity_check и
user_version. Копирование живого main/WAL средствами файловой системы запрещено.

По решению В-2 по умолчанию V4 источника не выполняется. `--verify-source`
включает V1–V4 того же удерживаемого снимка. source_check каждого assets[]:

| Значение | Смысл | Код команды |
|---|---|---|
| not_checked | Только проверки открытия снимка и точности копирования | 0 |
| passed | Проверяемые уровни и потоки пройдены полностью | 0 |
| partial | Новая minor или неполная проверяемость; source_check_code указан | 0 |
| failed | Известное повреждение источника; source_check_code указан | 3 |

Повреждённый payload сохраняется **побайтно**, чтобы не потерять целые потоки.
Он даёт предупреждение am.backup.source_damaged, но completeness остаётся
complete. Если снимок невозможно открыть или ZIP невозможно прочитать,
ассет не копируется, появляется failed[] с кодом, completeness=partial и
reason=unreadable_assets, код 3. Ошибки конфигурации/userdata, записи назначения,
нехватка памяти или отмена прерывают операцию без публикации.

## Публикация и уборка

Назначение — существующий локальный каталог, вне библиотеки в обе стороны.
Последний компонент не ссылка; сравнение канонических путей учитывает родителей.
UNC и удалённое назначение запрещены. До создания файлов проверяются сумма
размеров ZIP/конфига/страниц userdata, доступное место и предел файла ФС.

До открытия writer-баз и копирования выполняется настоящая проба публикации:
приватный пустой каталог на целевой ФС переименовывается без замены, затем
сразу удаляется вместе с обёрткой. Для восстановления проба выполняется рядом
с целью ещё до content-прохода. Если примитива нет — am.backup.target_unsupported,
cause=am.storage.publish_unsupported с errno, код 4. На POSIX для каталогов
нет ни обычного rename, ни схемы «проверить и переименовать»; файловый link
fallback не меняется. Поздний отказ также убирает приватный временный каталог.
Продуктовый отказ Linux storage_read_only сохраняет приоритет, когда запись
библиотеки запрещена. WSL drvfs не поддерживается как цель копии и восстановления
(измерено renameat2 → EINVAL; link каталога → EPERM).

Положительные тесты пропускаются только по unsupported этой же пробы, с errno
в причине. Тесты раннего отказа и неизменности выполняются без SKIP. Эти пропуски
не разрешены в CI: tests/ci_allowed_skips.json не расширяется; на ext4 обычного
linux-cli положительные сценарии должны выполниться, иначе check_skips завершится
ошибкой. Это локальное исключение для критерия 3 по решению В-3 T-038.

Запись идёт в `.am-backup-<UUID>.partial`. Манифест пишется последним; перед
публикацией выполняется content. Один publish_no_replace переименовывает каталог
в `am-backup-<LibraryID>-YYYYMMDDTHHMMSSZ`, при коллизиях — `-2`…`-99`.
Существующие записи никогда не заменяются. После публикации поздняя отмена
не отменяет результат. До публикации штатный отказ удаляет временный каталог;
убийство оставляет приватную сироту. Предыдущие копии не меняются.

Уборка касается только каталогов со строгим именем `.am-backup-<UUID>.partial`,
без ссылок/reparse внутри, старше 24 часов (hypothesis). Активную запись защищает
удерживаемый дескриптор каталога (Windows) или flock каталога (Linux), без
служебного файла в копии. Перед публикацией возраст обновляется, lease снимается.
Молодые, неизвестные имена и опубликованные копии не удаляются. Retention нет;
вопрос 43, шифрование, инкременты, сеть и extended остаются открытыми.

Операция добавляет одну строку code=backup в op_log: LibraryID, число ассетов,
полнота и итог. Назначение присутствует только в detail_json. Служебные метки
сессии и штатное восстановление — обычное поведение Catalog при открытии.

## Проверка недоверенной копии

Лимит манифеста 64 MiB (hypothesis). Схема закрыта, дубликаты ключей/AssetID,
неверные пути/размещения/UUID, абсолютные пути, выходы через .., ссылки и reparse
отклоняются до открытия перечисленных данных. Размеры — точные канонические
строки uint64; revision — точное целое uint64; промежуточного double нет.

| Уровень | Накопительные проверки |
|---|---|
| copied | Схема, наличие и размеры всех перечисленных файлов; лишние файлы — предупреждение |
| structure | V1 ZIP и читаемый manifest.json с прежними ID/revision; userdata integrity_check/user_version/структура; TOML и LibraryID |
| content (по умолчанию) | SHA-256 всех перечисленных файлов |
| trial | Content, восстановление доступной части в явно заданный пустой/отсутствующий work, полный verify, удаление временной библиотеки |

Лишние файлы никогда не восстанавливаются. В частности, SQLite снимка открывается
immutable: неперечисленные WAL/journal не интерпретируются. Копия остаётся только
для чтения. Trial сообщает source_check=failed как известное повреждение
источника (код 3), а неожиданный провал — как ошибку проверки (1).
Пройденная partial даёт 3; невозможность чтения — 4. mode=extended пока unsupported.

## Полное восстановление

Content выполняется до записи. Partial допускается только с --allow-partial;
невосстановленные ассеты перечислены в результате. Новая библиотека сохраняет
LibraryID и точные байты TOML. Назначение отсутствует или пусто, слияния нет.
В `.am-restore-<UUID>` того же родителя создаётся новая библиотека; каждый ZIP
принимается отдельной операцией AssetRepository::restore_backup с проверкой
V1–V3, обоих SHA, ID, revision и размера. Обычный add-ready не ослабляется.
Корзина размещается штатной операцией репозитория; байты ZIP не меняются.
Userdata восстанавливается SQLite API после закрытия соединений; state создаётся
заново, индекс полностью rebuild, rebuild_required=false. Затем каталог
публикуется единственным publish_no_replace. Непустая цель не заменяется.

Продуктовая политика Linux storage_read_only неизменна; тесты записи используют
request-local capabilities, без флагов продукта, mount и изменения классификатора.

## Выборочное восстановление (T-039)

`restore-assets` и `restore-userdata` работают с существующей библиотекой под
владельцем записи. Перед планом проверяется вся копия на уровне content.
План содержит все действия и конфликты; неразрешённый конфликт не даёт записи.
`--dry-run` возвращает этот план без применения. Другая LibraryID требует
`--allow-other-library`. В реестре обе команды modify/dangerous.

Ассеты классифицируются по AssetID и обоим SHA (ZIP и manifest.json): absent,
identical, conflict. Для конфликта показаны обе ревизии, SHA манифеста, размер,
расположение и target_newer. По умолчанию решение требуется; skip сохраняет
цель, replace требует --yes, copy создаёт независимый ассет ревизии 1 с новым
AssetID по контракту T-021. Замена выполняется в репозитории с повторной проверкой
ожидаемых ревизии, SHA манифеста и расположения. Для replace сохраняется текущее
расположение цели; для absent — расположение из копии. Перед replace рекомендуется
сделать backup: прежний ZIP при подтверждённой замене читаемой цели не сохраняется.

Каждый ZIP фиксируется отдельно через AssetRepository; пачка не атомарна.
Результат и restore_backup в op_log показывают действия и их итоги. Повтор absent
или replace распознаёт уже восстановленный ZIP как identical; каждый явный повтор
copy создаёт новую независимую копию (В-3). Индексный manifest_json уже содержит
происхождение T-021; existing_copies показывает найденные копии и сопровождается
информационной am.backup.copy_exists. Схема индекса не меняется.
Источник должен проходить V1–V3;
не прошедшие ассеты пропускаются с asset_damaged. Известное повреждение только
payload не препятствует побайтному восстановлению и явно предупреждается.

An unreadable target is a conflict marked `current_unreadable`; revision and
manifest SHA are null. If the OS can read its bytes, the plan supplies whole-file
size/SHA and offers `replace`, `skip`, and `copy`. `replace --yes` rechecks size,
mtime and whole-file SHA under AssetLock, without opening the damaged ZIP.
The target stays in its current assets/trash location. Its damaged bytes are
preserved in `.am/damaged/<AssetID>.<OpID>.zip`: a hardlink is attempted first;
only an explicit unsupported-link error permits a flushed, verified copy.
The plan's `preserve` is the expected method; the result reports the actual method.
If OS byte reads fail, replacement still refuses with `am.backup.current_unreadable`
and exit 4 before writing an asset. Readable-manifest replacements retain their
existing revision/manifest-SHA checks and do not preserve the previous ZIP.

The replacement is the backup ZIP byte for byte, with the backup revision even
when it is lower. ZIP history is unchanged. The local operation log records
`asset.preserved_unreadable` before verified publication and idempotent
`asset.replaced_unreadable` on completion, including old whole-file evidence,
new revision, preservation method and relative path. The preliminary record
retains the method across a process failure without changing the state schema.
The result includes `result: replaced`, `replaced_unreadable: true`, and `preserved`.

Recovery rolls back prepared attempts. Verified attempts complete only with
matching temporary/new-file evidence and whole-file base; an already replaced
target is recognized by its new SHA. Rollback removes a preserved duplicate only
while the old bytes still exist at the target. Preserved files are excluded from
indexing and backup. Verification and diagnostics report aggregate count/bytes;
diagnostics redact preserved filenames. The owner removes these files manually
after inspection; there is no automatic retention or cleanup command.

Полное restore-backup предварительно проверяет V1–V3 всех ассетов до создания
временной библиотеки. При повреждении — отказ со списком и без цели. Явный
--skip-damaged разрешает восстановить остальные, возвращает список пропусков
и код 3. Trial использует внутренний путь уже проверенной копии: повторного
content-прохода при восстановлении нет; каждый перечисленный файл хешируется
ровно один раз на стороне копии. Перечитывание новой библиотеки сохраняется.

Userdata сливается по первичным ключам без удаления строк, существующих только
в цели. Версии схем должны совпадать. По умолчанию выбираются все таблицы;
--table ограничивает их, недостающие родители добавляются в план автоматически.
Absent вставляется; identical не меняется; conflict требует keep или backup.
Backup требует --yes и обновляет только неключевые столбцы посредством UPDATE.
INSERT OR REPLACE и DELETE+INSERT запрещены из-за ON DELETE CASCADE.
Вторичная UNIQUE-коллизия даёт key_collision и код 3. Всё слияние выполняется
одной транзакцией; foreign_key_check перед COMMIT обязателен, отказ откатывает
всю транзакцию. В op_log добавляется одна строка restore_userdata.

--with-userdata ограничивает строки фактически восстановленными или identical
ассетами. Связи переносятся только при наличии обоих концов в цели. Для copy
collection_items получает новый AssetID; relations и решения анализаторов
не переносятся на независимую копию. Решения показаны как not_transferred с
причиной copy_identity и информационной диагностикой с числом строк; это не
ошибка и само по себе не меняет код 0 (решение В-2 T-039).

Посторонние файлы в assets/trash пропускаются с предупреждением foreign_file;
если все ассеты скопированы, предупреждение не меняет успешный код backup.
Retention и вопрос 43 этим не закрываются.

## Задание и расписание (T-040)

`library.backup` исполняется внутри существующего владельца jobs run и использует
его репозиторий. Параметры: to, include_trash, verify_source, scheduled. Диск
назначения запрашивается через ResourceRequest. Пауза/остановка удаляет приватную
стадию; продолжение начинает новую эпоху. Отмена завершает задание как cancelled.

До атомарной публикации сохраняется result_json с единственным ключом checkpoint:
kind=backup.publish, phase=prepared, имя цели, SHA/размер манифеста и результат.
Сразу после публикации phase становится published. Предварительная запись
закрывает окно сбоя между публикацией и подтверждением. Повтор проверяет манифест
и content уже опубликованной копии, возвращает прежний результат без второй
публикации. Финальный результат заменяет checkpoint. При повторе до публикации
убирается только собственная стадия `.am-backup-<JobID>.partial` под проверенной
directory lease; прочие сироты сохраняют возрастное правило T-038.

Расписание — одна строка state.backup_schedule, не часть подтверждённых данных
копии. Jobs run проверяет срок при запуске и после каждого завершённого задания,
ставит один scheduled job, не накапливает пропущенные интервалы и не дублирует
незавершённый. Ошибка назначения записывается в show; следующий срок отсчитывается
также от неуспешной попытки, чтобы не было цикла.
Ручной retry того же scheduled job учитывается по номеру попытки: время начала
обновляется, новый успех очищает прежний код ошибки. Повторный опрос уже
учтённого завершения не сдвигает время успеха или ошибки.
Поле `last_success` хранит время последней полной копии без ошибок источника.
Публикация с пропусками (`partial`) сохраняет прежний `last_success` и обновляет
`last_failure` и `last_error` с кодом `am.backup.partial`. Для полной копии
с `source_check=failed` действует то же правило с кодом `am.backup.source_damaged`.
В обоих случаях само задание сохраняет состояние `succeeded` и код команды 3.

В `backup-schedule show` поле `last_completeness` принимает значение `complete`
или `partial` из результата последнего задания. В `last_outcome` выводится
состояние задания, с уточнениями `partial` для пропусков и `source_damaged`
для полной копии с ошибкой источника. Если данных нет, соответствующее поле
равно `null`. Для прежних результатов без полноты успех определяется по
`succeeded` и нулевому коду команды (при отсутствии кода — по состоянию).

Восстановленная библиотека получает новую state текущей версии
(реестр [versioning.md](versioning.md)) без расписания. Фоновой службы, задач ОС
и retention программа не создаёт. В op_log.backup записываются job_id, scheduled
и длительность паузы. Путь назначения остаётся только в detail. После подтверждения
публикации при повторе `epoch.pause_complete=true`. Если сбой прервал сохранение
итогового замера, в результате и новой записи журнала `epoch.pause_ns=null`.
