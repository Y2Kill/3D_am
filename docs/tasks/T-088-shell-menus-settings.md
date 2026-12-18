# T-088. Оболочка окна: контекстные меню по месту, меню View, окно настроек, без консоли

**Исполнение:** по `AGENTS.md` в ветке `codex/T-088`.

**Статус:** done (принята 2026-12-18) · **Веха:** M5 · **Зависит от:** T-070 · **Основание:** наблюдения владельца по сборке T-070 (2026-12-18); правила `docs/plan/M5_plan.md` — «Контекстные меню» и «Решения по интерфейсу сверяются с похожими программами»; ADR-0044 пп. 7, 8, 12; ТЗ §10.9; К-67

**Модель Codex:** Astra 6.3, High (GUI с логикой реестра). Новый чат на задачу; модель внутри задачи не менять.

**До:** T-087, T-071.

## Зачем

Владелец посмотрел Release-сборку T-070 и отметил четыре вещи, которые относятся к оболочке, а не к каталогу. Они собраны в одну небольшую задачу, чтобы T-071 осталась про каталог и замер скорости, а оболочка была упорядочена до того, как задачи M5 начнут добавлять в неё свои места и команды.

В сверке исполнитель по каждому пункту приводит, как это сделано в 3–5 похожих программах, если решение ниже это не содержит (правило `M5_plan.md`).

## Решения управляющего

### Р-1. Контекстные меню по месту вызова (правило `M5_plan.md`, раздел «Контекстные меню»)

Наблюдение владельца: контекстные меню панелей показывают все глобальные команды окна (выход, тема, палитра, рабочие пространства) без группировки и не зависят от места вызова — панели получают контекст `global` (С-8 T-070).

- Для каждого места вызова GUI-адаптер реестра задаёт список групп и их порядок (по `group`/ID команды), разделители между группами. `contracts::Command` не меняется. Место вызова — отдельное понятие адаптера (например, `catalog.item`, `catalog.empty`, `panel.navigation`, `panel.details`, `panel.jobs`); список мест расширяется следующими задачами.
- **Navigation, Details, Jobs:** команды уровня приложения из их меню убрать. Пока у панелей нет своих объектов, контекстное меню — только стандартное меню Qt над заголовком панели (видимость панелей) или ничего; своё содержимое добавят T-072/T-073/T-074.
- Команды уровня приложения (`file.exit`, `help.about`, `theme.*`, палитра, клавиши, настройки, `workspace.*`) не попадают ни в одно контекстное меню.
- Тест: для каждого места — состав и порядок пунктов; ни одной команды уровня приложения; команда с новым контекстом появляется только в своём месте. Снимки меню — в `.cache/t088/`.

### Р-2. Без консольного окна в Windows (наблюдение владельца по T-070)

`am-gui` собирается как консольное приложение (в `src/application/gui/CMakeLists.txt` нет `WIN32_EXECUTABLE`), поэтому при запуске Release открывается окно консоли. Недосмотр управляющего с T-066.

- В Windows `am-gui` — приложение подсистемы GUI (`WIN32_EXECUTABLE`); консоль при обычном запуске не открывается.
- `--selftest`, `--version`, `--measure` и сообщения об ошибках разбора аргументов по-прежнему доступны: если стандартный вывод перенаправлен (канал или файл — тесты, CI, `deploy_windows.py`), пишут туда; при запуске из консоли без перенаправления — подключаются к консоли родителя (`AttachConsole(ATTACH_PARENT_PROCESS)`); без консоли и без перенаправления — ничего не открывают.
- Тесты: прежние проверки selftest (`tests/gui`, `check_qt_restore.py`, `deploy_windows.py verify`) читают вывод без изменений; новая проверка — подсистема PE собранного `am-gui.exe` равна GUI (2), а не CUI (3) (чтение заголовка PE в Python). Ручная проверка — запуск двойным щелчком, без консоли; результат — в отчёт.

