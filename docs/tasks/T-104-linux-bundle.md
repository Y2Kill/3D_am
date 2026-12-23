# T-104. Переносимый комплект `am-gui` для Linux (проверка на настоящем рабочем столе)

**Исполнение:** по `AGENTS.md` в ветке `codex/T-104`.

**Статус:** done (2026-12-23) · **Веха:** M5 · **Зависит от:** T-066 (Qt в сборке, `deploy_windows.py`, `qt.lock.json`), ADR-0043 (Qt из официальных архивов; на Linux — архив `icu`), ADR-0021 (LGPL — только динамическая компоновка Qt) · **Основание:** решение владельца 2026-12-22

**Модель Codex:** Astra 6.3, High. Новый чат на задачу.

## Зачем

На Linux окно проверялось только без экрана: `offscreen` на сервере и в WSL, один раз Xvfb в спайке S10. На настоящем рабочем столе Linux (Wayland/X11, шрифты, HiDPI, системные диалоги) `am-gui` не запускался ни разу. У владельца на ноутбуке Ubuntu (дуалбут). Для Windows поставку собирает `tools/qt/deploy_windows.py`; для Linux такого нет — сервер собирает только для тестов, а двоичные файлы ссылаются на Qt по абсолютному пути из `.cache/`.

Нужен комплект, который распаковывается в любую папку и запускается без установки и без прав администратора. Он же — основа будущей поставки Linux.

## Решения управляющего

### Р-1. Состав и раскладка

- `tools/qt/deploy_linux.py` — аналог `deploy_windows.py`: собрать, описать, проверить. Вход — `build/linux-gui-release/bin` (или каталог из аргумента), Qt — из `AM_QT_ROOT`/`qt.lock.json` как в сборке.
- Раскладка:
  ```
  am-linux/
    bin/am-gui            bin/am        (CLI тоже в комплекте)
    bin/qt.conf           (Prefix = ..; Plugins = plugins)
    lib/libQt6*.so.6, libicu*.so.73 …
    plugins/platforms/ … plugins/imageformats/ … (по профилю Widgets-only, как Windows)
    share/am/help, translations — если поставляются файлами (сейчас ресурсы встроены — проверить)
    licenses/             (тексты LGPL Qt и сторонних — как в поставке Windows)
  ```
- Поиск библиотек — относительно себя: `RUNPATH` = `$ORIGIN/../lib` у исполняемых файлов и `$ORIGIN` у `.so` в `lib/`, у плагинов — `$ORIGIN/../../lib`. Предпочтительно через CMake (`INSTALL_RPATH`/свойства цели только для Release-пресета GUI) или `patchelf` в скрипте — выбор исполнителя, обоснование в отчёте. Абсолютных путей сборки в `RUNPATH` поставки быть не должно.
- В комплект — только Qt из закреплённого набора и его ICU. Зависимости vcpkg на Linux статические (триплет `x64-linux`) — в `lib/` их нет. Системные библиотеки (glibc, libstdc++, libGL, fontconfig, freetype, X11/xcb, wayland-client) — **не** кладём; список того, что нужно от системы, — в `packaging/linux/README.md` с пакетами Ubuntu.
- Опись `packaging/linux/gui-files.txt` — по аналогии с Windows, сверка строгая.
- Архив: `.cache/gui-deploy/linux/am-linux-<версия>.tar.gz` с правами исполнения; распаковка — `tar xzf`.

### Р-2. Wayland и X11

- Плагин `xcb` — обязательный (работает и в сессии Wayland через XWayland). Начиная с Qt 6.5 ему нужна системная `libxcb-cursor0` — указать в README.
- Плагин `wayland`: если он есть в уже закреплённых архивах (`qtbase`/`qttools`/`icu`) — включить. Если для него нужен новый архив Qt (`qtwayland`) — **Остановка-сверка**: изменение файла-замка Qt согласует управляющий. До решения — только `xcb`.

### Р-3. Проверка `verify`

