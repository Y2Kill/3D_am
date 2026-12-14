# T-061 — независимый сеанс B, проход B3 «Недоверенный ввод»

Дата: 2026-12-14.
Базовый коммит и HEAD при аудите: 76e65da75d44dc466b608e3ce5f69c2931f2909f.
Ветка: codex/T-061. Новых коммитов в B3 нет.
Исполнитель: Codex, GPT-6; смена модели/настроек в этом продолжении не выполнялась. Точный уровень размышлений в доступных метаданных не указан; рекомендация постановки B — максимальный.
Три вспомогательных прохода только на чтение имели унаследованные настройки и независимо проверяли импорт, читатели и IPC. Их результаты сведены и перепроверены в этом отчёте.

## Границы и независимость

Выполнен только B3 — повтор A3 по коду, контрактам и тестам базового коммита. B1 считается завершённым по сообщению владельца; его отчёт заново не читался. Сеанс C не начат.

Ветка с результатами A и история A не просматривались. Каталог .cache/t061/ не перечислялся, файлы из него не читались; туда записан только этот собственный отчёт. Разделы «Приёмка» других задач и roadmap не открывались. Обязательные CLAUDE.md, реестр задач и постановка T-061 прочитаны. Реальная коллекция не использовалась, зависимости не скачивались.

Изменений продукта, схем, корпуса, тестовых исходников и документов задач нет. Подготовлены только временные команды/логи проверок в .cache/ и данный промежуточный отчёт. Итоговый отчёт, статус review и коммит относятся к сеансу C по специальному порядку T-061; на этой паузе они не создаются.

## Вопросы

### Сверка

Препятствий для выполнения read-only B3 по п. 2/4 AGENTS.md нет. Расширение разрешённого списка исходных файлов и изменение ожиданий существующих тестов не требуются. Имена функций/полей сверены с базовым кодом. Найденные ниже вопросы поведения фиксируются как результаты аудита, исправления не выполнялись. Числовые нормативы и открытый O-17 не переопределялись.

## Сводка

| ID | Класс | Серьёзность | Категория | Наблюдение |
|---|---|---|---|---|
| B3-001 | risk | medium | resources | Файл плана целиком читается до проверки max_bytes |
| B3-002 | risk | medium | resources | Разбор .url не ограничивает строку/файл/число URL и не проверяет отмену в цикле |
| B3-003 | risk | medium | resources | Малый max_entries не ограничивает буферы перечисления широкого каталога |
| B3-004 | risk | medium | resources | local_extra ZIP удерживается вне бюджета центрального каталога |
| B3-005 | risk | medium | security | Проверка ссылок и открытие источника разделены окном подмены |
| B3-006 | defect | low | docs | Документированный код отказа молчащего host расходится с реализацией и тестом |

Итого: 6 находок — defect 1, risk 5, recommendation 0; critical 0, high 0, medium 5, low 1.

Четыре ресурсных риска подтверждены устройством чтения/выделения памяти, но исчерпание памяти, OOM kill и авария процесса не воспроизводились. Гонка подмены ссылки также не запускалась. Поэтому предполагаемые последствия не выданы за воспроизведённые дефекты. Для B3-006 есть точная цепочка и существующий выполненный тест, закрепляющий фактический код ошибки.

## Реестр

### B3-001. Входной файл плана читается до применения байтового предела

~~~yaml
id: B3-001
class: risk
severity: medium
confidence: high
category: resources
location: {file: src/services/import/run.cpp, symbol: bytes, lines: 46-51}
violated: "нет — риск; связанное требование: ТЗ v1.8 §14.6.3, строка 1126 — «Парсеры проверяют недоверенные данные и используют ресурсные лимиты»"
expected: >
  Ограничение размера плана применяется при фактическом чтении файла,
  до сохранения всего содержимого в памяти основного процесса.
actual: >
  bytes() создаёт std::string через istreambuf_iterator до EOF.
  parse_plan проверяет max_bytes только после полного чтения.
evidence: >
  application/common/import_service.cpp:run_import вызывает validate_run_plan.
  src/services/import/run.cpp:830-832 → bytes:46-51 →
  src/services/import/plan.cpp:633-636 parse_plan_view →
  parse_plan:549-554 → json::parse_strict.
  Аналогичное чтение: enqueue_run, run.cpp:844-847;
  повторная загрузка задания load, run.cpp:72-77.
  include/am/domain/manifest/codec.hpp:17 задаёт max_bytes=128 MiB
  (hypothesis, O-17); это предел парсера, не предел загрузчика файла.
