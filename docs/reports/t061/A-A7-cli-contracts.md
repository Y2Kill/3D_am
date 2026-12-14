# T-061 · Сеанс A · A7. Контракты CLI и документов

14 декабря 2026 года. Ветка `codex/T-061`, база и HEAD `76e65da75d44dc466b608e3ce5f69c2931f2909f`. Строки в реестре относятся к этой базе. Сеанс продолжен в новом чате после A1–A6 и инструментального прохода.

**14 дефектов** (1 critical, 3 high, 5 medium, 5 low). При ротации журнала диагностический ZIP содержит JSON, который отклоняет схема его заявленной версии. В выборочном режиме проверка отсутствующего FileID может закончиться кодом 0 и сводкой full. При частичном отказе add-ready верхний message_id может называть успешно принятый файл. При невозможности записать окончательный JSON в stdout команда inspect возвращает 0.

## Вопросы

### Сверка

Для A7 уточнений постановки не потребовалось. Связанные файлы удалось проверить по базовому коммиту, дополнительные наблюдения и отчёт помещены в кэш. Решения по изменениям контрактов передаются управляющему.

## Что сверено

| Поверхность | Проверка |
|---|---|
| CLI | Регистрация команд и опций, обработчики, render, print_text, вывод ошибок и коды выхода в `src/application/cli/main.cpp`; результаты фасадов в `include/am/application` и `src/application/common`. Получена встроенная справка всех 72 узлов, включая корень, группы и диагностические команды. Для указанных ниже примеров записаны отдельные stdout, stderr и returncode. [Справка](A7-help.txt) · [Команды](A7-probes.log) |
| Руководство и спецификации | Сопоставлены разделы `docs/user/cli.md` с регистрацией команд; `container_manifest_v1.md` и `versioning.md` — с распознаванием, V1–V4, схемами и DDL; `archive_host.md` — с archive_engine в версии CLI; `export.md` — с таблицей категорий и параметрами; `backup.md` и `fs_support.md` — с режимами проверки, ограничениями записи и наблюдаемыми результатами в NTFS/WSL. Минимальный манифест §13 упакован отдельно: 1.0 принят, 1.1 возвращает 3, 2.0 — am.repo.unsupported_version. [Протокол](A7-check-formats.log) |
| JSON и версии | 17 поставляемых JSON Schema проверены метасхемой Draft 2020-12. Отдельно проверены реальные manifest 1.0, план v6, анализ, lookup JSONL, dedup JSONL, relations, backup, журнал и diagnostics. Штатный schema_check покрывает ранее выпущенные планы v1–v5 и корпуса expected/import-case. Для диагностики проверены обычный документ и контроль со значением cloud_placeholder, затем тот же контроль со значением из ветви ротации. [Сценарий](A7-validate.py) · [Результаты](A7-validate.log) |
| Границы ошибок | Проверены коды 0/1/2/3/4, каналы вывода, обязательные и отсутствующие поля, идентификаторы и локализация ошибок. Подтверждены отказ purge без подтверждения (2, am.cli.purge_confirmation_required) и форма успешного нового minor при inspect (3, V2 not_applicable_newer_minor). Сравнение результатов с ранее известными замечаниями относится к сеансу C. |

## Реестр

### A7-001. Диагностический архив после ротации не проходит собственную схему v1

```yaml
id: A7-001
class: defect
severity: critical
confidence: high
category: contract
location: {file: "src/application/common/diagnostics.cpp", symbol: "export_diagnostics", lines: "530-561"}
violated: "docs/user/cli.md:823–827 обещает reason=disappeared. schemas/diagnostics.v1.schema.json:99–116 разрешает только cloud_placeholder."
expected: "Архив после обычной ротации журнала проходит проверку схемой версии, записанной в diagnostics.json."
actual: "Экспорт публикует version=1 и unavailable[i].reason=disappeared. Строгий читатель отклоняет документ."
evidence: "В WSL запущен штатный am diag export с двумя синтетическими журналами. После открытия первого второй переименован. Экспорт вернул 0. Валидатор прочитал diagnostics.json прямо из опубликованного diag.zip и отклонил $.unavailable[0].reason: 'disappeared' is not one of ['cloud_placeholder']. Строки 537–560 регистрируют причину, 616–643 записывают и публикуют её. Отдельный тест Windows tests/unit/test_logging_services.cpp:517–557 подтвердил также исчезновение непосредственно перед чтением."
reproduction: "Из корня проекта в WSL: python3 -IB .cache/t061/A7-rotation.py. В A7-rotation.log записаны путь к ZIP, код CLI, stdout, stderr и результат независимой проверки."
impact: "Потребитель диагностики может потерять доступ к остальным успешно собранным данным. Critical по критерию нарушения опубликованного машинного формата T-061."
fix_direction: "Согласовать представление исчезновения с политикой версий и валидировать именно опубликованные метаданные при обоих исходах ротации."
```