- `deploy_linux.py --verify` на распакованном архиве: опись совпадает; `ldd` для `bin/*` и каждого плагина не даёт `not found` (кроме системных из README — список разрешённых в скрипте); `readelf -d` не находит абсолютных путей сборки в `RUNPATH`; запуск `bin/am-gui --selftest --config-dir <tmp> -platform offscreen` → строка `selftest=ok …` как у Windows; `bin/am --version` (или эквивалент) — код 0.
- Логику, не зависящую от Linux (разбор вывода `ldd`/`readelf`, сверка описи, сборка `qt.conf`), вынести в функции и покрыть тестами Python на фиктивных данных — они идут и на Windows.

### Р-4. Документация

- `packaging/linux/README.md` (разработческая, русский): сборка, состав, системные пакеты, ограничения.
- Пользовательская справка (`docs/user/gui/`, английский): короткий раздел «Running on Linux» — распаковать, запустить `bin/am-gui`, нужные пакеты. Правило справки — по `AGENTS.md` (`helpTopics`, `gui_help_links`).

## Объём

Разрешено: `tools/qt/deploy_linux.py` (новый), тесты Python к нему, `packaging/linux/` (новый), `CMakePresets.json` (только Release-пресет GUI для Linux, если нужен), CMake-свойства RPATH целей `am-gui`/`am` **только для поставки**, `docs/user/gui/` (раздел), `docs/tasks/README.md` (строка задачи). Код программы (`src/`, `include/`) не меняется; если без этого никак — Остановка-сверка.

## Прогоны — только нужные (решение владельца 2026-12-22)

Задача не трогает код программы, форматы и контракты. Поэтому:

**Исполнитель (Windows, WSL недоступен):**
- тесты Python нового скрипта (`python -I -m pytest …` или `unittest`) — один раз;
- если менялись CMake-файлы или `CMakePresets.json`: `tools\build_min.cmd` (что Windows-конфигурация не сломана) и `tools\build_gui.cmd --ci --offline` + `deploy_windows.py` (что поставка Windows не изменилась);
- `gui_help_links`, если добавлен раздел справки.
- **Не нужны:** полный CLI, `check_skips`, `-L fault`, повторы ×10, полный GUI-набор (если `src/` не менялся).

**Управляющий (приёмка):**
- сервер: Release-сборка `linux-gui`, `deploy_linux.py`, распаковка во временную папку **вне** дерева сборки, `--verify`, selftest `offscreen` и `xcb` под Xvfb (как в S10);
- Windows: `deploy_windows.py` — состав без изменений (если CMake трогался);
- полный CLI и GUI-наборы — **только** если в диффе окажется `src/`/`include/` или общие CMake-настройки целей.

## Критерии приёмки

1. Архив собирается одной командой на сервере; распакованный в произвольную папку — проходит `--verify`.
2. В `RUNPATH` поставки нет абсолютных путей; переименование и перенос папки комплекта не ломают запуск.
3. Опись `packaging/linux/gui-files.txt` строгая; Windows-поставка без изменений.
4. `packaging/linux/README.md` перечисляет системные пакеты Ubuntu; справка — раздел про Linux.
5. Wayland — по Р-2 (включён из закреплённых архивов либо решение в отчёте).

## После приёмки (управляющий, не исполнитель)

- Собрать архив, сгенерировать небольшую тестовую библиотеку (не MyLibrary с NTFS — работа замков на NTFS из Linux не испытана), положить вместе с чек-листом для владельца: сессии Wayland и X11, масштаб, Open Library, меню и доки, F1, правка и запись, путь настроек `~/.config`.
- Проверку на Ubuntu делает владелец (во время дуалбута управляющий недоступен); заметки и снимки — после возвращения в Windows.

## Отчёт исполнителя

Ветка `codex/T-104`, база `f672cd3`. Коммитов нет. Патчи в `.cache/t104/` перечислены в порядке применения.