reproduction: >
  Не воспроизведено с замером RAM: искусственное исчерпание памяти не запускалось.
  Конкретный вход: plan.json размером 1 GiB, содержащий {} и пробельный хвост;
  передать am import run --plan plan.json --library <каталог>.
  Загрузчик прочитает весь файл, затем парсер отвергнет его по max_bytes.
impact: >
  Ошибочный или подменённый план способен занять существенно больше памяти,
  чем установленный байтовый предел; возможна деградация/нехватка памяти
  основного процесса ещё до проверки схемы и открытия библиотеки.
fix_direction: >
  Применять согласованный предел фактически прочитанных байтов в загрузчике;
  предварительный stat не заменяет контроль чтения при росте/подмене файла.
  Проверить также повторную загрузку из параметров задания.
~~~

Тесты parse_plan проверяют строгий JSON, схему, числовые диапазоны и ссылки. Они не проверяют предел чтения самого файла до вызова парсера. Отдельной находкой о том, что весь допустимый план находится в памяти, этот риск не является: речь о чтении заведомо превышающего предел входа.

### B3-002. Shortcut .url обходится без собственного бюджета и отмены

~~~yaml
id: B3-002
class: risk
severity: medium
confidence: high
category: resources
location: {file: src/services/import/scan.cpp, symbol: "Scanner::file", lines: 332-348}
violated: "нет — риск; связанное требование: ТЗ v1.8 §14.6.3 — ресурсные лимиты парсеров"
expected: >
  Извлечение предложений из .url ограничивает фактическое чтение, длину
  удерживаемой строки и количество результатов; длительный разбор
  периодически проверяет отмену.
actual: >
  При provenance.url_files=suggest обычный scan выполняет getline до EOF.
  Нет бюджета строки/файла/числа URL. Для URL= создаются дополнительные
  строковые/path-представления и элементы n.urls. В цикле нет cancel().
evidence: >
  scan_sources, scan.cpp:782-810 → Scanner::walk:421-427 →
  Scanner::file:332-348. io(ScanIo::shortcut):334 проверяет отмену
  единожды до чтения; getline:339 и n.urls.push_back:346 не ограничены.
  Оба встроенных профиля используют url_files=suggest.
  max_entries ограничивает узлы, а не байты shortcut.
reproduction: >
  Не воспроизведено с измерением памяти/задержки: нагрузочный .url не создавался.
  Конкретный вход: large.url с [InternetShortcut], затем строкой
  URL=https://example.invalid/ и многогигабайтным хвостом без LF.
  Обычный import scan прочитает и материализует строку целиком.
  Вариант: миллионы коротких URL= строк в одной секции.
impact: >
  Для давления на память/долгого неотменяемого чтения достаточно файла
  в исходном дереве; распаковка архива и пользовательский профиль не нужны.
  Сетевой переход по URL из этой цепочки не следует.
fix_direction: >
  Ограничить потоковый разбор shortcut и добавить проверки отмены;
  согласовать явное представление превышения бюджета.
  Параметры/значения оставить hypothesis до измерений.
~~~

ImportScan.TelegramContextDepthLooseInputsAndUrlAdvertisement покрывает обычные короткие URL и фильтрацию рекламы, но не длинную строку, число ссылок или отмену внутри shortcut. Отменяемый предварительный hash при --hash последующий getline не ограничивает.

### B3-003. max_entries ограничивает результат, но не буфер ширины дерева

~~~yaml
id: B3-003
class: risk
severity: medium
confidence: high
category: resources
location: {file: src/services/import/scan.cpp, symbol: "Scanner::walk", lines: 383-440}
violated: >
  нет — риск; отдельная верхняя граница RAM не обещана.
  Связанные контракты: docs/architecture/import_pipeline.md:129
  и ADR-0029, docs/decisions/ADR_log.md:474-475 — лимит числа записей
  и incomplete при его достижении.
expected: >
  Объём промежуточного перечисления управляется отдельно либо max_entries
  ограничивает его; длинные перечисление/сортировка учитывают отмену.