### A7-002. Выборочная проверка сообщает full для отсутствующего FileID

```yaml
id: A7-002
class: defect
severity: high
confidence: high
category: contract
location: {file: "src/storage/repository/repository.cpp", symbol: "check_container", lines: "385-419"}
violated: "docs/user/cli.md:413–423 — selective проверяет запрошенные текущие FileID, непройденные проверки дают частичный результат."
expected: "Каждый запрошенный ID получает исход. Пользователь видит, какой ID отсутствует."
actual: "На минимальном манифесте без файлов код 0, container_verification=full, v4=[]. На ассете с одним файлом тот же исход при выборе существующего ID вместе с отсутствующим."
evidence: "main.cpp:1463–1472 проверяет только непустой список. check_container строит selected, обходит зарегистрированные потоки и проверяет только пересечение. При вычислении full необработанные запросы не учитываются. Две строки selective в A7-check-formats.log."
reproduction: "Взять minimal.zip, созданный из §13 спецификации. am asset verify minimal.zip --level selective --file eeeeeeee-eeee-4eee-8eee-eeeeeeeeeeee --json."
impact: "Автоматизация получает подтверждение полной проверки, хотя ни один байт запрошенного файла не проверялся."
fix_direction: "Сопоставить весь список с текущими FileID до расчёта успешного результата. Покрыть пустое и смешанное пересечения."
```

### A7-003. Общая ошибка партии указывает на успешно импортированный ZIP

```yaml
id: A7-003
class: defect
severity: high
confidence: high
category: contract
location: {file: "src/application/cli/main.cpp", symbol: "render", lines: "478-490"}
violated: "docs/user/cli.md:343–369 различает предупреждение при newer minor и отказ not_own. Верхний error описывает ошибку операции (строки 455–459)."
expected: "Корневая ошибка соответствует отказу хотя бы одного входа."
actual: "Первый ZIP имеет status=imported, error=null. Второй имеет status=failed, error.message_id=am.repo.not_own_format. На верхнем уровне возвращён am.repo.import_newer_minor, код процесса 4."
evidence: "library_service.cpp:491–529 добавляет диагностику по порядку источников. render берёт diagnostics.front() без проверки серьёзности. Обе строки результата и верхний error находятся в A7-mixed.json."
reproduction: "На свежей библиотеке выполнить am library add-ready lib minor.zip ordinary.zip --json. Первый архив — минимальный собственный 1.1 из A7-check-formats.py, второй содержит только example.txt."
impact: "Интеграция по корневому message_id предлагает исправить совместимый ассет и скрывает действительную причину отказа."
fix_direction: "Выбирать диагностику отказавшей операции и сохранять предупреждения отдельно с привязкой к источнику."
```

### A7-004. Неудачная запись результата в stdout возвращает успех

```yaml
id: A7-004
class: defect
severity: high
confidence: high
category: contract
location: {file: "src/application/cli/main.cpp", symbol: "render / main", lines: "475-495"}
violated: "docs/user/cli.md:441, 472–480 — результат в stdout, I/O failure имеет код 4."
expected: "При невозможности передать обязательный JSON команда сообщает об ошибке записи."
actual: "WSL: один и тот же inspect вернул 0 при сохранении 555 байтов и при перенаправлении в /dev/full, где запись невозможна."
evidence: "render выставляет статус проверки перед оператором вывода, main:1537–1538 возвращает code без проверки финального flush. Обе ветви запуска — A7-stdout.log."
reproduction: "В WSL выполнить build/linux-cli/bin/am asset inspect tests/fixtures/golden/pos-minimal/asset.zip --json > /dev/full и прочитать $?. Контроль — обычный файл в .cache/t061/."
impact: "Скрипт может принять пустой или неполный файл за успешно сохранённый отчёт."
fix_direction: "Учитывать ошибки буферизованной записи и последнего сброса stdout при завершении CLI."
```

