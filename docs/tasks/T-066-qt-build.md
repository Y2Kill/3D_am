# T-066. Qt в сборке проекта: файл-замок, получение, каркас `am-gui`, CI

**Исполнение:** по `AGENTS.md` в ветке `codex/T-066`.

**Статус:** ready · **Веха:** M5 · **Основание:** ADR-0043 (источник Qt), ADR-0044 п. 12–13, ADR-0017, ADR-0021; [S10](../../spikes/s10/RESULTS.md); К-85; [M5_plan.md](../plan/M5_plan.md)

**Модель Codex:** GPT-6.2, Medium. Новый чат на задачу.

**Зависит от:** T-062 (папка одна; T-063…T-065 по очереди отчёта 10 идут позже и от T-066 не зависят). Других зависимостей нет.

## Зачем

S10 показал, что официальные двоичные Qt скачиваются за 24 с, а порт vcpkg собирается 45 мин. ADR-0043 выбрала официальные архивы, закреплённые файлом-замком. Теперь это нужно сделать частью сборки проекта: вместо пути `C:/Qt/...` в пресете — Qt, полученный и проверенный скриптом проекта в `.cache/`; каркас `am-gui`, на который лягут задачи M5; задание CI, которое собирает GUI и проверяет поставку.

## Что есть сейчас (сверено управляющим 2026-12-14)

- `CMakePresets.json`, пресет `windows`: `AM_QT_ROOT` = `C:/Qt/6.10.2/msvc2022_64` (путь машины). Пресеты `win-debug`, `win-release`, `win-debug-ai` включают `AM_BUILD_GUI=ON`.
- `src/application/gui/CMakeLists.txt` — заглушка: `find_package(Qt6 6.8 COMPONENTS Widgets OpenGLWidgets)` и сообщение. Исполняемого файла нет.
- Скрипты и свидетельства S10:
  - `spikes/s10/tools/win_run.ps1` (фазы `b-bootstrap`, `b-install`);
  - `spikes/s10/windows/python-requirements.txt` и `python-wheels.json` (24 wheel с SHA-256);
  - `b-sources.json` (архивы Qt 6.10.2 с ревизией и SHA-256 по `download.qt.io`);
  - `runtime-license-inputs.json` (состав поставок);
  - Linux-часть — `spikes/s10/tools/linux_*.sh`.
- CI (`.github/workflows/ci.yml`): 5 заданий, GUI нигде не собирается.

## Решения управляющего

### 1. Файл-замок и получение Qt

- `tools/qt/qt.lock.json`:
  - версия Qt (6.10.2);
  - ревизия архивов;
  - для каждой ОС и kit (`windows`/`win64_msvc2022_64`, `linux`/`linux_gcc_64`) — список архивов (`qtbase`, `qttools`; отдельно `qtdeclarative` с пометкой `lupdate_only`) с именем, размером и SHA-256;
  - версия `aqtinstall`.

  Хеши берутся из `download.qt.io` (официальные `.sha256`) и сверяются с архивами, скачанными при подготовке замка. Источник каждого хеша записывается в отчёт.
- `tools/qt/requirements.txt` — `aqtinstall==3.3.0` и зависимости с `--hash=sha256:...` для обеих ОС (`pip install --require-hashes`). Основа — `spikes/s10/windows/python-requirements.txt`. Wheels под Linux добавляются и проверяются на сервере.
- `tools/qt/fetch_qt.py` (Python 3.10+, запуск `python -I`):
  - создаёт venv `.cache/qt/venv`, ставит зависимости по хешам;
  - скачивает архивы, проверяет каждый по SHA-256 **из замка**, сохраняет в `.cache/qt/archives/`;
  - устанавливает Qt в `.cache/qt/<версия>/<kit>`;
  - печатает путь для `AM_QT_ROOT`;
  - ключи:
    - `--with-lupdate` — дополнительно `qtdeclarative`;
    - `--offline` — установка только из `.cache/qt/archives/`, без сети;
    - `--check` — проверить установленное дерево против замка, не скачивая.

  Несовпадение хеша → отказ с именем архива; установка не начинается. Повторный запуск при готовом дереве ничего не делает и завершается за секунды.
