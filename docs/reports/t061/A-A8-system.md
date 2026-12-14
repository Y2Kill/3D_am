# T-061 · Сеанс A · A8. Системный уровень

14 декабря 2026. Ветка `codex/T-061`, HEAD и база `76e65da75d44dc466b608e3ce5f69c2931f2909f`. Пути и номера строк в реестре относятся к этой базе. Проход начат в новом чате после A1–A7 и инструментального прохода. Коммитов этапа нет.

## Вопросы

### Сверка

Постановка разрешает промежуточные результаты в `.cache/t061/`. Для проверки графа, требований, дублирования и сборки достаточно чтения исходников, отдельных контрольных проектов в кэше и штатных сборочных каталогов. Вопросов, требующих решения управляющего до A8, нет.

## Итог

13 находок. Десять доказанных дефектов, один риск, две рекомендации. Девять дефектов уровня medium и один low. Риск и рекомендации уровня low. Наиболее существенны три разных случая ложного подтверждения: проверка графа принимает транзитивный Qt, тест стабильности кодов проходит при перестановке чисел, а конфигурация с обязательными Python-проверками может зарегистрировать ноль тестов.

| Область | Что проверено | Граница результата |
|---|---|---|
| Уровни и фасад | Для 175 отслеживаемых файлов C/C++ и шаблонов в src, include, sdk сопоставлены явные include, в том числе относительные в src, с матрицей прямых зависимостей. Сверены CMake-файлы уровней, прямые связи графа win-cli, внешние заголовки foundation и отдельный процесс архивов. | В разобранных прямых связях уровней нарушений нет. Фактический обход фасада и слепая зона графа показаны раздельно в A8-001 и A8-003. Анализ include текстовый, граф выбран для конкретного пресета. |
| Матрица приёмки | Прочитаны таблица требований, уточнения формата и дополнения M3/M4. В инвентаре win-cli из 1163 CTest-записей сопоставлены все 81 уникальное обозначение, распознанное как Suite.Case, Suite.* или префикс случая в тексте матрицы. Каждое дало совпадение. Для выбранных требований проверены тело теста, оракул и ошибки. | Число 81 относится к обозначениям; сокращения без Suite, Python-команды и процедурные методики считаются отдельно. Одно совпадение имени не доказывает контракт. |
| Мёртвый и дублированный код | Отслеживаемые продуктовые .cpp сопоставлены с compile_commands.json linux-cli. Проверены редко встречающиеся имена API и совпадающие фрагменты между файлами. | Все перечисленные .cpp присутствуют в конфигурации. Для A8-011 прослежены запись в контейнер и все его читатели. Для A8-012 отдельно проверен существующий контроль равенства схем. Отсутствие внешних потребителей публичного API не утверждается. |
| Сборка | Сверены пресеты min/cli и noimages, manifest vcpkg и baseline, опции целей, правила генерации схем, CMake для host, источники GoogleTest, списки хешей Python и команды CI. Исследованы реальный граф Ninja и отдельная конфигурация без GoogleTest. | Прогоны выполнены на прогретых кэшах без скачивания. Побайтовая идентичность бинарников двух чистых машин, GUI/Qt и установка новых пакетов не проверялись. |

[Инвентарь include, дубликатов и единиц компиляции](A8-inventory.log) · [Поиск читателей API](A8-references.log) · [Имена тестов из матрицы](A8-matrix.log) · [Отдельные проверки CMake и Ninja](A8-controls.log)

### Проверки контрактов по обе стороны отказа