### Р-3. Окно настроек (наблюдение владельца по T-070)

Настройка клавиш сейчас в меню Tools. По сложившейся практике (VS Code — File → Preferences, JetBrains — File → Settings → Keymap, Qt Creator и Blender — Edit → Preferences) она часть настроек, а Tools — действия над данными (позже: проверка библиотеки, перестроение индекса, экспорт диагностики).

- Команда **File → Settings…** (`QKeySequence::Preferences`, на Windows — предложить `Ctrl+,`; проверить отсутствие конфликтов умолчаний) открывает одно окно настроек со списком страниц слева.
- Страницы этой задачи: **Appearance** (тема — то же значение `ui.toml`, что и View → Theme) и **Keyboard** (существующий диалог клавиш T-070 как страница, без второй реализации). Страницы добавляют позже T-076 (Libraries), T-087/ADR-0045 (кэш и ресурсы) — окно строится так, чтобы страница добавлялась одним классом.
- Меню: «Keyboard Shortcuts…» уходит из Tools (команда остаётся в реестре и палитре, открывает окно настроек на странице Keyboard); «Command Palette…» — в View. Если Tools остаётся пустым — меню не показывается (пустые меню не выводить).
- В безопасном режиме окно настроек открывается, но изменения не сохраняются (как рабочие пространства в Р-9 T-070) — с пояснением в окне.
- Тест: команда открывает окно на нужной странице; изменение темы на странице Appearance и через View → Theme дают одно значение; страница Keyboard работает как диалог T-070 (существующие тесты переводятся на неё); пустое меню не показывается. Снимок окна настроек — в `.cache/t088/`.

### Р-4. Структура меню View (наблюдение владельца по T-070)

Сверка с другими программами: Visual Studio — View → Toolbars ▸; JetBrains — View → Tool Windows ▸, View → Appearance ▸ Toolbar; Qt Creator — View → Views ▸; Krita — Settings → Dockers ▸ и Toolbars Shown ▸; Photoshop, Lightroom — Window → панели. Общее: панели — отдельным подменю, панели инструментов — своим, даже если панель одна.

```
View
  Panels      ▸  Navigation / Details / Jobs (и будущие панели)
  Toolbars    ▸  Main Toolbar
  ─────────
  Command Palette…        (из Tools, Р-3)
  Show Pending Decisions
  ─────────
  Theme       ▸  System / Light / Dark
```

- Механизм прежний: пути `group` команд реестра (`View/Panels`, `View/Toolbars`, `View/Theme`) и разделители между группами в адаптере (тот же механизм, что для контекстных меню Р-1). Порядок групп задаётся в адаптере, а не порядком регистрации.
- Пути в палитре и диалоге клавиш — в том же виде («View / Panels / Details»).
- Тест: состав и порядок меню View; новая панель, зарегистрированная командой с группой `View/Panels`, появляется в подменю без правки кода меню. Снимок раскрытого меню — в `.cache/t088/`.

## Критерии приёмки

1. Контекстные меню по месту вызова, группы с разделителями, без команд уровня приложения (Р-1).
2. `am-gui` в Windows — подсистема GUI, без консольного окна; вывод `--selftest`/`--version` доступен при перенаправлении и из консоли родителя (Р-2).
3. Окно настроек File → Settings… со страницами Appearance и Keyboard; «Keyboard Shortcuts…» ушла из Tools; пустые меню не показываются (Р-3).
4. Меню View по Р-4.
5. Существующие тесты GUI T-070 проходят (переведены на новые пути меню и страницу Keyboard там, где нужно); новые случаи Р-1…Р-4; снимки в `.cache/t088/`.
6. Тесты GUI на `offscreen` в Windows (CI `win-gui`) и Linux-сборке с GUI; случай темы на платформе `windows` (T-070 Д-3) проходит; К-134 (`gui_lupdate` по правилу С-2 T-070).
7. Полные `tools\build_min.cmd --ci`, `tools\build_cli.cmd --ci -LE periodic`, `tools\build_gui.cmd --ci --with-lupdate` (Debug и Release); `arch_check`.
8. Матрица: К-67 — уточнение проверок.

