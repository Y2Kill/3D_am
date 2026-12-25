# Матрица отказов P0: T-036, T-037

При серверной приёмке исключайте метку `fault` из параллельного прогона
и запускайте её отдельно командой `ctest -L fault -j 1 --output-on-failure`
из каталога сборки. При `-j 16` подготовка `seed` в `FaultProcess.*` может
не успеть за отведённые 30 с. Предел оставлен прежним.

Имена ниже — GTest или CTest. Фактические прогоны, ограничения ОС и результаты
R указаны в отчёте T-036. Ссылка на общий механизм R означает представительную
проверку механизма на настоящем томе; отдельные команды проверяются K/S1–S3.

K — реальное завершение дочернего процесса; S1/S2 — отказ файлового sink до
начала/во время записи; S3 — SQLITE_FULL в настоящем движке SQLite; R — реальный
заполненный том. Подстановка S3 не заменяет R. Отсутствие файлового sink для
операции, которая пишет только SQLite, означает S1/S2 «не применимо»: её записи
проверяются в S3. Закрытие питания и внешние редакторы не входят в P0.

| Операция | K | S1 | S2 | S3 | R |
|---|---|---|---|---|---|
| library init | FaultProcess.init | Не применимо: нет оценки свободного места; создание БД — S3 | SmallVolume.InitConfigurationFull (tmpfs: отказ записи; NTFS: отказ либо валидный успех) | FaultSqlite.InitFullNeverPublishesConfiguration | SmallVolume.InitConfigurationFull, исход записан в init_configuration_outcome |
| create/change репозитория | CommitProtocol.KillEveryCheckpointThreeTimesAndRecover; AssetRepository.KillEveryRepositoryCheckpointThreeTimesWithOpenSnapshot | AssetRepository.ReadOnlyCapabilitiesSizeAndSpaceAreCheckedBeforeCommit | CommitProtocol.SpaceBeforeAndDuringWriteLeavesNoOperation | FaultSqlitePipeline.JournalFullBeforeAndAfterReplacement | SmallVolume.ChangePreflight; SmallVolume.ChangeDuringWrite |
| library add-ready | ImportReady.KillVerifiedAndReplacedForNewAndReplacementRecoverWithIndex; FaultProcess.ready; FaultProcess.ready_replace | FaultSpace.ReadyAndCopyPreflight | FaultSpace.ReadyAndCopyDuringWrite | FaultSqlitePipeline.JournalFullBeforeAndAfterReplacement | Общий потоковый протокол: SmallVolume.ChangeDuringWrite |
| library copy | FaultProcess.copy | FaultSpace.ReadyAndCopyPreflight | FaultSpace.ReadyAndCopyDuringWrite | FaultSqlitePipeline.JournalFullBeforeAndAfterReplacement | Общий потоковый протокол: SmallVolume.ChangeDuringWrite |
| library trash | FaultProcess.lifecycle | Не применимо: перемещение без копии ZIP | Не применимо: ZIP не записывается | FaultSqlitePipeline.JournalFullBeforeAndAfterReplacement | Представитель SQLite: SmallVolume.DatabaseFull |
| library restore | FaultProcess.lifecycle | Не применимо: перемещение без копии ZIP | Не применимо: ZIP не записывается | FaultSqlitePipeline.JournalFullBeforeAndAfterReplacement | Представитель SQLite: SmallVolume.DatabaseFull |
| library purge | FaultProcess.lifecycle | Не применимо: удаление, место на ZIP не расходуется | Не применимо: ZIP не записывается | FaultSqlitePipeline.JournalFullBeforeAndAfterReplacement | Представитель SQLite: SmallVolume.DatabaseFull |
| import run: папка | FaultProcess.import_folder | FaultSpace.ImportInputs | FaultSpace.ImportInputs | FaultSqlitePipeline.ImportJournalFull | SmallVolume.ImportInput |
| import run: ZIP | FaultProcess.import_zip | FaultSpace.ImportInputs | FaultSpace.ImportInputs | FaultSqlitePipeline.ImportJournalFull | Общая запись ассета: SmallVolume.ImportInput |
| import run: вложенный ZIP | FaultProcess.import_nested | FaultSpace.ImportInputs | FaultSpace.ImportInputs | FaultSqlitePipeline.ImportJournalFull | Общая запись ассета: SmallVolume.ImportInput |
| import run: между кандидатами | FaultProcess.import_between | FaultSpace.ImportInputs | FaultSpace.ImportInputs | FaultSqlitePipeline.ImportJournalFull | Общая запись ассета: SmallVolume.ImportInput |
| export полный | FaultProcess.export_full | Export.CancelSpaceAndCorruptTemporaryLeaveNoOutput | FaultSpace.ExportDuringWrite | FaultSqlitePipeline.ExportCheckpointFull | SmallVolume.FullExport |
| export выборочный | FaultProcess.export_files | FaultSpace.SelectiveExportPreflight | FaultSpace.ExportDuringWrite | FaultSqlitePipeline.ExportCheckpointFull | Общий файловый sink: SmallVolume.FullExport |
| library rebuild | FaultProcess.rebuild | Не применимо: только SQLite | Не применимо: только SQLite | FaultSqlitePipeline.IndexTransactionFull | SmallVolume.DatabaseFull |
| library sync | FaultProcess.sync | Не применимо: только SQLite | Не применимо: только SQLite | FaultSqlitePipeline.IndexTransactionFull | Представитель SQLite: SmallVolume.DatabaseFull |
| восстановление при открытии | OpenRecovery.CrashedChangeAtEveryFaultPointOpensWithoutExplicitRecovery; FaultProcess.recovery | Не применимо: готовый ZIP перемещается без упаковки | Не применимо: ZIP не переписывается | FaultSqlitePipeline.RecoveryFull | Представитель SQLite: SmallVolume.DatabaseFull |
| журнал операций | FaultProcess.operation_log | Не применимо: только SQLite | Не применимо: только SQLite | FaultSqlitePipeline.OperationLogFull | Представитель SQLite: SmallVolume.DatabaseFull |
| очередь заданий | WriterProcess.queue (Q-1/Q-2/Q-4/Q-5/Q-6); WriterProcess.imports (Q-3); WriterProcess.owner (Q-7) | Не применимо: очередь пишет SQLite, не файловый sink | Не применимо: очередь пишет SQLite, не файловый sink | FaultSqlite.AllThreeDatabasesRollbackRealSqliteFull; FaultSqlitePipeline.ExportCheckpointFull | Представитель SQLite: SmallVolume.DatabaseFull |
| журнал приложения | FileLog.ErrorSurvivesKilledProcess | Не применимо: нет предварительной оценки места | FileLog.WriteFailureCountsDroppedAndRecoveryReportsItWithoutThrowing | Не применимо: JSON Lines, не SQLite | SmallVolume.ApplicationLogFull |
| экспорт диагностики | FaultProcess.diagnostic | Не применимо: нет предварительной оценки места | FaultSpace.DiagnosticExportDuringWrite | Не применимо: базы читаются, не записываются | SmallVolume.DiagnosticExportFull: tmpfs — ENOSPC; NTFS через папку подключения — с T-054 ожидается insufficient_space (том в папке допускается) |