- **K-22**, матрица, строка 59. В `tests/cli/test_library_cli.py:247–270` портится конкретная страница временной базы userdata. Тест проверяет код выхода 1, имя повреждённой БД и вид проверки quick/full. Профильный прогон Windows прошёл.
- **K-121**, строка 57. В `tests/unit/test_jobs.cpp:299–317` неизвестный тип, исключение и явный отказ исполняются вместе с успешным соседом. Проверяются три отдельные ошибки и конечный статус соседа. Оба варианта хранилища прошли на Windows.
- **K-84**, строки 310 и 320. `tests/cli/test_lookup_cli.py:28–39,118–134,168–176` сравнивает постоянные файлы и содержимое таблиц SQLite при активном писателе и при отказе несовместимого индекса. Путь отмены проверяет код выхода и очистку рабочей области. Эти утверждения сверены в исходниках.
- **K-33 / SC-15**, строки 329–331. Сверены тесты ручного решения при пропавшем источнике (`tests/unit/test_import_archive.cpp:707`) и оснований для автоматического skip (`tests/unit/test_import_scan.cpp:953,1004,1078`). Проверка no-host при ручном skip и защита от автоматического пропуска по частичному сходству — разные наблюдения.
- **NFR-14.4.2, K-79, SC-1/2 и K-46**. Контрольные входы и пропуски, которые не видны по одному зелёному итогу, приведены в A8-006…009.

## Реестр

### A8-001. CLI собирает операцию analyze вне фасада приложения

```yaml
id: "A8-001"
class: "defect"
severity: "medium"
confidence: "high"
category: "architecture"
location: {"file":"src/application/cli/main.cpp","symbol":"analyze callback","lines":"1149–1172"}
violated: "ТЗ §12.1.4, строка 775; acceptance_matrix.md:76 требует единый публичный API am_application."
expected: "Клиент может вызвать анализ с теми же профилем, глубиной, отменой и выдачей диагностик через API приложения."
actual: "Обработчик CLI сам собирает запрос сервиса, вызывает run и переводит ответ в AssetOutcome."
evidence: "main.cpp:25,1149–1165 → include/am/services/analyze/analyze.hpp:9–24 → src/services/analyze/analyze.cpp:1121,1202. В include/am/application нет операции анализа. Опыт A8-analyze.log: штатный CLI вернул 0, записал report.json и report.md. Связь CMake через am_application даёт CLI транзитивную видимость сервиса."
reproduction: "Проследить `am analyze <source> --level inventory --out <dir>` через указанный callback; `rg -n 'am::analyze::' src/application/cli`. Архитектурный тест проверяет для CLI только прямые заголовки storage (tools/arch_check/arch_check.py:69–75)."
impact: "Клиент M5 должен повторить сборку операции либо сам обращаться к services. Ошибки результата анализа этим наблюдением не устанавливались."
fix_direction: "Перенести координацию в публичную операцию application, оставить разбор аргументов и отображение в CLI."
```

### A8-002. Сборка цели am_cli пропускает включённый архивный хост

```yaml
id: "A8-002"
class: "defect"
severity: "medium"
confidence: "high"
category: "architecture"
location: {"file":"src/application/cli/CMakeLists.txt","symbol":"am_cli","lines":"1–9"}
violated: "ADR-0040, дополнение T-042; опция AM_WITH_ARCHIVE_HOST включает поставляемый отдельный процесс."
expected: "Сборка CLI с включённой поддержкой архивов производит хост и движок рядом с CLI."
actual: "Зависимость от хоста объявлена у am_unit_tests. Цель по умолчанию all собирает оба исполняемых файла, явная цель am_cli — только один из них."
evidence: "В A8-controls.log план Ninja для am_cli содержит ноль команд компиляции host/main.cpp и копирования lib7zip.so; оба контроля am_unit_tests и all содержат обе команды. src/storage/archive/host/CMakeLists.txt:4–5,18–26 создаёт хост и копирует движок. host_process.cpp:217–229 ищет хост рядом с программой."
reproduction: "`ninja -C build/linux-cli -t commands am_cli` и контроль с `all`; в чистом выходном каталоге выполнить сборку только am_cli. Поведение без соседнего хоста независимо проверено в cli_archive_engine: tests/cli/test_archive_version_cli.py:43–55."
impact: "После адресной сборки IDE или CI бинарник работает, но `--version --json` сообщает `am.archive.host_unavailable`; RAR/7z недоступны. При инкрементальной сборке может остаться прежний хост."
fix_direction: "Выразить условную зависимость сборки am_cli от am_archive_host и проверить состав результата для адресной сборки."
```

