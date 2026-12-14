# T-061 · Сеанс A · Инструментальный проход

14 декабря 2026 года. Ветка `codex/T-061`, базовый коммит и HEAD — `76e65da75d44dc466b608e3ce5f69c2931f2909f`. Продолжение сеанса A в новом чате после A1–A6. Все пути к журналам в этом отчёте указаны относительно `.cache/t061/`.

**Одна подтверждённая находка** — дефект теста, `medium`, уверенность `high` (INS-001). ASan дважды зафиксировал чтение из уничтоженного временного объекта при проверке SHA-256. В обоих режимах прошли все 82 теста заданий. UBSan и LeakSanitizer не выдали отдельных сообщений. Подтверждённых гонок в коде проекта в этой выборке — 0. Для реестра сеанса C — **1 defect, 0 risk, 0 recommendation**.

## Результаты двух основных прогонов

| Область | Выбрано в каждом | ASan+UBSan PASS | FAIL | SKIP | TSan PASS | FAIL | SKIP |
|---|---:|---:|---:|---:|---:|---:|---:|
| Задания, их хранилище, журнал и расписание | 82 | 82 | 0 | 0 | 82 | 0 | 0 |
| Импорт, план, ZIP и 3MF | 222 | 169 | 26 | 27 | 163 | 32 | 27 |
| Архивный хост, входной архив, кодировки и тома | 49 | 28 | 21 | 0 | 29 | 20 | 0 |
| **Всего** | **353** | **279** | **47** | **27** | **274** | **52** | **27** |

Оба CTest вернули **8**. Итог ASan+UBSan — `87% tests passed, 47 tests failed out of 353`, 1079,84 с. Итог TSan — `85% tests passed, 52 tests failed out of 353`, 1253,37 с. Имена всех 353 тестов в двух JUnit совпали. Таблица подсчитана по статусам каждого теста. [ASan+UBSan — журнал](asan-ubsan-primary/ctest.log) · [JUnit](asan-ubsan-primary/junit.xml) · [TSan — журнал](tsan-primary/ctest.log) · [JUnit](tsan-primary/junit.xml) · [Статус и причина SKIP по каждому тесту](instrument-cases.tsv)

**Причины FAIL и срабатываний.**

- В обоих режимах штатный лимит адресного пространства помешал инструментированному архивному хосту начать обмен. На каждый режим приходится 74 сообщения дочерних процессов и 46 неуспешных тестов — 15 `ArchiveEngine`, 5 `ArchiveInput` и 26 `ImportArchiveRun`. Один тест может запустить несколько хостов. Три из 26 тестов импорта завершились по `assert` в `nlohmann::json::operator[]` при отсутствии ожидаемого ключа. Все 46 сценариев прошли проверки GoogleTest при повторе со штатным хостом. Ниже приведены оба контроля с инструментированным хостом и результаты повторов.
- В ASan оставшийся FAIL — INS-001. В TSan оставшиеся шесть FAIL — `ImportZipRun`: проверки GoogleTest прошли, но каждый процесс зарегистрировал по два предупреждения о заголовке SQLite WAL. Ещё четыре предупреждения с теми же парами стеков получены в двух контрольных процессах. Для каждого из 16 предупреждений сохранены файл, номер строки, тест, обе функции и смещение в отображённом файле. [Первичная диагностика по файлам](instrument-signals.tsv) · [Разбор каждого предупреждения TSan](instrument-tsan-stacks.tsv)

**Причины SKIP** одинаковы в обоих прогонах. 23 пишущих случая `ImportRun` и `Decisions/ImportRunTrashRetry` требуют проверенного фиксированного тома NTFS. Ещё один `ImportReady` проверяет принудительное завершение процесса на Windows с фиксированным NTFS. Два `ImportRunManifest` измеряют особенности `std::regex` в MSVC. В одном `ImportScan` DrvFS нормализует некорректное имя файла и не сохраняет исходные байты для проверки. [Имена и дословные причины](instrument-cases.tsv)

## Среда и команды