### A7-005. Чужой ZIP получает format_support=supported

```yaml
id: A7-005
class: defect
severity: medium
confidence: high
category: contract
location: {file: "include/am/storage/repository/repository.hpp", symbol: "VerificationReport::format_support", lines: "29-34"}
violated: "docs/specifications/versioning.md:35–47 исключает распознавание ZIP без своего FormatID."
expected: "Ранний отказ V1 сохраняет информацию, что поддержка формата ещё не установлена."
actual: "И обычный ZIP с example.txt, и текстовый файл дали v1=failed, format_support=supported, exit 1."
evidence: "verify_container, repository.cpp:425–435, создаёт отчёт со значением по умолчанию при ошибке ZIP или чтения manifest. verification_json:186–191 выводит его безусловно. A7-check-formats.log содержит оба полных ответа."
reproduction: "am asset verify ordinary.zip --json, затем am asset verify part.txt --json."
impact: "Два поля одного отчёта дают потребителю разные основания для распознавания файла."
fix_direction: "Различить неподдерживаемый, нераспознанный и ещё не проверенный формат в контракте отчёта."
```

### A7-006. Отказ до извлечения меняет структуру ответа extract

```yaml
id: A7-006
class: defect
severity: medium
confidence: high
category: contract
location: {file: "src/application/common/asset_service.cpp", symbol: "extract_asset", lines: "354-380"}
violated: "docs/user/cli.md:448–454 — extract включает verification и списки extracted/failed."
expected: "При остановке до первого файла потребитель может прочитать вложенный отчёт и пустые списки либо документированную отдельную форму ответа."
actual: "Код 1. Поля v1/v2/v3 находятся в корне. Ключи verification, extracted, failed отсутствуют. Целевой каталог не появился."
evidence: "На неуспешном V3 строка 361 возвращает outcome(report,false) до построения обычного объекта. main.cpp:486–490 добавляет command и меняет error на объект диагностики. Фактический документ — A7-extract.json."
reproduction: "am asset extract tests/fixtures/golden/neg-v3-asset_times/asset.zip -d .cache/t061/A7-preflight-target --json."
impact: "Инструмент, разбирающий опубликованную форму ответа на ошибке, не находит причин в verification."
fix_direction: "Согласовать и проверить обе формы ответа, сохранив видимость причин отказа до записи."
```

### A7-007. Текстовый import run скрывает результат постановки

```yaml
id: A7-007
class: defect
severity: medium
confidence: high
category: contract
location: {file: "src/application/cli/main.cpp", symbol: "print_text", lines: "351-404"}
violated: "docs/user/cli.md:439–443 относит результат в stdout. docs/architecture/import_pipeline.md:157–173 описывает результаты родителя и кандидатов."
expected: "В обычном режиме пользователь получает итог и идентификатор поставленного задания."
actual: "import run --enqueue-only вернул 0 при пустых stdout и stderr. Повтор с --json показал job_id родителя и already_queued у кандидата. Ещё один затронутый путь — успешный dedup review save с пустым stdout, тогда как list читает сохранённую запись."
evidence: "import_service.cpp:214–223 формирует summary. main.cpp:1080–1087 передаёт её в render и print_text. Ветка для scan не принимает run, а резервная ветка перебирает поля ассета. Такая же потеря результата наблюдается для review через match_service.cpp:171–180. См. A7-probes.log."
reproduction: "Выполнить import scan part.txt --plan plan.json, затем import run --plan plan.json --library lib --enqueue-only на новой библиотеке. Сверить с jobs list lib --json."
impact: "Пользователь не получает ID для jobs show и не видит, какие кандидаты поставлены или отложены."
fix_direction: "Выводить сводку по типу команды и проверить непустой результат в текстовом режиме."
```