actual: >
  До повторной проверки числа nodes каталог целиком перечисляется в children,
  сортируется, затем все дети копируются полными путями в pending.
  В этих циклах нет ни ограничения числа буферизованных имён, ни cancel().
evidence: >
  scan.cpp:383-389 проверяет nodes.size() перед pop.
  Для каталога :429-433 накапливает все children,
  :435-438 сортирует, :439-440 создаёт pending для всех детей.
  Сам node добавляется лишь :457; следующая проверка лимита — :385.
reproduction: >
  Не воспроизведено с замером RAM/времени на большом каталоге.
  Конкретный вход: корень с миллионом коротких имён и профиль
  limits.max_entries=1. Перед возвратом одного root-node всё множество
  имён будет перечислено, отсортировано и помещено в pending.
impact: >
  Память O(ширины каталога) и сортировка O(N log N) сохраняются
  при минимальном выходном бюджете; отмена задерживается внутри этих стадий.
  Превышения количества выданных nodes здесь нет.
fix_direction: >
  Согласовать ограниченную буферизацию/отбор и проверки отмены.
  Сохранение детерминированного порядка при лимите учитывать отдельно;
  не менять порядок без решения управляющего.
~~~

ImportScan.UnavailableRootCancellationAndLimitAreExplicit проверяет неполный результат, число nodes и отмену между узлами. Ограничение children/pending при широкой единственной директории этим тестом не проверяется.

### B3-004. Локальные extra fields ZIP обходят бюджет центрального каталога

~~~yaml
id: B3-004
class: risk
severity: medium
confidence: high
category: resources
location: {file: src/storage/asset_zip/reader.cpp, symbol: parse_archive, lines: 100-178}
violated: >
  нет — риск; max_directory_bytes в коде ограничивает именно центральный
  каталог. Связано с ТЗ §14.6.3: ресурсные лимиты недоверенных парсеров.
expected: >
  Совокупная память удерживаемых метаданных всех заголовков ZIP имеет
  управляемый предел, проверяемый до выделения/копирования.
actual: >
  cd_size проверяется по max_directory_bytes, но local_extra каждой записи
  копируется и хранится независимо. Для 100000 записей по 65535 байт
  возможно около 6.55 GB только local_extra, ещё до полезных данных.
  Это конечная большая граница, а не математически неограниченная память.
evidence: >
  scan.cpp:291-295 → ZipInput::probe, zip_input.cpp:272-286 →
  probe_container/probe_impl, reader.cpp:383-385 →
  ZipArchive::open:220-226 → parse_archive.
  reader.cpp:101-107 ограничивает count и cd_size;
  :162-178 читает local variable fields и сохраняет local_extra (:173)
  без суммирования. EntryInfo содержит vector local_extra
  (include/am/storage/asset_zip/reader.hpp:30).
  При обычном ZipInput::open_source:323-325 decoded:42-43
  копирует EntryInfo; InputArchive::copy_entries тоже копирует записи.
reproduction: >
  Не воспроизведено динамически: многогигабайтный ресурсный прогон не запускался.
  Конкретный layout: ZIP64 со 100000 уникальных пустых Stored-файлов,
  короткими ASCII-именами, CRC=0 и нулевыми размерами payload.
  В каждом local header extra_length=65535; один неизвестный extra
  ID=0xcafe, payload_length=65531. В central extra этого поля нет;
  большие local offsets представлены корректными ZIP64 offset extras.
  Нужны корректные ZIP64 EOCD/locator, последовательные непересекающиеся
  диапазоны. Central directory существенно меньше 64 MiB,
  имя меньше 4096 байт, счётчик не превышает 100000.
impact: >
  Даже предварительная проба собственного/чужого ZIP удерживает большой
  объём метаданных в основном процессе. unpacked/temp budgets не помогают:
  распакованный payload отсутствует. bad_alloc преобразуется в Result,
  но не ограничивает предшествующее давление на память.
fix_direction: >
  Согласовать совокупный бюджет метаданных до копирования local_extra
  либо не удерживать целиком поля, которые не используются.
  Проверить последующие копии EntryInfo. Порог определить измерениями.
~~~

ZipReader.LimitsBeforeAllocationAndHugeCountInTinyFile проверяет count/central-directory/name/entry limits, но не сумму local extras. Нельзя описывать это как прямое нарушение опубликованного формата или приписывать max_directory_bytes недокументированный смысл «все заголовки».