Ubuntu 24.04.4, WSL2 x86-64, ядро `6.18.40.1-microsoft-standard-WSL2`, проект на DrvFS (диск D:), GCC 13.3.0, CMake 3.28.3, Ninja. В обеих сборках использован пресет `linux-cli` (Debug), включены контейнер, архивный хост и обработка изображений. Флаги C, C++ и линковщика заданы в командной строке CMake. Офлайн-зависимости взяты из существующего `.cache/vcpkg-installed-linux`. Отдельная сборка библиотек vcpkg с санитайзерами в этот проход не входила.

Команды для запуска из корня проекта в WSL приведены ниже. Скрипты находятся в кэше вместе с отчётом. [Сборка](instrument-build.sh) · [Запуск CTest](instrument-test.sh)

```bash
bash .cache/t061/instrument-smoke.sh
bash .cache/t061/instrument-build.sh asan-ubsan
bash .cache/t061/instrument-build.sh tsan configure
nice -n 10 bash .cache/t061/instrument-build.sh tsan build
bash .cache/t061/instrument-test.sh asan-ubsan
bash .cache/t061/instrument-test.sh tsan
```

Сборки разнесены по `build-asan-ubsan/` и `build-tsan/`, цель — `am_unit_tests` с её зависимостями, в том числе `am-archive-host` и `am_archive_host_fake`. Для каждого режима указаны `-DCMAKE_C_FLAGS` и `-DCMAKE_CXX_FLAGS` со значением `-fsanitize=<режим> -fno-omit-frame-pointer -fno-pie`, а также `-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=<режим> -no-pie`. Режимы — `address,undefined` и `thread`. [Первая сборка ASan+UBSan](asan-ubsan-initial-build.log) · [Контроль ASan+UBSan и ldd](asan-ubsan-build.log) · [Конфигурация TSan](tsan-configure.log) · [Сборка TSan](tsan-build.log)

После строки `[186/186] Linking CXX executable bin/am_unit_tests` первая оболочка сборки ASan завершилась с `unexpected EOF` и кодом 1. Исполнитель изменил запущенный вспомогательный скрипт в кэше, выделяя фазу конфигурации TSan. Повтор `bash .cache/t061/instrument-build.sh asan-ubsan build` завершился кодом 0 с `ninja: no work to do.` и подтвердил через `ldd` наличие `libasan.so.8` и `libubsan.so.1` в тестовом бинарнике и хосте. В CTest использован этот проверенный бинарник.

### Выбор тестов

Одинаковый фильтр CTest `-R` для обеих сборок охватывает хранилище и исполнителя заданий, обе параметризации исполнителя, восстановление, импорт из каталогов и архивов, план, чтение ZIP, клиент с тестовым хостом и настоящий движок. Запуск — `ctest --test-dir <каталог> -j 2 -R <фильтр> -E 'Real[.]' --no-tests=error --output-on-failure --output-junit <журнал>`.

```text
^(Stores/JobsExecutor|JobsResources|JobContract|JobRecovery|StateJobs|VerifyJob|StorageMedia|CatalogLog|OperationLog|BackupSchedule|Archive(Encoding|Host|Engine|Input)|Volumes|Exclusion|Zip(Input|InputNested|Reader|Probe|Stream)|Import[A-Za-z0-9_]*|Decisions/ImportRunTrashRetry|Project3mf)[.]
```

Прогон использует тестовые данные проекта. Четыре `ImportArchiveReal.*` исключены выражением `-E`. Четыре `ArchiveReal.*` также оставлены за пределами выборки. Эти восемь тестов требуют частной коллекции, её актуальное расположение для прохода не запрашивалось. Они учитываются отдельно от тестов, вернувших SKIP при запуске.

### Контроль запуска TSan

Пустая программа `int main() { return 0; }`, собранная тем же GCC, в обычном режиме получила `FATAL: ThreadSanitizer: unexpected memory mapping` и код 66 в трёх из пяти запусков. С `setarch x86_64 -R` все пять запусков завершились кодом 0. Поэтому обнаружение тестов, CTest и дочерние процессы TSan запускаются с фиксированной раскладкой адресов только для дерева процессов прогона. Системные параметры WSL не менялись. Все пять запусков пустой программы ASan+UBSan прошли в обычной среде. [Команда проверки](instrument-smoke.sh) · [Десять запусков TSan и пять ASan+UBSan](runtime/smoke.log)