## Файлы

- `src/application/gui/**`, `src/application/gui/i18n/am_gui_en.ts`;
- `src/application/gui/CMakeLists.txt` — `WIN32_EXECUTABLE` и подключение файлов;
- `tools/qt/deploy_windows.py`, `tests/gui/check_qt_restore.py` — только если чтение вывода selftest требует правки (Р-2);
- `tests/gui/**`;
- `docs/specifications/user_config.md` — только если окно настроек добавляет ключ (черновик исполнителя);
- `docs/plan/acceptance_matrix.md`;
- отчёт — в этом файле.

Не менять: ядро, `contracts/**`, CI-файлы, файл-замок и модули Qt.

## Остановки-сверки

- нужна правка `contracts::Command` или `CommandRegistry` сверх регистрации команд;
- нужен модуль Qt сверх Widgets/Core/Gui/Test/LinguistTools;
- подсистема GUI ломает чтение вывода selftest так, что без правки CI не обойтись.

## Отчёт исполнителя

### Вопросы

#### Сверка

1. **Р-2, критерий 2. Что сохраняем при переходе на подсистему GUI?** Требуется сохранить вывод `--measure` → в `src/application/gui/main.cpp` такого режима нет. Есть `--version`, `--selftest` и ошибка отсутствующего значения `--config-dir` (stderr, код 2). `tests/gui/measure_startup.py` извлекает `show_us` и `library_us` из selftest. В [T-071 Р-6](T-071-catalog-view.md) выбор между `--measure <scenario>` и отдельной тестовой программой ещё открыт → предлагаю оставить выбор и реализацию замера в T-071. В T-088 подготовить общую настройку stdout и stderr до разбора аргументов и проверить существующие режимы, в том числе перенаправление каждого потока отдельно. Заглушку `--measure` не добавлять.
2. **Р-1, критерии 1 и 5. Как проверить новое место?** Нужно показать команду с новым контекстом только в своём меню → в `include/am/contracts/command.hpp` нет контекстов панелей. В `src/application/gui/commands.cpp` метод `refresh()` разрешает только `global` и при открытой библиотеке `library`. В `tests/gui/test_gui.cpp::registry()` команда `test.extra` с неявным `global` обязана появиться в Navigation, что противоречит Р-1. Реальные места каталога заведёт T-071 Р-9 → предлагаю сохранить проверку `test.extra` в главном меню и палитре, проверить её отсутствие на всех трёх панелях. Для положительного случая и снимка использовать тестовое место с контекстом `asset`, группами и разделителями в GUI-адаптере. В пустых панелях меню не выводить. Контракт и реестр не менять.
3. **Р-3, критерии 3 и 5. Безопасный режим.** Окно открывается без сохранения изменений → в `commands.cpp` обработчики `theme.*` и `shortcutDialog()` сохраняют изменения и при `options.safe`, если `Settings::canSave()` разрешает запись. В `window.cpp` метод `save()` также не проверяет режим. В `tests/gui/test_gui.cpp::safeMode()` снимок настроек сверяется без вызова этих команд → предлагаю открывать обе страницы для просмотра с пояснением и отключённым редактированием по образцу рабочих пространств T-070, отключать также смену темы через View. Проверить неизменность файлов при обоих путях вызова. Если в безопасном режиме нужны изменения до конца сеанса, это другой сценарий.

**Остальная сверка.** Р-3 и Р-4 → в `commands.cpp` путь меню строится из переведённой группы с мнемоникой `&View`, все команды автоматически попадают в меню. Идентификаторы служат ключами в `keybindings.toml` → сохранить `tools.palette` и `tools.shortcuts`, показывать вторую только в палитре и списке клавиш с путём через File / Settings. При сортировке групп учитывать написание с `&` и без него, чтобы новая команда `View/Panels` попадала в то же подменю. В `test_gui.cpp::shortcuts()` перенести Assign/Reset/Save на Keyboard, дополнить проверку `View / Theme / Dark` путями панелей и панели инструментов. Среди текущих умолчаний `Ctrl+,` нет.