### B3-005. Проверка типа источника не привязана к открытому объекту

~~~yaml
id: B3-005
class: risk
severity: medium
confidence: high
category: security
location: {file: src/services/import/scan.cpp, symbol: "Scanner::walk / Scanner::file", lines: 411-427}
violated: >
  нет — риск конкурентной подмены; связанный прямой контракт:
  ТЗ v1.8 §14.5.7, строка 1115 — «по умолчанию нет неконтролируемого
  следования за пределы выбранного входного набора».
expected: >
  Решение «обычный файл, ссылки не следуем» проверяется для реально
  открытого объекта с контролем промежуточных компонентов пути.
actual: >
  node_info по имени и последующее std::ifstream разделены.
  После проверки типа источник/его предок может стать ссылкой,
  а открытие прочитает её цель. Проверки открытого дескриптора нет.
evidence: >
  Scanner::walk:411-427 сохраняет результат node_info, size/mtime.
  Scanner::file:243-244 вызывает opening и открывает std::ifstream.
  opening:206-209 вызывает io/on_open, но не повторяет node_info.
  При hash_inputs :265-285 читает поток; после hash проверяется
  только total==исходный size (:284), затем сохраняется SHA (:285).
  node_info неследующий по последней ссылке сам по себе не делает
  две операции атомарными.
reproduction: >
  Не воспроизведено: конкурентная подмена/гонка не запускалась.
  Конкретное чередование: input/a.bin обычный файл длины N;
  walk запоминает его атрибуты; другой процесс до file:244 заменяет
  a.bin ссылкой на outside/b.bin той же длины N; scan --hash открывает
  и хеширует b.bin, записывая его SHA при первоначальном kind=file.
  Вариант: после перечисления input/sub и постановки детей в pending
  заменить sub ссылкой/junction на внешний каталог с теми же именами.
impact: >
  При конкурентном изменении доступного на запись источника возможны
  чтение/хеширование вне выбранного дерева и неверные факты плана.
  Публикация чужих данных в ассет, передача по сети и получение
  дополнительных прав этим проходом не доказаны.
fix_direction: >
  Привязать проверку типа/идентичности к открываемому объекту и контролировать
  разрешение предков. Дополнительная проверка по имени прямо перед ifstream
  сокращает окно, но не устраняет его.
~~~

Статическая ссылка без подмены распознаётся корректно; явно выбранный корневой symlink намеренно разрешается (существующий тест LinksAndCyclesAreRecordedWithoutFollowingButExplicitRootResolves). Run::fresh, run.cpp:322-340, проверяет предков и атрибуты до импорта, но это не отменяет уже выполненное внешнее чтение scan и также не является атомарным открытием.

### B3-006. Для молчащего host документ обещает другой message_id

~~~yaml
id: B3-006
class: defect
severity: low
confidence: high
category: docs
location: {file: docs/specifications/archive_host.md, symbol: "Limits and process lifetime", lines: 122-124}
violated: >
  docs/specifications/archive_host.md:122-124:
  "A crash, framing failure, EOF or prolonged silence is am.archive.host_failed.
  A live stream exceeding the container time budget is am.import.limit_exceeded."
expected: >
  Описание кода ошибки длительно молчащего/зависшего host совпадает
  с принятой политикой реализации и тестами.
actual: >
  Process::receive различает EOF и общий deadline, но не отличает
  молчание от живого потока. Истечение deadline всегда даёт
  am.import.limit_exceeded / max_seconds_per_container.
evidence: >
  fake hang, tests/integration/archive_host_fake.cpp:40-44,
  ничего не отправляет перед hello и спит 120 s.
  fake(), tests/unit/test_archive_host.cpp:17-26,
  задаёт контейнерный deadline 500 ms.
  ArchiveHostClient::start, host_client.cpp:98 → Process::receive,
  host_process.cpp:380-408; :395-398 terminate и limit_exceeded.
  last_frame записывается (:124, :188 host_process.cpp), но не читается.
  Тест ArchiveHost.CrashHangBadLengthAndBadJsonAreNeverSuccess:46-59
  прямо ожидает limit_exceeded для hang и host_failed для других сбоев.
reproduction: >
  Существующий тест ArchiveHost.CrashHangBadLengthAndBadJsonAreNeverSuccess
  выполнен в проверках этого прохода; PASS подтверждает фактическое
  ожидание limit_exceeded для режима hang, противоположное тексту спецификации.
  Отдельный регрессионный тест для утверждения документа не добавлялся.