### Два контроля архивного хоста

В Linux клиент передаёт дочернему процессу `--memory-bytes`. Значение по умолчанию — 2 ГиБ. Хост устанавливает `RLIMIT_AS` до создания `Host` и отправки первого кадра `hello`. См. `include/am/storage/archive/host_client.hpp:25`, `src/storage/archive/host_process.cpp:318,339–340` и `src/storage/archive/host/main.cpp:814–835` на базовом коммите.

1. При пустом stdin и штатном лимите обычный хост отправил 147 байт (кадр `hello` типа 1, тело 139 байт), завершился кодом 0. Хост ASan+UBSan завершился кодом 1 до первого кадра с `ERROR: Failed to mmap`. Хост TSan завершился кодом 66 до первого кадра с `FATAL: ThreadSanitizer: internal allocator is out of memory trying to allocate 0x48 bytes`. Для наблюдения достаточно запуска процесса без архива. Команда для каждого варианта — `bash .cache/t061/instrument-host-control.sh <baseline|asan-ubsan|tsan>`. [Обычный хост](baseline-host-control/control.log) · [ASan+UBSan](asan-ubsan-host-control/control.log) · [TSan](tsan-host-control/control.log)
2. Для положительного контроля прочитано поле `VmSize` из `/proc/self/status` маленькой программы с тем же санитайзером. В отдельном запуске только на двух известных синтетических архивах лимит дочернего хоста установлен равным измеренному виртуальному размеру плюс штатные 2 ГиБ. Оба инструментированных хоста прошли `hello → open → extract → close` для `rar5` и `7z-solid`. Каждый раз из движка получен `model.stl` длиной 16 384 байта, SHA-256 совпал с `tests/fixtures/archives/cases.json`, код хоста 0, stderr пуст. Команда — `python3 -B .cache/t061/instrument-fixture-control.py <asan-ubsan|tsan>`. [Проверка данных](instrument-fixture-control.py) · [ASan+UBSan](asan-ubsan-fixture-control.log) · [TSan](tsan-fixture-control.log)

При интерпретации сообщений `Failed to mmap` и `internal allocator is out of memory` как дефектов продукта вывод — **ложное срабатывание**. Отказ реален в инструментированном процессе со штатным `RLIMIT_AS`; его причина подтверждена пустым вводом и отдельной проверкой с учётом виртуального резерва. В основных тестах действует штатный лимит. Четыре дополнительных извлечения учитываются отдельно от CTest. Эти проверки подтверждают чтение двух корректных архивов инструментированным хостом; покрытие остальных внутренних путей хоста в этом режиме ограничено.

### Контроль клиента со штатным хостом

Для повтора использован тот же исполняемый файл `am_unit_tests` (жёсткая ссылка в отдельном каталоге). Только путь к соседнему `am-archive-host` в этом каталоге ведёт к обычной сборке `build/linux-cli/bin/`. Рабочие каталоги и фильтры отдельных тестов взяты из CTest. Каждый тест запускается отдельным процессом, с исходными параметрами санитайзера и отдельными файлами диагностики. Проход этого контроля подтверждает работу инструментированного клиента при доступном движке. [Скрипт](instrument-client-control.py)

Для ASan+UBSan команда `python3 -B .cache/t061/instrument-client-control.py asan-ubsan` повторила все 47 первичных FAIL. В 46 случаях GoogleTest подтвердил PASS. Оставшийся тест повторно выдал тот же `stack-use-after-scope` на строке 182. [Все 47 результатов и команд](asan-ubsan-client-control/results.json) · [Повторный стек](asan-ubsan-client-control/020/asan.am_unit_tests.5449)