В `tools/qt/deploy_windows.py` проверку выполняет функция `verify(stage, offscreen_only)` при запуске скрипта, отдельной подкоманды `verify` нет. Вывод selftest в ней, `tests/gui/check_qt_restore.py`, `selftest()` и `portable()`, а также побайтовое сравнение `version()` сохраняют прежние ожидания. Тест PE можно зарегистрировать в `tests/gui/CMakeLists.txt`. Изменений вне разрешённых файлов, новых модулей Qt, ключей настроек, правок CI, `tests/ci_allowed_skips.json`, схем, корпуса или golden не требуется по результатам чтения. Противоречий с ADR и опубликованными форматами не обнаружено.

#### Сравнение интерфейсов

- **Р-1.** [VS Code](https://code.visualstudio.com/api/references/contribution-points#contributes.menus) разделяет меню проводника и элемента дерева, задаёт условия видимости и порядок групп. [IntelliJ IDEA](https://www.jetbrains.com/help/idea/project-tool-window.html) различает меню заголовка и узлов Project. [digiKam](https://docs.digikam.org/en/left_sidebar/labels_view.html) предлагает присвоить оценку и метку на миниатюре. Для пустых панелей без предметных действий подходит отсутствие меню. Для объектов нужен явный список групп по месту.
- **Р-2.** В Windows [Blender](https://docs.blender.org/manual/en/latest/advanced/command_line/launch/windows.html) скрывает консоль после запуска и позволяет вернуть её через Window. [LibreOffice](https://help.libreoffice.org/latest/en-US/text/shared/guide/start_parameters.html) разделяет запуск через `soffice.exe` и `soffice.com`. В [описании разработчиков Inkscape](https://lists.inkscape.org/hyperkitty/list/inkscape-devel%40lists.inkscape.org/thread/XKJX2Y3646YDM7APA3IUTECSK22F6E3K/) консольный помощник `inkscape.com` передаёт потоки GUI. Решение Р-2 сохраняет один исполняемый файл и исключает появление консоли даже на время запуска.
- **Р-3 и Р-4.** Сравнения приведены в постановке. Единое окно сохраняет прямой доступ к Keyboard из палитры. Раздельные подменю View позволяют добавлять панели без изменения порядка остальных групп.

### Итог сверки 2026-12-18

Ветка `codex/T-088`, база `main` (`a949ef6`), коммит `docs(T-088): record shell preflight questions for review`. Ветка создана напрямую командой `git switch -c codex/T-088 main`, поскольку `main` занята в рабочем дереве `.cache/wt-s1`.

Остановка по пп. 2 и 4 AGENTS.md до первой правки кода. Критерии 1–6 и 8 ожидают решения по сверке. По критерию 7 выполнена только базовая проверка исходного состояния на Windows, без загрузки зависимостей. CLI, GUI, WSL и ручная проверка запуска не выполнялись.

- `tools\build_min.cmd --ci --offline` в песочнице — `99% tests passed, 1 tests failed out of 199`. 198 PASS, 1 FAIL. В `schema_check` возник `AttributeError: module 'jsonschema' has no attribute 'Draft202012Validator'`.
- Повтор той же команды с доступом к `.cache/pylib` — `100% tests passed, 0 tests failed out of 199`, `Total Test time (real) = 53.73 sec`. 199 PASS, 0 FAIL, включая `arch_check` и `schema_check`.

## Решения управляющего по сверке (2026-12-18)

- **С-1 (принято).** `--measure` в T-088 не добавлять, заглушек не делать. T-088 готовит общую настройку stdout/stderr до разбора аргументов для подсистемы GUI и проверяет существующие режимы (`--version`, `--selftest`, ошибка `--config-dir` с кодом 2), включая перенаправление каждого потока по отдельности и запуск из консоли родителя. Режим замера T-071 будет пользоваться этой же настройкой — управляющий допишет это в T-071 Р-6.
- **С-2 (принято).** `test.extra` (контекст `global`) — проверка в главном меню и палитре и **отсутствия** во всех трёх панелях. Положительный случай нового места и снимок — тестовое место с контекстом `asset`, группами и разделителями в GUI-адаптере (регистрируется только тестом). Пустые панели контекстного меню не выводят. Контракт и реестр не меняются.
- **С-3 (принято).** В безопасном режиме окно настроек открывается для просмотра: обе страницы с пояснением «Safe mode: settings are read-only», редактирование и «Save» отключены. Смена темы через View → Theme тоже недоступна (предикат доступности, пояснение в подсказке). Тест — неизменность файлов каталога настроек при попытке обоих путей. Изменения «до конца сеанса без сохранения» — не делать.
- **С-4 (принято, «Остальная сверка»).** ID команд — ключи `keybindings.toml`, поэтому `tools.palette` и `tools.shortcuts` сохраняются; меняются только пути групп. Сортировка групп учитывает написание с `&` и без него. Перенос проверок `shortcuts()` на страницу Keyboard и тест PE в `tests/gui/CMakeLists.txt` — как предложено.

## Отчёт исполнителя по реализации (2026-12-18)

Ветка `codex/T-088` от `main` (`a949ef6`). Сверка — `230a027`, решения управляющего — `ab0ac8d`, реализация, тесты и матрица — `51cc513`. Коммит отчёта и статуса — `docs(T-088): report implementation and verification for review`.

### Критерии приёмки

| № | Результат |
|---|---|
| 1 | `MenuPlace` задаёт контекст и упорядоченные группы или ID. Адаптер берёт команды из реестра и разделяет непустые группы. Действия окна исключены. У Navigation, Details и Jobs меню нет. В `gui_registry` глобальная `test.extra` остаётся в главном меню и палитре. В `gui_contextMenus` реальное событие открывает меню тестового объекта. Проверены порядок, разделители, выполнение Copy ID и изоляция контекста `file`. |
| 2 | У `am-gui.exe` подсистема PE GUI (2). До разбора аргументов приложение сохраняет перенаправленные потоки, для остальных использует консоль родителя, если она есть. Новую консоль не создаёт. `gui_windowsOutput` проверяет заголовок PE, `--version`, `--selftest`, ошибку `--config-dir` с кодом 2, отдельные каналы и файлы stdout/stderr, запуск без консоли и чтение экрана отдельной родительской консоли. По С-1 режим `--measure` остаётся T-071. |
| 3 | File → Settings… открывает Appearance. В Windows назначено `Ctrl+,`, на остальных платформах — `QKeySequence::Preferences`. Конфликтов умолчаний нет. Keyboard Shortcuts… в палитре открывает Keyboard в том же окне. Обе страницы — отдельные классы. Выбор темы использует команды View → Theme и `ui.toml`, клавиши сохраняются в `keybindings.toml`. Проверены Save, Cancel, переназначение, конфликт и Reset. В безопасном режиме обе страницы доступны для чтения, Save и смена темы в меню отключены с пояснением. Проверена неизменность файлов. Пустого Tools нет. |
| 4 | View содержит Panels и Toolbars, затем Command Palette… и Show Pending Decisions, затем Theme. Порядок задан адаптером, разделители строит та же функция, что в контекстных меню. `gui_viewMenu` проверяет все подменю и дополнительную команду Preview с путём `View/Panels` без мнемоники. В палитре и Keyboard пути совпадают. ID `tools.palette` и `tools.shortcuts` и прежний порядок кнопок панели инструментов сохранены. |
| 5 | Прежние случаи T-070 обновлены и пройдены. Снимки проверены в `.cache/t088/` — `asset.png`, `view.png`, `panels.png`, `appearance.png`, `keyboard.png`, `safe-settings.png`. Снимки Linux находятся в подкаталоге `linux/`. |
| 6 | Windows Debug и Release — Qt offscreen, отдельный `gui_windowsTheme` на платформе windows и `gui_lupdate`. Каталог — 92 сообщения, `Generated 92 translation(s) (92 finished and 0 unfinished)`. В WSL пройдены 17 случаев Qt offscreen. Условия сборки ниже. |
| 7 | Результаты обязательных прогонов и `arch_check` приведены ниже. |
| 8 | Строка К-67 в `docs/plan/acceptance_matrix.md` дополнена проверками оболочки. Статус частичного соответствия сохранён до подключения плагинов. |

### Запуск и тесты

Ручная проверка Windows через Проводник выполнена двойным щелчком по `.cache/t088/launch/am-gui.exe` с `portable.flag`. SHA-256 итогового exe совпал с `.cache/gui-deploy/Release/am-gui.exe` (`D3DAB49B3ACA7C21702C62F5F2185DD6C98C95D0F78469606F55D4BFEC21F948`). Появилось только окно Asset catalog, без консоли. Проверены View и порядок кнопок. На первом прогоне проверены также открытие Settings через `Ctrl+,` и переход на Keyboard в системной тёмной теме. После первого прогона восстановлен прежний порядок кнопок панели инструментов и добавлена его проверка.

| Среда и команда | Итог |
|---|---|
| Windows, `tools\build_min.cmd --ci --offline -j 3` | `100% tests passed, 0 tests failed out of 199`. 199 PASS, 0 FAIL, включая `arch_check` и `schema_check`. `Total Test time (real) = 42.71 sec` |
| Windows, `tools\build_cli.cmd --ci --offline -LE periodic -j 4` | `100% tests passed, 0 tests failed out of 1281`. 1280 PASS, 1 SKIP (`import_corpus.ch-links`), 0 FAIL. `Total Test time (real) = 1703.93 sec` |
| Windows Debug, `tools\build_gui.cmd --ci --offline --with-lupdate` | `100% tests passed, 0 tests failed out of 21`. 21 PASS, 0 FAIL. `Total Test time (real) = 42.55 sec` |
| Windows Release, `tools\build_gui.cmd --ci --offline --with-lupdate --release` | `100% tests passed, 0 tests failed out of 21`. 21 PASS, 0 FAIL. `Total Test time (real) = 16.38 sec`. Опись и selftest поставки прошли, `selftest=ok panels=3 qm_loaded=1 menu=1 config=1 indicator=1 source=explicit` |
| Windows Release, MSVC, `ctest --test-dir build/win-gui-release --no-tests=error --output-on-failure -R "^arch_check$"` | `100% tests passed, 0 tests failed out of 1`. 1 PASS, 0 FAIL. `Total Test time (real) = 9.65 sec` |
| Windows, `win-debug-min` с GUI без CLI и контейнера, `ctest --test-dir .cache/t088/basic -L gui --output-on-failure` | `100% tests passed, 0 tests failed out of 4`. 4 PASS, 0 FAIL. `Total Test time (real) = 7.96 sec` |
| Windows, `tests/gui/check_qt_restore.py` с локальным кэшем | `sdk: 4896 identical files, selftest=ok` и `sdk-and-venv: 4896 identical files, selftest=ok`. Для первой установки обёртка передала в `fetch` копии локальных архивов и колёс с `offline=True`. Оба восстановления и проверки вывода выполнены исходным скриптом. |
| WSL Ubuntu, `bash tools/build_linux.sh cli --offline --ci -R '^(CommandRegistry[.]\|arch_check$\|message_catalog_check$)' -j 2` | `100% tests passed, 0 tests failed out of 8`. 8 PASS, 0 FAIL. `Total Test time (real) = 66.95 sec` |
| WSL Ubuntu, `bash .cache/t088/linux-gui.sh` | 17 отдельных запусков `am_gui_tests` с `QT_QPA_PLATFORM=offscreen`, включая selftest и version. 17 PASS, 0 FAIL. В каждом `Totals: 3 passed, 0 failed, 0 skipped, 0 blacklisted` с учётом инициализации и завершения. |

`tools/ci/check_skips.py` по JUnit — `Skip check win-gui: 0 skipped; 0 unexpected` для двух конфигураций вместе. Для CLI получено `Skip check win-cli: 1 skipped; 0 unexpected`. Пропуск `import_corpus.ch-links` разрешён в `tests/ci_allowed_skips.json` из-за прав на создание символьных ссылок в Windows.

### Отклонения и вопросы

- Сборки использовали локальные кэши. В WSL нет заголовка `GL/gl.h` для WrapOpenGL и `libQt6Qml.so.6` для Linux lupdate. Дополнительная проверка GUI выполнена прямой сборкой тех же исходников через GCC, moc, lrelease и rcc из локального окружения с Qt 6.10.2 и библиотеками `linux-cli`. Штатная CMake-сборка Linux GUI с `--with-lupdate` на сервере остаётся в приёмке управляющего по README. Удалённое задание GitHub Actions не запускалось.
- При отладке исправлены неоднозначный вызов `mapToGlobal` в тесте и открытие `CONOUT$` для чтения через WinAPI. Отдельный запуск `arch_check` вне среды MSVC не нашёл Ninja. Повтор с `vcvars64.bat` прошёл. В дополнительную команду GCC после первой попытки добавлен штатный путь к заголовкам vcpkg.
- Новых вопросов нет. Формат настроек, ядро, контракты, реестр, модули Qt и CI не менялись.

## Приёмка управляющего (2026-12-18)

**Итог: принята.** Слияние `codex/T-088` в `main` — после собственных прогонов. Владелец посмотрел Release-сборку: внесённые изменения работают (полной проверки не делал).

### Прогоны управляющего

| Где | Команда | Итог |
|---|---|---|
| Windows | `tools\build_min.cmd --ci` | 199/199 |
| Windows | `tools\build_gui.cmd --ci --offline --with-lupdate` (Debug); повтор `ctest -L gui` ×10 | 21/21; 21/21 |
| Windows | `tools\build_cli.cmd --ci -LE periodic`; `check_skips.py --job win-cli` | 1281/1281; `1 skipped; 0 unexpected` |
| Windows | `tools\build_gui.cmd --ci --offline --release --with-lupdate` | 21/21, `K-134 lupdate check: enabled`, проверка поставки прошла |
| Linux-сервер | `build_linux.sh cli --ci -LE 'periodic\|fault' -j 16`; `-L fault` последовательно; `check_skips.py` | 1245/1245; 34/34; `68 skipped; 0 unexpected` |
| Linux-сервер | `linux-cli` + `AM_BUILD_GUI=ON`, Qt `--with-lupdate`; `ctest -L gui`; ×10 | 19/19; 19/19; selftest `ok` |

Первый прогон Release на Windows не сконфигурировался: в кэше `build/win-gui-release` осталась запись `nlohmann_json_DIR-NOTFOUND` и не было настроек манифеста vcpkg — след неудачной конфигурации этого каталога, не дефект задачи (Debug с тем же кодом прошёл). После удаления `CMakeCache.txt` каталога сборки — 21/21.

### Замечания (не блокируют)

1. Список на странице Keyboard отсортирован по ID команды, а не по показанному пути: «File / Settings / Keyboard Shortcuts…» стоит среди команд View. Сортировать по показанному пути — при следующей правке страницы (T-071 или T-076).
2. `build_gui.cmd` не восстанавливает каталог сборки после неудачной конфигурации (запись `*-NOTFOUND` остаётся в кэше). Кандидат в T-084: при ошибке конфигурации подсказывать `--fresh` или удалять кэш.