impact: >
  Документированные интеграционные ожидания и классификация отказа расходятся.
  Хост завершается, данные не публикуются; нарушение целостности не найдено.
fix_direction: >
  Управляющему согласовать документ и реализацию timeout policy.
  Если нужен отдельный критерий молчания, сначала определить его;
  аудит не назначает новый временной норматив.
~~~

## Что проверено и не стало находкой

- Архивные ../absolute/backslash/colon/device/control names проходят путь решений и безопасный mapper назначения; исходные имена не используются для создания временных файлов.
- Статические symlink/hardlink/reparse/special archive entries не материализуются как ссылки/устройства. Хост передаёт типизированные факты; конфликтные комбинации протокола отвергаются.
- ZIP/RAR/7z обнаруживаются по сигнатуре. Неизвестные и неподдерживаемые split не объявляются валидными архивами по расширению.
- Payload имеет общую фактическую квоту; CRC/размер и результат движка проверяются, partial не превращает достижение лимита в успех. Повторные чтения расходуют общий бюджет.
- Вложенность ограничена depth/temp/output. План требует родителя раньше ребёнка; циклы по ссылкам плана исключаются, ZIP-quine выявляется по SHA/size предков. Для многотомного предка цикл не утверждается по SHA первого тома.
- Открытые file generation/range сохраняют время жизни источника; временные извлечения имеют числовые имена, квоту, SHA и scoped cleanup.
- Кодировки ZIP: bit11 → валидный 0x7075 → архивное legacy-решение по ADR-0041; сохранены raw и отдельные решения вложенных ZIP, ручной выбор не доверяет отредактированному path. Старые версии плана сохраняют прежний декодер.
- IPC: ограничение кадра и очереди, неожиданные индексы/типы, short frame/EOF, отмена, убийство/reap, закрытие handles, allowlist томов, повторный бюджет output/ratio проверены вместе с тестами. Windows Job Object / Linux RLIMIT не выдаются за разрешительную OS sandbox: документ этого не обещает.
- 3MF: bounded .rels, DTD/внешние сущности не загружаются; fallback и лимиты не требуют исполнения документа.
- Пропуск нечитаемого RAR/7z только решением всего кандидата и разрешение явно выбранной корневой ссылки — явные принятые контракты, а не дефекты B3.
- Декодированный 0x7075 может быть длиннее raw max_name_bytes, но extra входит в центральный бюджет, а смысл лимита raw/display не определён достаточно явно. Отдельная находка не заведена.

## Прочитанные исходники, контракты и тесты

Полностью просмотрена импортная подсистема src/services/import/ (scan, plan, run, zip_scan, zip_execution, project_3mf, exclusion_rules, matching, detail и заголовки), соответствующие include/am/services/import/, application/common/import_service.cpp и application/import_service.hpp. В main.cpp просмотрены все callbacks/опции import scan/run; связанные вызовы analyze/lookup учитывались только на границе общего scanner.

Полностью просмотрены src/storage/archive/ и include/am/storage/archive/: input_archive, zip_input, host_input, host_client, host_process/protocol, volume_detect, host/main.cpp/CMakeLists.txt; src/storage/asset_zip/{reader,source,profile}.cpp, zip_internal.hpp и соответствующие интерфейсы; src/foundation/{paths,text_encoding}.cpp и заголовки. Сгенерированные таблицы кодировок не перепроверялись как самостоятельный источник Unicode.

Контракты: docs/architecture/import_pipeline.md и docs/specifications/archive_host.md целиком; относящиеся к вводу разделы container_manifest_v1.md; ADR-0011/0012/0029/0040/0041 и модель ошибок; ТЗ §14.5.7 и §14.6.2–3; встроенные default/telegram profiles. Требования схемы плана сверены с валидатором, семантикой и schema-тестами, опубликованные схемы не менялись.

Полностью прочитаны tests/unit/test_import_{scan,plan,plan_view,run,zip,archive,ready}.cpp, test_project_3mf.cpp, test_exclusion.cpp, test_archive_{host,engine,input,encoding}.cpp, test_zip_{reader,stream}.cpp, test_paths.cpp, test_text_encoding.cpp, test_volumes.cpp, tests/integration/archive_host_fake.cpp. Полностью прочитаны CLI test_import_{scan,run,zip,archive,copy_suffix}_cli.py и test_archive_version_cli.py. Просмотрены описание архивного корпуса, ZIP-quine и подключение тестов в tests/CMakeLists.txt. Подсистемы совпадений/хранения вне границы входа и результатов A повторно не аудитировались.