- **Офлайн-повтор — обязательное свойство** (ADR-0043 п. 3, ТЗ 3.5.6). `--offline` при удалённом `.cache/qt/<версия>` и сохранённых архивах восстанавливает дерево, из которого собирается и проходит selftest каркас. Если `aqtinstall` так не умеет, скрипт распаковывает `.7z` сам (через `py7zr` из того же venv) и повторяет правки, которые делает `aqtinstall`: `qt.conf`, пути в `qmake`/`qtpaths` и т. п. Список правок — в отчёт. Деревья после онлайн- и офлайн-установки сравниваются по списку файлов и SHA-256; расхождения перечисляются и объясняются.
- Изменения вне `.cache/` запрещены: ни системных установщиков, ни переменных среды пользователя, ни реестра.

### 2. Пресеты и CMake

- `AM_QT_ROOT` в пресете `windows` → `${sourceDir}/.cache/qt/6.10.2/msvc2022_64`. Аналогично для Linux-пресета с GUI, если он добавляется. Путь в замке и в пресете — из одной версии: тест сверяет их.
- `tools/build_gui.cmd` — по образцу `build_cli.cmd`: вызывает `fetch_qt.py` (если дерево не готово), конфигурирует, собирает и запускает тесты с меткой `gui`.
- Пресеты без GUI (`win-debug-min`, `win-cli`, Linux CLI) от Qt не зависят и собираются как раньше (К-85). Проверка — существующие задания CI без изменений.

### 3. Каркас `am-gui`

- Исполняемый файл `am-gui` (`src/application/gui/`):
  - `QMainWindow`, три `QDockWidget` (навигация, сведения, задания) с пустым содержимым и центральная область-заглушка;
  - строка состояния;
  - главное меню из одного пункта `File → Exit`.
- Ключи:
  - `--version` — та же версия, что у `am`;
  - `--selftest` — создаёт окно, обрабатывает события ~1 с, проверяет, что панели созданы и `.qm` загружен, печатает одну строку `selftest=ok …` и выходит с кодом 0. Работает на `QT_QPA_PLATFORM=offscreen` и на `windows`.
- Зависимость только от `am_application` (ADR-0024) и Qt Widgets. OpenGLWidgets пока не подключается (M6a).
- Переводы: `qt_add_translations` с английским `.ts` (базовые строки), сборка `.qm` через `lrelease`. `lupdate` — отдельная цель, нужен только с `--with-lupdate`.
- Иконка и ресурсы — по минимуму, без сторонних наборов значков (лицензии — отдельно).

### 4. Поставка Windows и проверка состава

- `tools/qt/deploy_windows.py`: `windeployqt` профилем Widgets-only из ADR-0043 п. 6 в каталог `.cache/gui-deploy/<конфигурация>/`, затем `qt.conf`. Профиль — ключи из S10: `--no-compiler-runtime --no-system-d3d-compiler --no-system-dxc-compiler --no-opengl-sw --no-network --skip-plugin-types generic,networkinformation,tls` и `--include-plugins qoffscreen`.
- `packaging/windows/gui-files.txt` — ожидаемый список файлов Release-поставки, без размеров и хешей. Тест сверяет каталог поставки со списком: лишний или недостающий файл — ошибка. Изменения списка проходят приёмку.
- Selftest из каталога поставки: PATH содержит только `Windows\System32`, `QT_PLUGIN_PATH` очищен (как в S10). Режимы `offscreen` и `windows`; на hosted runner — только `offscreen`.
- VC Runtime в поставку не кладётся. Политика prerequisite — задача упаковки (ADR-0043 п. 6).

### 5. Тесты GUI