## Оракул

T-037 дополнительно проверяет сохранение attempt при аварийном восстановлении,
исчерпание max_attempts, неизменность соседних строк jobs, откат всей транзакции
recover_running и отсутствие второго исполнителя. WriterProcess.window ставит
барьер под удерживаемым владельцем до решений о восстановлении; тот же observer
on_database_check на исходном T-036 воспроизвёл успешное открытие второго писателя.
Результаты и границы Windows / WSL drvfs / GitHub ext4 — в отчёте T-037.

О-1…О-6 заданы T-036. Проверяются SHA всех подтверждённых ZIP и пользовательских
данных, отсутствие неподтверждённой публикации, журнал, временные файлы и
равенство снимков индекса после sync/rebuild через index_snapshot из T-035.
Для разрешённого purge после необратимого удаления проверяется отсутствие
ассета; до удаления — прежний ZIP. Для trash/restore меняется только положение,
байты сохраняются. Это прежняя семантика T-019, не изменение репозитория.

О-2 дополнительно закрепляют прежние Trash.ConflictsNeverReplaceEitherFile,
CommitProtocol.RecoveryUsesWholeFileIdentityNotOnlyManifest,
ImportRun.ForeignTrashAndDualLocationsAreConflictsWithoutWrites и
ImportRun.ForeignAssetAtAllocatedIdIsNeverChanged. Их ожидания не изменены.
О-6 и отображение SQLITE_FULL для **всех трёх** БД проверяет
FaultSqlite.AllThreeDatabasesRollbackRealSqliteFull, включая откат незавершённой
транзакции userdata. S3 — настоящая SQLite поверх делегирующего тестового VFS,
а не возврат заранее готового am::Error.