### A7-008. Предварительный разбор --version перехватывает значения и глобальные опции

```yaml
id: A7-008
class: defect
severity: medium
confidence: high
category: contract
location: {file: "src/application/cli/main.cpp", symbol: "main", lines: "412-425"}
violated: "docs/user/cli.md:12,64,376 и docs/architecture/logging.md (раздел «Файлы и включение») описывают версию, произвольный заголовок и глобальный журнал."
expected: "Значение после -- и заголовок доходят до соответствующей команды. Глобальные настройки применяются к запросу версии."
actual: "asset inspect --json -- --version над существующим ZIP дал 2 без диагностики. Тот же ZIP как ./--version дал 0. --title --version дал 2, --title=--version дал 0. С --log-dir версия также даёт 2; AM_LOG_DIR для --version не создаёт журнал, в отличие от команды version."
evidence: "Сканирование всех argv с any_of происходит до CLI11 и LogLifetime. Любой другой токен, кроме --version и --json, приводит к прямому return 2. Сравнения — A7-probes.log и A7-validate.log."
reproduction: "В каталоге version-arg из сценария выполнить две формы inspect. Сравнить am --log-dir version-logs --version --json и am --version --json."
impact: "Корректные пользовательские данные и глобальная опция меняют исход команды. Ошибка не содержит обычной диагностики CLI11."
fix_direction: "Разбирать топовую опцию в общей грамматике CLI с учётом границы -- и значений параметров."
```

### A7-009. Справка обещает один объект для потокового JSONL

```yaml
id: A7-009
class: defect
severity: low
confidence: high
category: docs
location: {file: "src/application/cli/main.cpp", symbol: "presentation", lines: "495-498"}
violated: "docs/user/cli.md:908–911, 952–956, 976–979, 1036–1044 описывает потоки записей."
expected: "--help сообщает правильную единицу чтения stdout для данной команды."
actual: "lookup --help: Print one UTF-8 JSON object. Реальный lookup по файлу выводит несколько завершённых документов. relations list на пустой библиотеке может вообще не выдать записей."
evidence: "Общая регистрация --json через presentation(lookup) на строке 620 (см. также 635–638, вывод каждой строки). A7-help.txt и A7-probes.log позволяют сравнить справку и поток."
reproduction: "am lookup --help; am lookup lib part.txt --json. Разбирать stdout построчно."
impact: "Потребитель, следующий встроенной справке, получает ошибку extra data при разборе всего потока."
fix_direction: "Задать справку --json с учётом JSON или JSON Lines каждой команды."
```

### A7-010. Для одного major матрица устанавливает два разных признака recognize

```yaml
id: A7-010
class: defect
severity: low
confidence: high
category: docs
location: {file: "docs/specifications/versioning.md", symbol: "Матрица возможностей формата ZIP", lines: "35-47"}
violated: "versioning.md:41 и 46. Для ≥2.0 указан recognize=да по FormatID, для major ≠ 1 указан recognize=нет."
expected: "Для известного FormatID и major=2 потребитель однозначно различает распознавание и возможность чтения."
actual: "Обе строки применимы к одному контейнеру, хотя их значения recognize противоположны."
evidence: "Минимальный документ §13 с единственной правкой major=2. В reader.cpp:427 проба возвращает own_unsupported_version, в repository.cpp:124–131 classify возвращает am.repo.unsupported_version; A7-check-formats.log фиксирует этот ID и exit 4. Обычный ZIP без манифеста имеет другой исход."
reproduction: "Сопоставить две строки матрицы с тестовым future.zip и его ответом asset inspect --json."
impact: "Внешние читатели могут по-разному отличать свой будущий формат от постороннего ZIP."
fix_direction: "Уточнить условия строк с сохранением принятого управляющим смысла recognize."
```

### A7-011. Руководство и реестр называют устаревшую схему БД и несуществующий столбец