### A8-003. Промежуточная цель скрывает зависимость foundation от Qt

```yaml
id: "A8-003"
class: "defect"
severity: "medium"
confidence: "high"
category: "architecture"
location: {"file":"tools/arch_check/arch_check.py","symbol":"check_cmake_graph","lines":"109–130"}
violated: "ADR-0024, строки 255–262: контроль транзитивных запретов по graphviz, Qt допускается только для application."
expected: "Архитектурная проверка отклоняет путь am_foundation → bridge → Qt6::Core."
actual: "Полный обход проверяет движок 7-Zip, поиск Qt сравнивает только непосредственного соседа распознанного уровня."
evidence: "В отдельном CMake-проекте созданы три INTERFACE-цели. Graphviz показал обе дуги. Штатный arch_check напечатал `0 violation(s)`, exit 0. Тест не требует установки Qt."
reproduction: "В WSL выполнить `python3 -IB .cache/t061/A8-probes.py`; файл A8-controls/arch/build/arch_check/targets.dot и журнал A8-controls.log."
impact: "Новая зависимость через адаптер может пройти архитектурные ворота. В проверенном продуктовом графе такая связь не установлена."
fix_direction: "Проверять достижимость запрещённой цели через библиотеки любого имени, выводить путь нарушения."
```

### A8-004. Обязательные проверки CI исчезают вместе с GoogleTest

```yaml
id: "A8-004"
class: "defect"
severity: "medium"
confidence: "high"
category: "tests"
location: {"file":"tests/CMakeLists.txt","symbol":"поиск GTest и досрочный return","lines":"1–6"}
violated: "README.md:70–82 обещает обязательные проверки Python при конфигурации с --ci."
expected: "Сборка с AM_REQUIRE_PYTHON_TESTS=ON регистрирует обязательные проверки либо сообщает об ошибке."
actual: "При отсутствующем GTest и отключённом скачивании return выполняется до обработки AM_REQUIRE_PYTHON_TESTS. Конфигурация сообщает tests=ON, CTest и req_report завершаются успешно с пустым набором."
evidence: "A8-controls.log: предупреждение `tests disabled`, затем `Manually-specified variables were not used ... AM_REQUIRE_PYTHON_TESTS`; `No tests were found!!!`, exit 0; `req_report: 0 IDs, 0 tests`, exit 0."
reproduction: "В WSL запустить A8-probes.py. Параметры отдельного каталога: -DCMAKE_DISABLE_FIND_PACKAGE_GTest=ON -DAM_FETCH_GTEST=OFF -DAM_BUILD_TESTS=ON -DAM_REQUIRE_PYTHON_TESTS=ON."
impact: "Локальная проверка с обязательными тестами может ложно завершиться успехом. Отдельный шаг hosted CI проверяет наличие testcase (tools/ci/check_skips.py:23–27)."
fix_direction: "Обработать обязательность проверок до раннего выхода; проверить в CI-конфигурации отсутствие тестов как ошибку."
```

### A8-005. Отключение CLI и тестов оставляет их пакеты в обязательной установке