## Фактические проверки

Фильтр области (одинаковая строка для Windows CLI и WSL):

~~~text
^(ArchiveHost\.|ArchiveEngine\.|ArchiveInput\.|ArchiveEncoding\.|TextEncoding\.|Volumes\.|Paths\.|Import|ZipInput|ZipReader\.|ZipStream\.|Project3mf|import_corpus|cli_import|cli_archive)
~~~

Для CLI дополнительно использовались -LE 'real|periodic' и -j 4. Обход реальной коллекции исключён.

| Запуск | PASS | FAIL | SKIP | Фактический итог |
|---|---:|---:|---:|---|
| Windows build_min, песочница | 188 | 1 | 0 | FAIL, exit 8; schema_check / jsonschema AttributeError |
| Windows build_min, повтор с доступом к локальному pylib | 189 | 0 | 0 | PASS, exit 0 |
| Windows CLI, выбранные 350 тестов | 348 | 1 | 1 | FAIL, exit 8 |
| Повтор одного упавшего Windows-теста, 5 последовательных итераций | 5 итераций | 0 | 0 | PASS, exit 0 |
| WSL CLI, выбранные 348 тестов | 324 | 0 | 24 | PASS по CTest, exit 0 |

### Windows minimum

В обоих запусках выполнялась tools\\build_min.cmd --offline --ci с AM_PYTHON_EXTRA_PATH=<project>/.cache/pylib.

Первый запуск:
~~~text
AttributeError: module 'jsonschema' has no attribute 'Draft202012Validator'
99% tests passed, 1 tests failed out of 189
Total Test time (real) = 115.88 sec
~~~

Это известная особенность доступа песочницы, прямо описанная в AGENTS.md. Повторен весь minimum вне песочницы с доступом к тому же локальному модулю; исходники и зависимости не менялись:
~~~text
100% tests passed, 0 tests failed out of 189
Total Test time (real) = 138.82 sec
req_report: 43 IDs, 189 tests, 47 without req, 0 invalid IDs
~~~

Логи: .cache/B-B3-build-min.log и .cache/B-B3-build-min-unrestricted.log.

### Windows CLI

Конфигурация и сборка: tools\\build_cli.cmd --offline --ci -R B3BuildOnlyNoTests. Пустой отбор в этой команде использован намеренно только для сборки; сообщение No tests were found не выдаётся за проверку. Ninja: no work to do. Продуктовый бинарник собран из базового кода.

Две предварительные попытки передать составной regex через build_cli.cmd остановились на разборе символа | в cmd. Исходный скрипт не исправлялся. Фильтр затем передан напрямую CTest:

~~~powershell
ctest --test-dir build/win-cli --output-on-failure --output-junit B-B3-junit.xml -R '<фильтр выше>' -LE 'real|periodic' -j 4
~~~

Фактические строки:
~~~text
99% tests passed, 1 tests failed out of 350
Total Test time (real) = 414.11 sec
The following tests did not run:
    997 - import_corpus.ch-links (Skipped)
The following tests FAILED:
    119 - ArchiveHost.OptionalRemoteLimitIsClosedTypedAndLegacyCompatible (Failed)
~~~

Сбой: tests/unit/test_archive_host.cpp:71, ASSERT_TRUE(client), режим error-limit-legacy. Ошибка возникла при старте fake host до проверки его error frame; фактический message_id эта ASSERT не выводит. Точная причина не установлена. Нельзя утверждать, что это доказанный дефект протокола или доказанный timeout.

После общего прогона тот же тест повторён последовательно без изменения кода/лимитов:
~~~powershell
ctest --test-dir build/win-cli --output-on-failure --output-junit B-B3-host-recheck.xml -R '^ArchiveHost[.]OptionalRemoteLimitIsClosedTypedAndLegacyCompatible

## Ограничения и завершение B3

Динамическое исчерпание памяти, искусственная конкурентная подмена ссылки, fuzz и санитайзеры в этом B3 не запускались; инструментальный проход A не читался и не повторялся. Предлагаемые входы/чередование для пяти risk записаны выше, причины отсутствия динамического воспроизведения указаны явно.