```yaml
id: A7-011
class: defect
severity: low
confidence: high
category: docs
location: {file: "docs/user/cli.md", symbol: "Recovery and library verification / Backup jobs and schedules", lines: "186-189,638-643"}
violated: "docs/specifications/versioning.md:18–19 и schemas/sql/{index,state}.sql устанавливают версии локальных БД и способ их чтения."
expected: "Руководство описывает активные схемы и указывает действительные имена колонок."
actual: "Руководство описывает замену индекса версией 2 и хранение расписания только в state schema 2. На свежей библиотеке обе БД v3, расписание set/show работает. Реестр указывает assets.format_version; в таблице используются format_major и format_minor."
evidence: "schemas/sql/index.sql:12,31–32, state.sql:5,104. library_service.cpp:273–291 выводит PRAGMA user_version. A7-probes.log содержит PRAGMA table_info(assets); A7-check-formats.log содержит успешные set/show для этой библиотеки."
reproduction: "am library init lib; am library info lib --json; создать соседний backup-output, выполнить library backup-schedule set lib --to backup-output --every 1h, затем show."
impact: "SQL-запрос по документированному имени не выполняется; оператор может принять актуальную БД за несовместимую."
fix_direction: "Сверить описание текущей версии, истории миграции и имён полей с поставляемым DDL."
```

### A7-012. Руководство объявляет уже доступные команды будущими

```yaml
id: A7-012
class: defect
severity: low
confidence: high
category: docs
location: {file: "docs/user/cli.md", symbol: "Library operation log / Import a ready asset", lines: "275-280,355-360"}
violated: "docs/user/cli.md:88–100,282–310,617–622,820–827 документирует команды jobs, copy и diag export."
expected: "Описание доступности команд совпадает во всех разделах одного руководства."
actual: "Текст утверждает отсутствие executor/jobs CLI, планируемый diagnostic export и независимые копии. Все три группы доступны в проверенной сборке."
evidence: "Регистрация main.cpp:531–573,1175–1188,1419–1423; штатные cli_jobs, cli_library_copy, cli_logging_export; рабочая очередь в A7-probes.log. A7-validate.py проверяет также реальный diagnostics.json из успешно созданного ZIP."
reproduction: "Сопоставить процитированные разделы с am jobs --help, am library copy --help и am diag export --help."
impact: "Читатель может отказаться от уже доступной операции или искать её в следующем релизе."
fix_direction: "Убрать устаревшие указания о вехах и дать переходы к действующим командам."
```

### A7-013. Метаданные схемы 1.0 называют опубликованный артефакт кандидатом

```yaml
id: A7-013
class: defect
severity: low
confidence: high
category: docs
location: {file: "schemas/manifest-1.0.schema.json", symbol: "description", lines: "3-5"}
violated: "ADR-0039 и docs/specifications/container_manifest_v1.md:3–11 фиксируют публикацию схемы с тем же $id 14.11.2026 и неизменность артефакта."
expected: "Пользователь схемы может однозначно установить статус релиза."
actual: "В description содержится 'Not a published schema'. В конце пояснения формата (§14, строки 477–481) завершённые условия всё ещё перечислены как предстоящие."
evidence: "Сверены точный $id, запись 2 в versioning.md:16 и заголовок контейнерной спецификации. Минимальный пример из §13 прошёл verify, тесты schema_check и golden_zip запущены по этой базе. Расхождение относится к аннотации и тексту."
reproduction: "Прочитать description в поставляемой схеме и разделы «Статус» и 14 в container_manifest_v1.md."
impact: "Генератор справки из схемы публикует неверный статус версии 1.0."
fix_direction: "Добавить явное пояснение к неизменяемой схеме в реестре релизов и актуализировать статус в сопроводительном тексте."
```

### A7-014. Для отказа замены по устаревшему индексу указан другой message_id