```yaml
id: "A8-005"
class: "defect"
severity: "medium"
confidence: "high"
category: "architecture"
location: {"file":"vcpkg.json","symbol":"dependencies","lines":"7–20"}
violated: "ТЗ §12.6.4, строка 898: отключение независимых опций исключает соответствующие зависимости; ADR-0002."
expected: "Конфигурация контейнерного ядра без тестов и CLI не требует GoogleTest и CLI11."
actual: "gtest и cli11 перечислены в базовых dependencies манифеста. Флаги CMake управляют созданием потребителей после разрешения манифеста."
evidence: "vcpkg.json:7–20 → CMakePresets.json:20–28,130–144 (toolchain и manifest features); CMakeLists.txt:41–44 исключает tests, src/application/CMakeLists.txt:38–40 исключает cli. В процедуре WSL vcpkg install предшествует генерации целей (A8-wsl.log)."
reproduction: "Разобрать поле dependencies действующего vcpkg.json при -DAM_BUILD_TESTS=OFF -DAM_BUILD_CLI=OFF; обе записи безусловные. Проверка по составу манифеста, отдельной установки пакетов не выполнялось."
impact: "Для такой автономной сборки нужны два лишних пакета в подготовленном кэше. Минимальный пресет без vcpkg имеет другой путь разрешения зависимостей."
fix_direction: "Согласовать признаки манифеста с опциями и проверять состав зависимостей сборки с отключёнными потребителями."
```

### A8-006. Тест стабильности Errc пропускает перестановку двух опубликованных чисел

```yaml
id: "A8-006"
class: "defect"
severity: "medium"
confidence: "high"
category: "tests"
location: {"file":"tests/unit/test_error.cpp","symbol":"Error.CodeNamesAreUniqueAndStable","lines":"14–35"}
violated: "ADR-0032, include/am/foundation/result.hpp:21–40; acceptance_matrix.md:63 указывает неизменность чисел через static_assert."
expected: "Обмен значениями invalid_argument=1 и not_found=2 обнаруживается тестом стабильности."
actual: "Статические проверки фиксируют 0 и 10–15. Для кодов 1–9 тест сравнивает префиксы и мощность множества строк, не проверяя соответствие чисел именам."
evidence: "В частной копии result.hpp изменены только два числа. Собраны исходные src/foundation/error.cpp и tests/unit/test_error.cpp. Все четыре Error.* прошли, включая CodeNamesAreUniqueAndStable. В исходном заголовке значения верны."
reproduction: "WSL: `python3 -IB .cache/t061/A8-error-contract.py`; четыре PASS в A8-error-contract.log."
impact: "Изменение значений старого ABI останется незамеченным указанной в матрице проверкой, даже если все имена по-прежнему уникальны."
fix_direction: "Хранить независимую ожидаемую таблицу символа, числа и строки для каждого стабильного кода."
```

### A8-007. CTest учитывает три пропущенных сценария import run как часть успешного теста

```yaml
id: "A8-007"
class: "defect"
severity: "medium"
confidence: "high"
category: "tests"
location: {"file":"tests/CMakeLists.txt","symbol":"cli_import_run","lines":"441–444"}
violated: "ADR-0029 и правило CI о различении пропусков и пройденных испытаний (tools/ci/check_skips.py:1); матрица импорта T-030."
expected: "В отчёте различимы проверенные отказы входного плана и пропущенные платформенные проверки записи."
actual: "Четыре unittest объединены в один CTest. На Linux три пропуска и успех четвёртого дают exit 0, в JUnit результат всей записи — run без skipped."
evidence: "tests/cli/test_import_run_cli.py:41–46,52–53,68–69,80–81,102–115,125. Прямой повтор: `Ran 4 tests`, `OK (skipped=3)`. В A7-wsl.xml у cli_import_run четыре req-метки и текст `ss.s`, но нет элемента skipped. tools/ci/check_skips.py:28–35 такой testcase пропускает."
reproduction: "В WSL `python3 -IB tests/cli/test_import_run_cli.py --am build/linux-cli/bin/am --root .cache/t061/A8-controls/import-run`; результат A8-import-run.log. Сопоставить с одноимённой записью A7-wsl.xml."
impact: "Учёт скрывает неприменимость повтора, очереди и отказа изменённого источника. На Linux реально выполняется отказ по невалидному и пересекающемуся плану."
fix_direction: "Регистрировать сценарии раздельно, сохранить выполняющийся отказ и учитывать платформенное ограничение отдельно."
```

### A8-008. Проверка схемы relations принимает 31 февраля