1. `01-linux-bundle.patch` — скрипт, опись и тексты лицензий.
2. `02-linux-tests.patch` — тесты Python.
3. `03-linux-guide.patch` — инструкция для сборки и раздел пользовательской справки.
4. `04-review.patch` — отчёт и оба статуса.

### Критерии приёмки

1. Для готового Release команда `python3 -I tools/qt/deploy_linux.py` собирает комплект во временной папке, проверяет его и только затем публикует `.cache/gui-deploy/linux/am-linux-0.1.0.tar.gz`. Вход можно заменить через `--bin-dir`. Режим `--verify DIR` проверяет распакованный комплект без обращения к SDK и сборке. Реальный запуск на Linux остаётся на приёмку.
2. Выбран `patchelf`, поскольку установка через CMake не меняет готовые ELF из SDK. В локальном кэше Linux проверены динамические секции 16 файлов Qt, плагинов и ICU. У Qt и плагинов уже есть требуемый `DT_RUNPATH`, у трёх библиотек ICU — `DT_RPATH`. Скрипт меняет только копии двух программ и ICU. `readelf -d` проверяет точный относительный путь каждого ELF, `ldd` — загрузку Qt и ICU из комплекта. Проверка переименования на Linux приведена ниже.
3. В `packaging/linux/gui-files.txt` 66 позиций, включая относительную ссылку `bin/help` на `../share/am/help`. Окно читает файлы именно через `bin/help`, английский перевод встроен в `:/i18n`. В Windows-скрипте и описи текстов лицензий нет. Для Linux включены тексты из `common-licenses`, уведомления Qt из SDK, лицензии компонентов Qt и ICU 73.2 с указанием источников в README и тексты vcpkg. Двоичные зависимости не скачивались. Состав Windows и конфигурация сборки не изменены.
4. В [инструкции Linux](../../packaging/linux/README.md) указаны пакеты Ubuntu 24.04 и ограничения. Раздел [Running on Linux](../user/gui/quick-start.md#running-on-linux) добавлен на существующую страницу Quick start. Переход F1 `openLibrary` по-прежнему ведёт на `gui/quick-start.md#open-a-library`. Нового элемента окна нет, `helpTopics` не требовал изменений.
5. SHA-256 трёх локальных архивов Linux совпали с `qt.lock.json`. В `qtbase` ревизии `6.10.2-0-202601261212` найдены `libqwayland.so`, `libQt6WaylandClient.so.6`, `libxdg-shell.so`, `libbradient.so` и `libqxcb.so`. Они включены в опись. Отдельный архив `qtwayland` не нужен.

### Проверка на Windows

```text
python -I -B tools/qt/test_deploy_linux.py -v
Ran 11 tests in 0.083s
OK

ctest --test-dir build/win-debug -R "^gui_help_links$" --no-tests=error --output-on-failure
1/1 Test #1239: gui_help_links ...................   Passed    0.09 sec
100% tests passed, 0 tests failed out of 1
Total Test time (real) =   0.21 sec
```

Из `build/win-debug/Testing/Temporary/LastTest.log` — `Guide: 21 pages, 0 link errors`. В тестах Python вызовы инструментов Linux, создание символьной ссылки и запуск программ заменены имитациями. Запись и чтение тестового tar.gz выполнены на Windows. Файлы CMake, пресеты и код приложения не менялись, поэтому прогоны Windows-сборок и полных наборов по разделу «Прогоны» не выполнялись.

### Управляющему для приёмки на Linux

Из корня проекта на подготовленном сервере с кэшами vcpkg и установленным SDK. Если в кэше Qt только архивы и колёса, до `--check` выполнить `python3 -I tools/qt/fetch_qt.py --offline`. Цель CLI называется `am_cli`. Используется существующий `linux-cli` с параметрами GUI Release, без хоста 7-Zip. Отдельного пресета `linux-gui` в проекте нет.

```sh
set -eu
export TMPDIR="$PWD/.cache/tmp-linux"
mkdir -p "$TMPDIR"
export VCPKG_ROOT="$PWD/.cache/vcpkg-linux" VCPKG_DISABLE_METRICS=1
export VCPKG_BINARY_SOURCES="clear;files,$PWD/.cache/vcpkg-bin-linux,read"
export X_VCPKG_ASSET_SOURCES="clear;x-azurl,file://$PWD/.cache/vcpkg-assets,,read;x-block-origin"
AM_QT_ROOT="$(python3 -I tools/qt/fetch_qt.py --check)"
export AM_QT_ROOT
cmake --preset linux-cli -B build/linux-gui-release -DCMAKE_BUILD_TYPE=Release \
  -DAM_BUILD_GUI=ON -DAM_BUILD_CLI=ON -DAM_BUILD_TESTS=OFF -DAM_QT_ROOT="$AM_QT_ROOT" \
  -DAM_WITH_ARCHIVE_HOST=OFF -DVCPKG_MANIFEST_FEATURES=images
cmake --build build/linux-gui-release --target am-gui am_cli
python3 -I tools/qt/deploy_linux.py
work="$(mktemp -d "$PWD/.cache/check-linux-XXXXXX")"
tar xzf .cache/gui-deploy/linux/am-linux-0.1.0.tar.gz -C "$work"
bundle="$work/moved bundle"
mv "$work/am-linux" "$bundle"
python3 -I tools/qt/deploy_linux.py --verify "$bundle"
unset LD_LIBRARY_PATH LD_PRELOAD QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH
TMPDIR="$work" xvfb-run -a "$bundle/bin/am-gui" --selftest --config-dir "$work/xcb" -platform xcb
```

`--verify` уже вызывает `bin/am-gui --selftest --config-dir <tmp>/settings -platform offscreen` и `bin/am --version`. Ожидаются `selftest=ok` для offscreen и xcb и нулевые коды завершения. Для проверки Wayland требуется рабочий стол владельца.

### Отклонения

Отклонений от согласованного объёма нет. Linux из песочницы недоступен. Архив приложения, фактические права и ссылки после распаковки, вывод загрузчика и запуск окна на Linux здесь не проверялись.

### Вопросы

#### Сверка

Вопросов нет. Условия остановки по Wayland и необходимости изменения кода приложения не возникли.

## Приёмка (2026-12-23, управляющий)

Принято. Патчи 01–04 — коммиты на `codex/T-104`.

**Проверка управляющего (сервер, Ubuntu 24.04, команды из отчёта исполнителя).** Сборка Release `am-gui` и `am_cli`; `deploy_linux.py` собрал и проверил комплект — архив `am-linux-0.1.0.tar.gz` 47 МБ, распакованный 116 МБ. После распаковки и переименования папки (с пробелом) `--verify` прошёл: `readelf`/`ldd` — Qt и ICU из комплекта, selftest offscreen ok, `am --version` ok. Под Xvfb с `-platform xcb` selftest ok. Python-тесты 11/11 (сервер). Весь цикл — 133 с.

**Замечание.** На сервере нет системного `patchelf`; для проверки взят двоичный файл из инструментов vcpkg (`.cache/vcpkg-linux/downloads/tools/patchelf/…`). В `packaging/linux/README.md` добавлена строка об этом (правка приёмки).

**Обзор кода.** Сборка во временной папке рядом с назначением и перенос готового архива одним `replace`; проверка запускает программы с очищенным окружением (`LD_*`, `QT_*` убраны), поэтому системный Qt не маскирует ошибки. SONAME-ссылки SDK заменены обычными файлами под каждым SONAME — архив без внутренних ссылок, кроме `bin/help`. Замечаний к коду нет.

**×10 нашёл:** не применялось (нет тестов окна).

**Владельцу:** распаковать архив на Ubuntu ноутбука (Wayland и X11), открыть тестовую библиотеку, пройти чек-лист из `packaging/linux/README.md`. Архив — `.cache/gui-deploy/linux/` на сервере; передам по запросу.