По В-6 О-3 «нет публикации» действует до replace. После replace завершённый ZIP
сохраняется, предупреждение несёт insufficient_space и free_space;
FaultSqlitePipeline.IndexFullAfterConfirmedCommitWarnsAndRemainsRecoverable
проверяет именно SQLITE_FULL, затем отдельный процесс выполняет sync и сравнение
с rebuild. Флаг, не записавшийся из-за места, не заменяет проверку stat в sync.
У незавершённого задания экспорта реальная нехватка места в checkpoint даёт
resource_error по прежнему контракту исполнителя; публикации нет.

Журнал приложения имеет прежний noexcept/best-effort контракт: вместо Result
потерянные записи считаются и после освобождения места сообщаются log.dropped.
О-3 в форме возвращаемого Result к нему неприменимо; подтверждённый префикс
журнала и возобновление проверяются на реальном томе. Убийство диагностики может
оставить неподтверждённый временный файл рядом с внешней целью; он не считается
подтверждёнными данными и не относится к библиотечной .am/.am-tmp (О-5).

Принудительное завершение отличается от возврата Error: RAII-откат в дочернем
процессе не выполняется. Там, где уже принят протокол из трёх повторов на точку,
новые проверки используют три повтора. Результат R без тома — SKIP с причиной,
а не PASS подставленного места. Вторая половина K-117 (незавершённые внешние
сессии и очистка кэша) неприменима в P0.

## State и границы обнаружения

В-3 сохраняет правило T-022: после штатно закрытой сессии нет полного обхода
страниц при открытии. Заголовок и обязательная схема state проверяются всегда,
до writer-изменений. Порча данных при нечистой сессии проверяется только для
чтения до изменения файлов. При чистой сессии повреждение обнаруживается
операцией, читающей эту страницу: FaultState.ClosedCorruptPageIsExplicitAtUseRollsBackAndVerifyFindsIt
подтвердил corrupt_data, откат транзакции, неизменные ZIP и обнаружение обоими
уровнями library verify (quick_check / integrity_check state). Это уточнение
формулировки задачи, не новая полная проверка каждого clean-open.

В-4: незакрытая сессия и пустой/отсутствующий WAL дают подозрение
journal_may_be_lost. Orphan-файлы сохраняются на одно успешное открытие;
обработка строк журнала прежняя. Возможны ложные срабатывания после штатного
checkpoint WAL: они допустимы в пользу сохранения данных. После закрытой
сессии действует обычный orphan_age. Три случая проверяет
FaultState.ClosedUnclosedWalAndNoWalUseDistinctOrphanPolicies.

## Уточнения приёмки на NTFS VHDX

На подключённом владельцем NTFS-томе: 7 PASS, 1 NOT_APPLICABLE, 0 FAIL.
DiagnosticExportFull проверяет unsupported / am.diag.local_only до записи,
отсутствие результата и временных файлов, неизменные ZIP/userdata. Это проверка
явного отказа, а не ENOSPC диагностики: настоящий ENOSPC покрыт tmpfs и S2.