```yaml
id: A7-014
class: defect
severity: medium
confidence: high
category: docs
location: {file: "docs/user/cli.md", symbol: "Restore selected assets or user data", lines: "739-746"}
violated: "Для индекса, который не совпал с диском при перепроверке замены, обещан am.backup.import_current_changed."
expected: "Клиент может обработать этот исход по идентификатору из руководства."
actual: "В assets[0].problem.message_id приходит am.repo.import_current_changed. В английском каталоге строка также находится под этим именем."
evidence: "В test_backup_restore_assets.cpp:418–429 индекс содержит прежние stat и SHA из 64 нулей. Dry-run переносит этот SHA в план. При применении repository.cpp:1263–1269 сравнивает фактическую ревизию и хеш и отклоняет замену. Тест проверяет точный ID, partial и сохранность байтов. Запуск Windows завершился успешно."
reproduction: "ctest --test-dir build/win-cli -R '^BackupRestoreAssets.IndexThatDivergesFromDiskIsRefusedUnderTheCommitLock$' --output-on-failure"
impact: "Автоматическая ветвь обработки документированного идентификатора не сработает при изменении целевого ZIP."
fix_direction: "Согласовать документированный идентификатор с уже выдаваемым значением и проверять ссылки руководства на ключи каталога."
```

## Как повторить наблюдения

Из корня проекта в Windows PowerShell выполнить команды ниже по порядку. Первый сценарий создаёт новый каталог и записывает его имя первой строкой протокола. Второй использует этот каталог. Третий использует установленный в проекте `.cache/pylib`. Для этих двух входных протоколов ожидается штатное перенаправление Windows PowerShell в UTF-16LE.

```powershell
python -B .cache/t061/A7-probes.py > .cache/t061/A7-probes.log
python -B .cache/t061/A7-check-formats.py > .cache/t061/A7-check-formats.log
python -IB .cache/t061/A7-validate.py
```

Для A7-001 из WSL выполнить `python3 -IB .cache/t061/A7-rotation.py`. Скрипт читает метаданные из созданного диагностического ZIP. Для A7-003 взять `minor.zip` и `ordinary.zip` из созданного каталога и передать в этом порядке в `library add-ready` на свежей библиотеке. Для A7-004 нужен Linux-приёмник `/dev/full`. Остальные команды и контрольные исходы указаны в реестре.

[Ротация и проверка ZIP](A7-rotation.log) · [Ответ add-ready](A7-mixed.json) · [Проверка stdout](A7-stdout.log) · [Ответ extract](A7-extract.json) · [Сверка опций и идентификаторов](A7-symbols.log)

## Запуски тестов

Фильтр для профильных запусков Windows и WSL — `^(cli_|schema_check$|golden_zip$)`, исключён label `periodic`. CTest добавляет зависимости выбранных тестов, включая производителей образцов для проверки схем.

| Среда и команда | Фактический итог |
|---|---|
| Windows, `tools\build_min.cmd --offline --ci` | `100% tests passed, 0 tests failed out of 189`. 189 PASS, 0 SKIP, 83,65 с. [Журнал](A7-win-min.log) · [JUnit](A7-win-min.xml) |
| Windows, `ctest --test-dir build/win-cli -j 2 -LE periodic -R <фильтр> --output-on-failure` | `100% tests passed, 0 tests failed out of 167`. 167 PASS, 0 SKIP, 398,12 с. [Журнал](A7-win-cli.log) · [JUnit](A7-win-cli.xml) |
| WSL, `bash tools/build_linux.sh cli --offline --ci -j 2 -LE periodic -R <фильтр>` | `100% tests passed, 0 tests failed out of 166`. 151 PASS, 15 SKIP, 570,89 с. [Журнал](A7-wsl.log) · [JUnit](A7-wsl.xml) |
| Windows, отдельные тесты `DiagExport.LogsRemovedAfterListingAreSkippedAndReported` и `BackupRestoreAssets.IndexThatDivergesFromDiskIsRefusedUnderTheCommitLock` | Каждый фильтр дал 1 PASS из 1. [Ротация](A7-win-diag.log) · [Идентификатор ошибки замены](A7-win-restore-id.log) |

В WSL пропущены один тест сохранения сырых байтов имени на ФС, два теста Windows-атрибута OFFLINE и двенадцать CLI-сценариев для записи. Имена и вывод сохранены в JUnit. Проверка схемы на специально полученном отказе в A7-001 вынесена в отдельный опыт. Этим объясняется, как дефект может воспроизводиться при зелёном штатном наборе.

Промежуточный отчёт сохранён в кэше по правилам сеанса A. Коммитов на этапе нет. Проход A8 остаётся следующим этапом.