```yaml
id: "A8-008"
class: "defect"
severity: "medium"
confidence: "high"
category: "tests"
location: {"file":"tests/schema/schema_check.py","symbol":"relations_validator","lines":"933–955"}
violated: "schemas/relations.v1.schema.json:329–333,388–397 требует format date-time; матрица K-46 включает обмен данными relations."
expected: "Тестовый валидатор с зависимостями CI отклоняет невозможную календарную дату, даже когда форма строки верна."
actual: "FormatChecker создаётся, но обработчик date-time отсутствует без необязательного rfc3339_validator. Шаблон запрещает день 32, но допускает 31 для февраля; отрицательный пример 'bad' ловит только форму."
evidence: "tools/ci/requirements-test.txt:1–28 и CI --no-deps; в изолированном Linux Python на этих зависимостях `date-time registered: False`. Целый документ relations с пустым массивом и корректным library_id дал True для 28 и 31 февраля, False для 'bad'."
reproduction: "WSL: `python3 -ISB .cache/t061/A8-calendar.py`; журнал A8-calendar.log. Использован подготовленный .cache/t005-pylib-linux. Исследован валидатор тестов, поведение импортёра отдельно не выводилось."
impact: "Повреждённая дата экспорта может пройти именно проверку схемы CI. Код импорта отдельно запрашивает проверку форматов (src/services/match/relations.cpp:327–331)."
fix_direction: "Проверять доступность нужного обработчика в закреплённом окружении и добавить календарно неверную дату правильного вида."
```

### A8-009. Для проверенного отказа K-79 отсутствует связь с тестом в отчёте требований

```yaml
id: "A8-009"
class: "defect"
severity: "low"
confidence: "high"
category: "tests"
location: {"file":"tests/unit/test_command_registry.cpp","symbol":"CommandRegistry.GrantedPermissionLevelIsEnforced","lines":"42–60"}
violated: "ADR-0029 п. 5; acceptance_matrix.md:65 непосредственно называет этот тест методикой NFR-14.6.4, K-79."
expected: "Трассировка указывает успешный тест, который доказывает отказ до вызова обработчика."
actual: "Тест проверяет permission_denied и неизменный ran, но не записывает req. В отчёте строка 65 попадает в matrix_rows_without_tests."
evidence: "Windows min: 189 testcase, 47 без req. Запись целевого теста имеет status PASS, ids []. В CTest профильного Windows CLI этот же тест также PASS. Подтверждённый разрыв относится к конкретной строке матрицы; остальные 46 отдельно не классифицировались."
reproduction: "После `tools\\build_min.cmd --offline --ci` проверить req_report.json и req_report.md для win-debug-min. Снимок строки теста сохранён в A8-controls.log."
impact: "Отчёт предлагает искать отсутствующую проверку там, где уже есть точный оракул отказа."
fix_direction: "Привязать тест к двум ID строки 65, проверить восстановление связи в отчёте."
```

### A8-010. Минимальный пресет может выбрать иную версию GoogleTest

```yaml
id: "A8-010"
class: "risk"
severity: "low"
confidence: "medium"
category: "maintainability"
location: {"file":"tests/CMakeLists.txt","symbol":"find_package / FetchContent_Declare","lines":"1–13"}
violated: "Риск для воспроизводимости по ТЗ §3.5 и §12.6.8."
expected: "Одинаковый исходный коммит разрешает согласованную версию тестового фреймворка."
actual: "Поиск системного GTest CONFIG идёт без номера версии; только при неудаче выбирается URL релиза 1.17.0. Для архива не указан URL_HASH."
evidence: "Оба текущих min-кэша содержат GTest_DIR-NOTFOUND; в локальном googletest-src/CMakeLists.txt указана версия 1.17.0. Контрольная конфигурация с подготовленным GTest_DIR выбрала пакет 1.18.0 и сгенерировала am_unit_tests (A8-gtest-package.log)."
reproduction: "WSL: python3 -IB .cache/t061/A8-gtest-selection.py. Выбор иной версии воспроизведён. Различие результатов тестов из-за этой замены не воспроизведено: сравнивались конфигурации, а не выполнение тестов на двух версиях."
impact: "Новая машина или другой CMAKE_PREFIX_PATH могут дать другой фреймворк при неизменном пресете."
fix_direction: "Зафиксировать версию для пути find_package и проверять содержимое архивного источника при заполнении кэша."
```