InitConfigurationFull допускает на NTFS insufficient_space с отсутствующим
am-library.toml и пустой .am-tmp либо успех с полной валидной библиотекой.
Маленький TOML может быть резидентным в MFT и не требовать кластеров. Проверяются
все три БД, конфигурация и полный индекс; исход записывается свойством теста.
В текущем прогоне NTFS — succeeded, после fill(0) сообщалось 4096 свободных байт;
внутренний способ хранения файла не измерялся. На tmpfs по-прежнему обязателен
insufficient_space, текущий результат — 8/8 PASS при 0 свободных байт перед TOML.

Драйвер выполняет все сценарии, формирует summary.json и общий код возврата.
Каждый получает отдельный известный каталог внутри тома. Он очищается в finally
и при ошибке/таймауте без XML; ошибка очистки регистрируется и не останавливает
остальные случаи. Защиту удаления чужого каталога и продолжение после отказов
проверяет small_volume_driver. Сам том остаётся подключённым.

**Пробел закрыт в T-054.** Точка подключения тома (`IO_REPARSE_TAG_MOUNT_POINT`
с целью вида `\??\Volume{GUID}\`) классифицируется в `paths` как каталог с признаком
`volume_mount_point`. Цель читается через `FSCTL_GET_REPARSE_POINT`; нечитаемая цель
остаётся junction. Экспорт диагностики допускает такой путь, если подключённый том
локальный (`GetDriveTypeW`); junction по-прежнему отклоняется как `local_only`.
`SmallVolume.DiagnosticExportFull` на NTFS через папку подключения теперь ожидает
`insufficient_space`. На живом томе этот случай не перепроверялся: тестовый том удалён
2026-11-28. Разбор reparse-данных проверяет модульный тест на байтовом образце.

## T-038 — резервная копия и полное восстановление

BackupProcess убивает настоящий дочерний процесс в пяти точках: temporary_created,
zip_block, userdata_step, manifest_written, after_publish; восстановление —
restore_asset. Предыдущая опубликованная копия сравнивается по SHA всех файлов.
После убийства опубликованный каталог либо отсутствует, либо проходит content;
исходные ZIP и логические userdata неизменны. Временные сироты остаются приватными.
E2E удаляет только синтетическую исходную библиотеку после резервирования и
сверяет восстановленный индекс оракулом T-035, userdata логически и полный экспорт.

Предварительная нехватка места и ENOSPC в середине записи внедряются на уровне
запроса. Реальный малый том в T-038 не используется. Обычная отмена удаляет
временный каталог. Строгая уборка сохраняет молодые, неизвестные имена и активные
записи (lease каталога); опубликованные копии не удаляются никогда.

B-6 уточнён решением В-2: отказ открытия снимка означает partial/failed[];
повреждённый payload сохраняется побайтно, с --verify-source получает
source_check=failed и предупреждение, но не делает completeness частичной.
Trial отличает известное повреждение источника от ошибки копии. Новая minor
проверяется частично без предупреждения. SQLite Online Backup API читает WAL
живой базы; восстановление закрытого снимка не интерпретирует лишние sidecar.

Публичный Linux по-прежнему отклоняет запись storage_read_only; тестовый помощник
использует request-local capabilities. Локальный WSL — drvfs, проверка на ext4
остаётся частью существующего linux-cli при публичной приёмке. Выборочное
восстановление — T-039; pause/epoch — T-040;
retention/шифрование/сеть — открытый вопрос 43.

По решению В-3 T-038 назначение дополнительно проверяется пустым каталогом
до копирования. В текущем WSL drvfs измерены EINVAL для renameat2(NOREPLACE)
и EPERM для link каталога; запасной неатомарный путь не вводится. Без SKIP
проверяются target_unsupported с cause publish_unsupported/errno, код 4,
нулевое чтение копируемых данных и отсутствие остатков в источнике/назначении
для backup и restore. Положительные сценарии на этой ФС получают SKIP только
по реальной общей пробе. В CI разрешений для этих пропусков нет; ext4 должен
выполнить сценарии, а check_skips обязан отказать, если они пропущены.

### Повреждённая резервная копия T-113

| Отказ | Проверка | Ожидаемый итог |
|---|---|---|
| Потери нескольких ZIP, ошибка чтения, отключение диска | BackupRestoreAssets.CompleteDamageReportAndDisconnectedDrive | Все локальные потери перечислены. Исчезновение копии, отмена или нехватка памяти прерывают проверку |
| Повреждены посторонний ZIP, TOML и SQLite | ReadsOnlyRequestedInputs, AuditA4004MissingRequiredColumn | Счётчики открытий и хеширования ограничены выбором. Запрошенная база обязательна |
| ZIP и база повреждены одновременно | LossesKeepCollectionSlotsAndRequireSeparateConsents, BackupProcess | Два согласия. С исправной базой место в коллекции сохраняется до возврата ассета |
| Порча между планом и записью, отмена | LateDamageReplansOrAbortsAndCleansUp, gui_restoreLosses, gui_restoreSafety | Новый план сбрасывает согласия. После начала записи нет частично опубликованной библиотеки |

### Выборочное восстановление T-039

| Отказ/решение | Проверка | Инвариант |
|---|---|---|
| Неразрешённый конфликт или нет --yes | BackupRestoreAssets.FullPlanRejectsUnresolvedConflictsBeforeAnyAssetWrite; SkipReplaceAndIndependentCopyRespectConfirmationAndPlacement | До записи полный план; чужие ZIP и userdata не изменяются |
| Цель изменилась после плана | ReplacementRechecksExpectedRevisionAndDigestAfterPlan | Сравнение с ожидаемыми ревизией и SHA манифеста под блокировкой; import_current_changed |
| Нечитаемый EOCD/манифест цели | UnreadableTargetIsAConflictForSkipOrCopyAndCannotBeReplaced | current_unreadable; skip/copy; replace отказывает до записи; замена по SHA файла вне задачи (В-4) |
| Убийство после первого ZIP пачки | BackupRestoreProcess (настоящий процесс) | Готовый ZIP не переписывается при возобновлении; незавершённые ZIP не видны; индекс равен rebuild по T-035 |
| Ошибка слияния, SQLITE_FULL | BackupRestoreUserdata.FailuresIncludingSqliteFullRollbackWholeTransaction | Одна целевая транзакция, полный откат; дочерние строки не теряются |
| Dry-run/конфликт | DryRunAndUnresolvedPlanNeverWriteOrBeginATransactionOnTheTarget | Приватный SQLite-снимок в памяти; authorizer запрещает все записи и BEGIN на реальной цели |
| Известная структурная порча в копии | V3DamageIsSkippedBeforeWriting; FullRestoreRequiresExplicitSkipDamaged | Выборочное восстановление пропускает; полное требует --skip-damaged; повреждение payload сохраняется побайтно |

Copy при явном повторе создаёт новый AssetID. Existing_copies из существующего
индекса — информационная подсказка, без автоматического отказа (В-3).
Решения анализаторов для copy не переносятся, поскольку ключи идентичности
не определены; это правило с кодом 0, не авария (В-2). Коллизия вторичного ключа —
настоящий частичный итог (3). Retention и вопрос 43 не закрываются.

### Эпоха, очередь и расписание T-040

| Отказ/конкуренция | Проверка | Инвариант |
|---|---|---|
| Две замены, trash и purge при открытом источнике | BackupEpoch.RetainedGenerationSurvivesTwoChangesTrashAndPurgeWithoutReopeningItsName | Дескриптор хранит прежние байты; имена повторно не открываются; ложных остатков фиксации нет |
| Фиксация и запись userdata пересекают паузу | ExistingCommitFinishesBeforeEpochAndNewCommitsWaitUntilRelease; UserdataWriterWaitsAndSnapshotExcludesLaterChanges | Предыдущая фиксация завершена; новые писатели ждут; ZIP и userdata относятся к одному срезу |
| Исключение, отмена, ENOSPC, превышение внедрённого предела источников | CancellationAndRaiiReleaseWaitersAndFallbackKeepsThePause; FallbackAndFailuresReleaseWaitingCommitsAndRemoveTheStage | RAII снимает паузу; стадия убрана; fallback сохраняет блокировку на всё копирование и сообщает epoch_unavailable |
| Пауза, отмена и штатная остановка очереди | PauseRestartsWithNewEpochAndCancellationRemovesPrivateStage | Продолжение начинает новую эпоху; отмена не публикует; прежние копии целы |
| Ошибка checkpoint, убийство до/после публикации | CheckpointWriteFailurePreventsPublicationAndReleasesCommitPause; BackupProcess (настоящий процесс) | Без checkpoint нет публикации; повтор проверяет уже опубликованную копию; второй копии и лишней строки backup нет |
| Сбой миграции state 1 → 2 | BackupSchedule.MigrationFailureRollsBackAndKeepsRecoveryPoint | Штатная точка восстановления, откат к v1, прежние данные сохранены; read-only не мигрирует |
| Отключённое назначение, пропущенные сроки, ручной retry | JobsRunChecksAtStartupRecordsMissingDiskAndDoesNotSpin; DueDatesCatchUpOnceAndFailuresWaitForNextInterval; ManualRetryUpdatesTheSameScheduledAttemptAndRepeatedChecksKeepItsTime | Один догоняющий job; ошибка видна в show; нет цикла повторов; успех новой попытки очищает прежнюю ошибку |

Положительная публикация по-прежнему зависит от общей пробы В-3 T-038.
Локальный drvfs не поддерживает атомарную публикацию каталога; тесты паузы,
дескрипторов, SQLite и отказов выполняются независимо. Разрешения SKIP в CI не
расширяются: положительная публикация должна выполняться на ext4 при приёмке.
Расписание работает только внутри jobs run, без фоновой службы и задач ОС.
Retention/вопрос 43 остаётся открытым.

### Замена нечитаемого ассета T-041

| Отказ | Проверка | Инвариант |
|---|---|---|
| EOCD, центральный каталог или манифест цели испорчены | BackupRestoreAssets.UnreadableEocdDirectoryAndManifestAreReplacedAndPreservedInTheirPlacement | ZIP копии неизменён, старые байты сохранены; активное/корзинное расположение сохраняется |
| Другие байты, тот же размер/иной SHA, ремонт, перемещение, удаление после плана | UnreadablePlanRejectsByteRepairMoveAndDeletionRacesBeforePreserving | import_current_changed до сохранения и замены |
| Любая FaultPoint, включая after_preserve | CommitProtocol.UnreadableFaultsRecoverByJournalStateWithoutParsingTheOldZip | По В-1: prepared откатывается; verified с доказанными байтами завершается; после replace — already_committed; повреждённая цель как ZIP не открывается |
| Настоящее завершение дочернего процесса без деструкторов | UnreadableProcessDiesAfterPreserveAndAfterReplace | Prepared: старый файл, дубль удалён; после replace: новый файл и сохранённые старые байты; журнал пуст |
| Ссылки не поддерживаются; ENOSPC при запасной копии; неверные сохранённые байты | UnreadablePreservationCopyVerifiesBytesAndCleansSpaceFailures | Только известные ошибки поддержки разрешают copy; до замены сверяются размер и SHA; при отказе нет partial |
| Сбой миграции 1 → 2 → 3 | Library.StateV3MigrationFailureRollsBackBothSteps | Оба шага откатываются, точка восстановления и прежние строки сохранены |

Сохранённый файл удаляется при откате только пока те же повреждённые байты
остались в цели. Событие сохранения фиксирует фактическое сохранение, а отдельное
идемпотентное событие замены — завершённую операцию; журнал ZIP не переписывается.
Диагностика сообщает только агрегаты и обезличивает путь сохранённого файла.
