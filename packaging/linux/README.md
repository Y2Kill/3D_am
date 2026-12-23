# Переносимый комплект am для Linux x86-64

Это сборка Widgets для проверки на рабочем столе. Распакуйте архив на файловую систему с поддержкой символьных ссылок и запуска программ. Папку `am-linux` можно переименовать и переносить целиком. Установка Qt и права администратора для запуска не нужны. Настройки по умолчанию остаются в пользовательском профиле. В комплекте нет хоста 7-Zip для RAR/7z.

## Сборка на Ubuntu 24.04

Команды выполняются из корня проекта на подготовленном сервере. Нужны [окружение сборки GUI](../../docs/user/build-gui.md#linux-x86-64), CPython 3.12, `libgl-dev`, `patchelf`, `binutils`, `libc-bin`, `base-files`, `tar`, `gzip` и заполненные кэши Qt и vcpkg. Если системного `patchelf` нет, подходит двоичный файл из инструментов vcpkg: `export PATH="$PWD/.cache/vcpkg-linux/downloads/tools/patchelf/0.19.2-x86_64-linux/bin:$PATH"`. Для проверки X11 нужны также `xvfb` и `xauth`. Сборка использует существующий пресет `linux-cli` с отдельным каталогом и параметрами GUI Release.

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
```

Если SDK ещё не распакован, сначала выполните `python3 -I tools/qt/fetch_qt.py --offline`. Для готовой сборки одна команда собирает, проверяет и публикует архив в `.cache/gui-deploy/linux/`. Версия берётся из `version-semver` в `vcpkg.json`.

```sh
python3 -I tools/qt/deploy_linux.py
```

Вход по умолчанию — `build/linux-gui-release/bin`. Другой каталог можно указать через `--bin-dir DIR`. В нём нужны `am`, `am-gui` и свежий каталог `help`. Скрипт использует `AM_QT_ROOT` или путь по `tools/qt/qt.lock.json`, сверяет выбранные файлы с описью SDK от `fetch_qt.py` и работает только с копиями.

## Состав

- `bin/am-gui`, `bin/am`, `bin/qt.conf`. Перевод `am_gui_en.qm` встроен в программу. Ссылка `bin/help` ведёт на `../share/am/help` со страницами и снимками для F1.
- `lib/` содержит динамические Qt 6.10.2 и ICU 73 из закреплённых архивов. В `plugins/` входят GIF, ICO, JPEG, offscreen, xcb и Wayland с xdg-shell и оформлением окон Bradient. Для обычных окон Widgets достаточно растрового вывода. Дополнительных модулей Qt, QML, отдельного OpenGL-рендерера и системных библиотек в архиве нет.
- `licenses/` содержит LGPL-3, GPL-3 и Apache-2.0 из `/usr/share/common-licenses`, опись Qt с уведомлениями и текстами нестандартных лицензий, [тексты лицензий компонентов Qt](https://github.com/qt/qtbase/tree/v6.10.2/LICENSES) в `Qt.txt`, [лицензию ICU 73.2](https://github.com/unicode-org/icu/blob/release-73-2/icu4c/LICENSE) и файлы `copyright` статических зависимостей из `.cache/vcpkg-installed-linux/x64-linux/share`.
- [Опись](gui-files.txt) перечисляет все файлы и ссылку. При изменении состава справки пересмотрите её вместе с описью. Скрипт задаёт `RUNPATH` через `patchelf` в копиях программ и ICU. У Qt и плагинов он уже правильный. Во всех ELF проверяется точное значение — `$ORIGIN/../lib` для программ, `$ORIGIN` для библиотек и `$ORIGIN/../../lib` для плагинов.

## Системные пакеты Ubuntu 24.04

Нужны совместимые с машиной сборки glibc и libstdc++. Совместимость с более старыми дистрибутивами не проверена.

| Назначение | Пакеты |
| --- | --- |
| Базовые библиотеки, графика и шрифты | `libc6 libstdc++6 libgcc-s1 libglib2.0-0t64 libdbus-1-3 libzstd1 zlib1g libegl1 libgl1 libfontconfig1 libfreetype6 libx11-6 libxkbcommon0 fonts-dejavu-core` |
| Wayland | `libwayland-client0 libwayland-cursor0` |
| X11 и XWayland | `libx11-xcb1 libxkbcommon-x11-0 libxcb1 libxcb-cursor0 libxcb-icccm4 libxcb-util1 libxcb-image0 libxcb-keysyms1 libxcb-randr0 libxcb-render0 libxcb-render-util0 libxcb-shape0 libxcb-shm0 libxcb-sync1 libxcb-xfixes0 libxcb-xkb1` |

Начиная с Qt 6.5 плагину xcb требуется `libxcb-cursor0`. При запуске с `-platform xcb` в сессии Wayland нужен работающий XWayland (пакет `xwayland`). Для проверки собственного плагина Wayland в этой сессии укажите `-platform wayland`.

## Проверка после переноса

Проверяйте только архив собственной сборки. Следующие команды распаковывают версию 0.1.0 вне дерева сборки и меняют имя папки. Для другой версии замените имя архива.

```sh
set -eu
work="$(mktemp -d "$PWD/.cache/check-linux-XXXXXX")"
tar xzf .cache/gui-deploy/linux/am-linux-0.1.0.tar.gz -C "$work"
bundle="$work/moved bundle"
mv "$work/am-linux" "$bundle"
python3 -I tools/qt/deploy_linux.py --verify "$bundle"
unset LD_LIBRARY_PATH LD_PRELOAD QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH
TMPDIR="$work" xvfb-run -a "$bundle/bin/am-gui" --selftest --config-dir "$work/xcb" -platform xcb
```

`--verify` работает без SDK и каталога сборки. Он сверяет опись, ссылку и `qt.conf`, вызывает `readelf -d` для каждого ELF и `ldd` для обеих программ и всех плагинов. Только отсутствие библиотек из строк Wayland и X11 в таблице допускается с предупреждением (`DESKTOP_LIBS`). Без них соответствующая сессия может не запуститься. Проверка загрузки Qt и ICU из комплекта, запуск `am-gui --selftest` на offscreen и `am --version` обязательны. Ожидаются `selftest=ok` и код 0. Проверку настоящей сессии Wayland, масштабирования и диалогов проводят отдельно на рабочем столе.