Исходные файлы и HEAD сохранились на базовом коммите; tracked diff отсутствует. Существующий до запуска посторонний untracked-файл не изменялся. Собственные вспомогательные файлы/логи только в игнорируемой .cache/.

По B3 работа завершена. Следующий этап — C в новом чате с разрешённым по постановке сведением независимых результатов и известными замечаниями. Здесь сравнение с A, реестр REV-NNN, изменение статуса/задачи и коммит не выполнялись.
 --repeat until-fail:5 -j 1
~~~
~~~text
Passed 0.73 sec
Passed 0.66 sec
Passed 0.61 sec
Passed 0.75 sec
Passed 0.65 sec
100% tests passed, 0 tests failed out of 1
Total Test time (real) = 3.66 sec
~~~

Один выбранный тест выполнен пять раз; все пять итераций PASS. Общий первоначальный прогон остаётся FAIL, его результат повторами не заменяется. Для C сохранены первоначальный вывод и повторы; отдельная находка без установленной причины не заведена.

Логи/артефакты: .cache/B-B3-build-cli.log, .cache/B-B3-ctest-cli.log, .cache/B-B3-host-recheck.log, build/win-cli/B-B3-junit.xml, build/win-cli/B-B3-host-recheck.xml. Вспомогательная команда сборки: .cache/B-B3-run-cli.cmd.

### WSL

Запущена разрешённая AGENTS.md сборка и только отбор области:
~~~bash
export AM_PYTHON_EXTRA_PATH="$PWD/.cache/t005-pylib-linux"
export AM_TEST_SCRATCH_PARENT="$PWD/.cache/B-B3-linux-tests"
bash tools/build_linux.sh cli --offline --ci -R '<фильтр выше>' -LE 'real|periodic' -j 4
~~~

Конфигурация: container=ON, archive host=ON, images=ON; Ninja: no work to do. Использован отдельный scratch внутри проекта. Рабочая ФС — /mnt/d, DrvFS; это не Linux-приёмка ext4 и не полный Linux-набор.

~~~text
100% tests passed, 0 tests failed out of 348
Total Test time (real) = 390.04 sec
req_report: 102 IDs, 1158 tests, 69 without req, 0 invalid IDs
~~~

JUnit: tests=348, failures=0, skipped=24 — 324 реально завершённых PASS. Полный список пропусков сохранён в логе; он включает raw-invalid-name на данной ФС, два MSVC/pattern-survey случая, 20 ImportRun tests и ImportReady.KillVerifiedAndReplacedForNewAndReplacementRecoverWithIndex. Пропуски не засчитаны как PASS. Часть CLI Python-тестов на Linux дополнительно имеет собственные ранние выходы/skip проверок записи, поэтому один CTest PASS не означает покрытие всех Windows-веток этих сценариев.

Логи/артефакты: .cache/B-B3-build-linux.log, build/linux-cli/junit.xml; точная команда сохранена в .cache/B-B3-run-linux.sh.

Для B3-006 существующий ArchiveHost.CrashHangBadLengthAndBadJsonAreNeverSuccess прошёл отдельно в обоих отборах: Windows 0.97 sec, WSL 0.65 sec. Тем самым фактическая классификация hang по коду/тесту подтверждена, расхождение с документом сохраняется.

Не запускались новые стресс-сценарии из реестра, санитайзеры, полный Linux-набор или периодические замеры. Исходные тесты не изменялись.

## Ограничения и завершение B3

Динамическое исчерпание памяти, искусственная конкурентная подмена ссылки, fuzz и санитайзеры в этом B3 не запускались; инструментальный проход A не читался и не повторялся. Предлагаемые входы/чередование для пяти risk записаны выше, причины отсутствия динамического воспроизведения указаны явно.

Исходные файлы и HEAD сохранились на базовом коммите; tracked diff отсутствует. Существующий до запуска посторонний untracked-файл не изменялся. Собственные вспомогательные файлы/логи только в игнорируемой .cache/.

По B3 работа завершена. Следующий этап — C в новом чате с разрешённым по постановке сведением независимых результатов и известными замечаниями. Здесь сравнение с A, реестр REV-NNN, изменение статуса/задачи и коммит не выполнялись.