### A8-011. При чтении плана строится невостребованный индекс вложенных архивов

```yaml
id: "A8-011"
class: "recommendation"
severity: "low"
confidence: "high"
category: "maintainability"
location: {"file":"src/services/import/plan.cpp","symbol":"parse_plan_view","lines":"688–714"}
violated: "Обязательство не нарушено; наблюдение о лишней работе."
expected: "Сохранять только те индексы PlanView, которые нужны проверке или исполнению."
actual: "Для каждого вложенного архива вызывается map::emplace. Единственный читатель поля — публичный inline archive_for_entry, вызовов в репозитории нет."
evidence: "include/am/services/import/plan_view.hpp:160–164,181; результат emplace на строке 709 не используется для проверки дубликатов. Исполнитель находит родителя по parent_entry и archive_entries (zip_execution.cpp:74–77,120,235–241)."
reproduction: "`rg -n 'archive_by_entry_|archive_for_entry' src include tests`; A8-references.log. Вход — план с N вложенными архивами, один узел map на каждый уникальный parent_entry. Время и байты не измерялись."
impact: "Каждый разобранный план с вложениями удерживает дополнительный индекс до разрушения представления."
fix_direction: "Проверить внешних потребителей API, затем убрать индекс или материализовать его по необходимости."
```

### A8-012. Схема анализа хранится в двух редактируемых исходниках

```yaml
id: "A8-012"
class: "recommendation"
severity: "low"
confidence: "high"
category: "maintainability"
location: {"file":"src/services/analyze/schema_data.hpp","symbol":"analysis_schema","lines":"3–770"}
violated: "Обязательство не нарушено; дублирование представления опубликованного документа."
expected: "Runtime и тестовый валидатор получают один текст схемы из нормативного файла."
actual: "Служба компилирует полный литерал из schema_data.hpp. Рядом в проекте есть самостоятельный schemas/analysis.v1.schema.json. Расхождение обнаруживает отдельный тест после сборки."
evidence: "src/services/analyze/schema.cpp:8–19 → schema_data.hpp:3–770; tests/unit/test_analyze.cpp:557 проверяет семантическое равенство. Для relations уже используется CMake file(READ) и CMAKE_CONFIGURE_DEPENDS (src/services/CMakeLists.txt:10–15)."
reproduction: "Проследить оба входа проверки на строке 557. Текущая схема согласована по профильному тесту; отдельная ошибка в её содержании не утверждается."
impact: "При сопровождении схемы требуется синхронно редактировать две копии; сборка без тестов использует только заголовок."
fix_direction: "Генерировать литерал при сборке из нормативного JSON по существующему примеру relations, сохранить независимые примеры контракта."
```

### A8-013. AnalyzeReal принимает образец с неверной контрольной суммой