- Каталог `tests/gui/`, QTest. Цель строится только при `AM_BUILD_GUI=ON`, метка ctest — `gui`.
- Первые тесты:
  - окно создаётся;
  - панели и меню на месте;
  - `--selftest` в отдельном процессе завершается с кодом 0;
  - `--version` совпадает с `am --version`.
- `RecordProperty("req", "K-85")` — где тест проверяет общий API и сборку.
- `tools/ci/check_skips.py` распространяется на задание GUI.

### 6. CI

- Новое задание `win-gui` (windows-latest), рядом с существующими:
  - Qt получает `fetch_qt.py`, кэш `actions/cache` по хешу `qt.lock.json` (кэшируются `.cache/qt/archives` и установленное дерево);
  - сборка пресетом с GUI (Debug);
  - `ctest -L gui`;
  - сборка Release, поставка `deploy_windows.py`, сверка состава, selftest из поставки (`offscreen`).
- `timeout-minutes` — гипотеза с комментарием, как у остальных заданий. После замеров записывается фактическое время.
- **Замеры** (в отчёт и в `docs/architecture/nfr_measurement_plan.md` как измерения без норматива):
  - холодный прогон `win-gui` без кэша Qt и vcpkg (один раз, через сброс ключа кэша);
  - тёплый прогон;
  - доля получения Qt в каждом.
- Linux GUI в CI **не добавляется**: P1 — это Windows GUI (roadmap). Для Linux достаточно `fetch_qt.py` для `linux_gcc_64` и одной сборки `am-gui` с `--selftest` на `offscreen` на Linux-сервере проекта (поручение управляющему: см. «Linux»).

### Linux

Исполнитель готовит Linux-часть замка (хеши архивов `linux_gcc_64`, wheels) и проверяет `fetch_qt.py` в WSL. Сборку `am-gui` и selftest на сервере проекта выполняет управляющий при приёмке: SSH у исполнителя нет. Если в WSL не хватает GL-заголовков или runtime-пакетов xcb, это записывается в отчёт как требование, а не обходится установкой пакетов.

## Результат и критерии приёмки

1. `fetch_qt.py` — онлайн, `--offline` и `--check` на Windows. Отказ при подменённом архиве: тест с испорченной копией в каталоге архивов.
2. `am-gui --selftest` проходит из каталога сборки (Debug и Release) и из каталога поставки (Release, чистый PATH).
3. Состав поставки совпадает с `packaging/windows/gui-files.txt`. В нём нет QtNetwork, компиляторов шейдеров Windows SDK и `opengl32sw`.
4. `win-gui` зелёный в публичном CI. Пропуски проверены `check_skips.py`. Холодный и тёплый прогоны измерены.
5. Остальные пять заданий CI не изменились и зелёные. `win-debug-min` и CLI-сборки не требуют Qt.
6. Обязательные прогоны по `AGENTS.md` и новый `tools\build_gui.cmd`.
7. `docs/research/libraries.md` (строка Qt), `docs/user/` (как собрать GUI), `versioning.md` (если замок вводит версионируемый формат — строка), `nfr_measurement_plan.md` (замеры).

## Файлы

- `tools/qt/qt.lock.json`, `tools/qt/requirements.txt`, `tools/qt/fetch_qt.py`, `tools/qt/deploy_windows.py`.
- `tools/build_gui.cmd`.
- `CMakePresets.json` (только `AM_QT_ROOT` и, при необходимости, новый пресет GUI для CI).
- `src/application/gui/**`, `src/application/CMakeLists.txt` (если нужно).
- `tests/gui/**`, `tests/CMakeLists.txt` (подключение при `AM_BUILD_GUI`).
- `packaging/windows/gui-files.txt`.
- `.github/workflows/ci.yml` (новое задание `win-gui`), `tools/ci/check_skips.py` (если нужно).
- `docs/research/libraries.md`, `docs/user/**`, `docs/architecture/nfr_measurement_plan.md`, `docs/specifications/versioning.md`.
- `docs/tasks/README.md` (статус), этот файл (отчёт).

`spikes/s10/` не меняется: из него только копируются данные.