Для TSan команда `python3 -B .cache/t061/instrument-client-control.py tsan host-cases` повторила 46 неуспешных архивных сценариев. Проверки GoogleTest прошли во всех 46. У 44 процессов код 0. В двух случаях процесс вернул 66 после успешных проверок из-за обращений SQLite к заголовку WAL, разобранных ниже. Это `ImportArchiveRun.HostNestedPreserveAndExcludeNeverCreateExtractedChildObjects` и `ImportArchiveRun.SelectedVolumeRootsUseOneSetObjectAndNoExtraStoragePrefix`. [Все 46 результатов и команд](tsan-client-control/results.json) · [Первый стек](tsan-client-control/031/tsan.am_unit_tests.7675)

### Предупреждения TSan о заголовке SQLite WAL

В стеках с адресами `state.sqlite-shm+0x30` и `state.sqlite-shm+0x0` один поток публикует заголовок через `walIndexWriteHdr`, другой читает его через `walIndexTryHdr` или проверяет снимок через `walTryBeginRead`. В памяти отображён служебный файл SQLite. Например, при записи журнала ассета и одновременном чтении очереди TSan сообщил `Write of size 8 … by thread T2` и `Previous read of size 8 … by main thread`. [Исходный стек](tsan-primary/diag/tsan.am_unit_tests.6144)

Сверено с поставленной SQLite 3.53.4 (vcpkg, port-version 2). Писатель записывает две копии заголовка в обратном порядке с барьером между записями. Читатель считывает обе копии с барьером и отвергает несовпадающие копии и неверную контрольную сумму. При дополнительной проверке живого заголовка расхождение приводит к `WAL_RETRY`. Авторы SQLite указывают на возможное ложное срабатывание TSan именно для такого доступа (`tag-20200519-1`). В локальном `.cache/vcpkg-linux/buildtrees/sqlite3/src/nf-3530400-891c4575fa.clean/sqlite3.c` это строки 68461–68472, 70117–70146 и 70778–70784. **Вывод для этих пар — ложное срабатывание при поиске гонок проекта.** При разборе сверены обе стороны каждого предупреждения и смещение в `-shm`. Подавления TSan не применялись. [Стеки по тестам, файлам и строкам](instrument-tsan-stacks.tsv)

## Находки

### INS-001 · Проверка SHA-256 читает уничтоженный временный объект

```yaml
id: INS-001
class: defect
severity: medium
confidence: high
category: tests
location: {file: tests/unit/test_archive_input.cpp, symbol: ArchiveInput.ExistingZipOpeningStreamsVerifiedBytesWithTheSameBudget, lines: 175-183}
violated: "T-061 §2, SC-4 и K-37 в проверяемом тесте. В C++20 объект должен быть жив при чтении его подэлемента."
expected: "Проверка сравнивает SHA-256 с ожидаемым значением, пока результат verification() жив."
actual: "verification() возвращает std::optional<EntryVerification> по значению. Цикл получает ссылку на массив байтов через операторы разыменования временных optional. До чтения первого байта временный результат уже уничтожен."
evidence: "ERROR: AddressSanitizer: stack-use-after-scope; READ of size 1; #0 TestBody tests/unit/test_archive_input.cpp:182. Для срабатывания достаточно штатного unit-теста, который успевает прочитать и сравнить содержимое ZIP."
reproduction: "Из корня проекта в WSL запустить .cache/t061/build-asan-ubsan/bin/am_unit_tests --gtest_filter=ArchiveInput.ExistingZipOpeningStreamsVerifiedBytesWithTheSameBudget"
impact: "Проверка контрольной суммы имеет неопределённое поведение и падает под ASan. Стек ведёт в код теста."
fix_direction: "Сохранить результат verification() в локальной переменной и проверять наличие и байты SHA-256 через неё."
```

Сигнатура метода указана в `include/am/storage/archive/zip_input.hpp:94`, возврат по значению — в `src/storage/archive/zip_input.cpp:501`. [Первичный стек ASan](asan-ubsan-primary/diag/asan.am_unit_tests.3139)

## Вопросы

### Сверка

Для сборки и запуска достаточно флагов командной строки и существующих офлайн-зависимостей. Уточнений постановки для инструментального прохода не требуется.

Инструментальный проход завершён перед A7. Отчёт и материалы проверки сохранены в кэше. Коммитов в этом проходе нет. Следующий этап — A7 «Контракты CLI и документов».