```yaml
id: A8-013
class: defect
severity: medium
confidence: high
category: tests
location: {file: tests/unit/test_analyze_real.cpp, symbol: real, lines: "20–90"}
violated: "tests/real/README.md:3–8 требует GTEST_SKIP при несовпадении SHA-256 с реестром. ADR-0029 п. 4. В матрице, строка 29, четыре AnalyzeReal относятся к подтверждённому срезу."
expected: "Изменение только ожидаемого SHA-256 переводит соответствующий реальный тест в SKIP до анализа."
actual: "Проверяется наличие и размер, затем число объектов, сумма объявленных размеров и неизменность mtime за время чтения. Поле sha256 из записи не читается."
evidence: "Собран исходный tests/unit/test_analyze_real.cpp с отдельным путём реестра и теми же библиотеками linux-cli. Для вызова AnalyzeReal.Rar4 локальный реестр указывает на синтетический tests/fixtures/archives/t044-copy-zip/X.zip с правильными размером и ожидаемой структурой. В реестре 64 нуля, фактический SHA-256 начинается с 9f480e39. Выполнен 1 тест, PASS. В соседнем tests/unit/test_archive_real.cpp:50–59 несовпадение SHA ведёт к пропуску."
reproduction: "В WSL из корня проекта выполнить python3 -IB .cache/t061/A8-registry.py. Команда использует уже собранный linux-cli и ссылку на существующую синтетическую фикстуру. Журнал A8-registry.log."
impact: "Совпадающий по размеру другой образец может быть принят за зарегистрированный. Ошибка иной структуры может быть ошибочно приписана зарегистрированной версии образца."
fix_direction: "Применить общую проверку идентичности томов к AnalyzeReal до запуска анализа и сохранить отдельный случай с неверным SHA."
```

## Запуски и доказательства

| Конфигурация | Команда из корня | Фактический итог |
|---|---|---|
| Windows min, исходный запуск в песочнице | `tools\build_min.cmd --offline --ci` | 188 PASS, 1 FAIL из 189, 47,29 с, exit 8. На строке 58 schema_check получен AttributeError при обращении к jsonschema.Draft202012Validator. [Журнал](A8-win-min.log) |
| Windows min, повтор с доступом к подготовленному pylib | `tools\build_min.cmd --offline --ci` | `100% tests passed, 0 tests failed out of 189`; 189 PASS, 0 SKIP, 78,46 с, exit 0. [Журнал](A8-win-min-retry.log) · [JUnit](A8-win-min.xml) |
| Windows CLI, контракты отказа и комплектность архивного хоста | `ctest --test-dir build/win-cli -R '^(cli_archive_engine\|cli_library_verify_database_pages\|Stores/JobsExecutor.UnknownTypeExceptionAndFailureAreIsolated/.*\|CommandRegistry.GrantedPermissionLevelIsEnforced)$' --output-on-failure` | `100% tests passed, 0 tests failed out of 5`; 5 PASS, 0 SKIP, 3,61 с. [Журнал](A8-win-cli.log) · [JUnit](A8-win-cli.xml) |
| WSL, системные проверки | `bash tools/build_linux.sh cli --offline --ci -LE periodic -R '^(arch_check\|schema_check\|sql_check\|req_report_selftest)$'` | `100% tests passed, 0 tests failed out of 117`; 114 PASS, 3 SKIP, 866,95 с, exit 0. CTest добавил производителей данных schema_check. [Журнал](A8-wsl.log) · [JUnit](A8-wsl.xml) |

В фильтрах CTest символ `|` означает альтернативу. К профильному запуску WSL автоматически присоединились в том числе AnalyzeReal через реестр проекта. В JUnit пропущены ImportScan.RawInvalidNamesArePreservedWhenTheFilesystemRetainsThem и две проверки Windows-атрибута OFFLINE в DiagExport. Общее число обнаруженных тестов в отчёте трассировки WSL — 1158; к результатам запуска относятся только 117 выбранных.

[Перестановка кодов Error](A8-error-contract.log) · [Неприменимая дата](A8-calendar.log) · [Пропуски unittest](A8-import-run.log) · [Реестр с неверным SHA](A8-registry.log) · [Альтернативный пакет GoogleTest](A8-gtest-package.log) · [Обычный вход analyze](A8-analyze.log)

Исходники, контракты, сборочные правила, статусы и тесты репозитория не менялись. `git diff --stat 76e65da75d44dc466b608e3ce5f69c2931f2909f` пуст. Воспроизведения, журналы и отчёт находятся в игнорируемом кэше. Полный независимый Linux/ext4-прогон относится к приёмке. Сеанс A завершён; B1 должен начаться в новом чате с чистым контекстом.

