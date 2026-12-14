# S10. Qt 6 в сборке проекта — результаты

**Статус:** Linux выполнен 2026-12-13 управляющим; Windows выполнен 2026-12-14 Codex после решений В-1/В-2. A/B, упаковка и selftest проверены; T-059 принята 2026-12-14; решение управляющего — ADR-0043 (вариант B на обеих ОС). Исходные разделы Linux ниже сохранены без изменений.

Проба — `am_qt_probe` (`spikes/s10/src`): `QMainWindow`, три `QDockWidget`, `QListView` в режиме значков, ленивая модель 250 000 строк страницами по 1000, `QOpenGLWidget` с треугольником OpenGL 3.3 core, строка через `tr()` и `.qm` из `qt_add_translations`. Режим `--selftest`.

## Условия (Linux)

- Ubuntu 24.04.5, GCC 13.3.0, CMake 3.28.3 (vcpkg скачивает свой CMake 4.4.3 и Ninja 1.13.2), vcpkg baseline `9eec002`.
- 20 потоков (`VCPKG_MAX_CONCURRENCY=20`, `nice 10`). Машина общая: средняя нагрузка во время сборок 5–20 (включая саму сборку).
- Всё скачанное и собранное — в `.cache/s10/` на сервере.
- Холодная сборка — один раз на вариант, с пустыми кэшем двоичных пакетов и каталогом загрузок vcpkg. Повтор — восстановление из кэша двоичных пакетов в новый каталог сборки, три раза.

## Итог по вариантам (Linux)

| | A. vcpkg qtbase 6.11.2 | B. готовый Qt 6.10.2 (aqtinstall 3.3.0) | C. системный Qt |
|---|---|---|---|
| Получение Qt, холодное | **1232 с** (полный набор, динамический триплет) | **23–26 с** (qtbase + qttools + icu) | — Qt в системе нет |
| Повтор | 8,7 / 10,2 / 13,1 с (медиана **10,2 с**) — конфигурация с восстановлением из кэша | установка не нужна, каталог в `.cache` | — |
| Сборка пробы | 4,9–8,5 с | 4–5 с | — |
| Размер | установка 912 МиБ; кэш двоичных пакетов **354 МиБ**; загрузки 459 МиБ | каталог 280–297 МиБ | — |
| Поставка (только release .so) | **57,3 МиБ**: 14 `libQt6*`, зависимости из vcpkg (freetype, fontconfig, pcre2, libpng, brotli, bzip2, zlib, expat, double-conversion, md4c, libb2) и плагины | ~66 МиБ (Core, Gui, Widgets, OpenGL, OpenGLWidgets, XcbQpa, DBus и ICU 73) | — |
| `--selftest`, `offscreen` | ok: 250 000 строк, 250 подгрузок, ~4,1 с; `.qm` загружен | ok: те же 250 000 / 250, ~4,3 с | — |
| `--selftest`, `xcb` на Xvfb + Mesa | ok: **контекст OpenGL 3.3 core создан, кадр нарисован** | ok: контекст создан, кадр нарисован | — |

На платформе `offscreen` `QOpenGLWidget` не поддерживается («not supported on this platform») в обоих вариантах. Тесты с OpenGL на сервере и в CI возможны только под Xvfb с программным Mesa (`xvfb-run`, `QT_QPA_PLATFORM=xcb`).

## Что понадобилось и что блокирует

### Вариант A (vcpkg)

1. **Только динамический триплет `x64-linux-dynamic`.** Триплет проекта `x64-linux` собирает Qt статически (`.a`). Это запрещено ADR-0021 (LGPL — только динамическая компоновка). Кроме того, у статического Qt плагины платформ не подключаются без `qt_import_plugins` («Could not find the Qt platform plugin»). Замеры статического варианта (для сравнения, `logs/s10-a-static.log` на сервере): минимальный набор 942 с, с OpenGL и Linguist 1220 с, с xcb 1312 с.
2. **`VCPKG_HOST_TRIPLET` равен целевому.** Иначе vcpkg собирает второй qtbase под `x64-linux` для инструментов (moc, uic, lrelease) со всеми возможностями по умолчанию, и сборка падает на `xcb-sm` (нужен `libsm-dev`).
3. **Системные пакеты (нужны права администратора):**
   - autotools: `autoconf autoconf-archive automake libtool`, плюс `bison flex gperf pkg-config`. `libb2` — обязательная зависимость qtbase, собирается через autotools. Без них сборка останавливается на 3-й минуте.
   - X11/xcb и GL: `libgl-dev libegl-dev libglu1-mesa-dev libx11-dev libx11-xcb-dev '^libxcb.*-dev' libxrender-dev libxi-dev libxkbcommon-dev libxkbcommon-x11-dev libfontconfig1-dev libfreetype-dev`.
   - Для проверки OpenGL без монитора: `xvfb xauth libgl1-mesa-dri`.

   Попытка обойтись без прав (autotools из `.deb`, распакованных `dpkg -x` в `.cache`, с переписанными путями) остановлена: `config.guess` берётся по символьной ссылке из отдельного пакета `autotools-dev`, и цепочка путей ломается дальше. Такая сборка невоспроизводима и для проекта не годится. Пакеты установил владелец 2026-12-13.
4. **Возможности qtbase** (итоговый набор): `gui widgets freetype png thread opengl xcb xcb-xlib xrender egl fontconfig` (+ зависимые `xkb xkbcommon-x11 xlib network doubleconversion`). Без `egl`/`xcb-xlib` окно на xcb работает, но OpenGL — нет («neither GLX nor EGL are enabled»). Linguist: `qttools[linguist]` тянет `designer` — `libQt6Designer*` в поставку не идёт.

### Вариант B (готовый Qt)

1. Установка — `aqtinstall 3.3.0` в venv в `.cache` (`pip freeze` — `.cache/s10/b.pip-freeze.txt` на сервере), архивы `qtbase`, `qttools`, `icu`. В журнале уровня INFO проверка контрольных сумм не видна. По документации aqtinstall сверяет SHA-256 с зеркалом Qt по умолчанию — при приёмке решения проверить отдельно.
2. **Сборка требует заголовки OpenGL даже без модулей OpenGL:** CMake-пакет `Qt6Gui` зависит от `WrapOpenGL`. Без прав администратора это решается: 8 dev-пакетов (`libgl-dev libglx-dev libegl-dev libopengl-dev libgles-dev libglvnd-dev mesa-common-dev libvulkan-dev`, 32 МБ) скачиваются `apt-get download` и распаковываются `dpkg -x` в `.cache/s10/sysroot`, ссылки `.so` переводятся на системные библиотеки, `OpenGL_GL_PREFERENCE=LEGACY` (системной `libOpenGL.so.0` нет). Сборка и `--selftest` проходят (`tools/linux_sysroot.sh`). После установки пакетов владельцем — без обхода.
3. Для окна X11 готовому Qt не хватает 9 библиотек времени выполнения: `libxcb-cursor0 -icccm4 -image0 -keysyms1 -render-util0 -shape0 -util1 -xkb1`, `libxkbcommon-x11-0`. Это требования к машине пользователя (а для vcpkg-варианта — те же библиотеки в системе: Qt линкуется с системным xcb).
4. Версия — 6.10.2 (эталон из `libraries.md`); vcpkg на baseline даёт 6.11.2. Выбор B означает отдельное закрепление версии Qt вне baseline vcpkg.

### Вариант C (системный)

Qt в системе сервера нет (`qt6-base-dev` не установлен). В Ubuntu 24.04 — Qt 6.4.2, ниже установленных на машине разработки 6.8.3…6.11.0; как основной источник не рассматривается.

## Лицензии (Linux, по файлам `copyright` vcpkg)

Поставляемые зависимости: brotli, bzip2, double-conversion, expat, md4c — MIT; fontconfig, libpng — ISC/libpng-подобные; freetype — FTL (или GPL-2 по выбору; берём FTL); pcre2 — BSD (PCRE2 licence); zlib — zlib; libb2 — CC0/OpenSSL/Apache-2.0 (по выбору). Qt — LGPL-3 при динамической компоновке (ADR-0021). `gperf` (GPL) — только инструмент сборки, в поставку не входит. Автоматический разбор `copyright` в скрипте грубый (берёт первое совпадение) — сводка уточнена вручную; полную проверку по файлам сделать при ADR.

## Влияние на CI (оценка)

- Холодная сборка Qt через vcpkg — ~20 мин на 20 потоках; на 4 потоках раннера GitHub ожидаемо ~1 ч+ (не измерено). Помещается в `timeout-minutes: 120`, но только при холодном кэше; повтор из кэша — ~10 с.
- Кэш двоичных пакетов Qt на Linux — ~354 МиБ (динамический полный набор) — вместе с остальным кэшем проекта в пределах 10 ГБ на репозиторий.
- Раннер `ubuntu-24.04` — пакеты из п. A.3 ставятся шагом `apt-get` (права есть). Тесты с OpenGL — под `xvfb-run`.
- Вариант B в CI: скачивание ~25 с, кэш не нужен, но нужны заголовки GL (`libgl-dev` и др.).

## Предварительный вывод управляющего (Linux)

Оба варианта рабочие. A даёт ту же версию Qt и тот же механизм закрепления, что и остальные зависимости (baseline, кэш двоичных пакетов), но требует отдельного динамического триплета для Qt, системных dev-пакетов и ~20 мин холодной сборки. B быстр и мал, но выводит версию Qt из-под baseline и требует отдельной проверки целостности скачивания. Решение — после замеров на Windows (там холодная сборка qtbase и `windeployqt`).

## Отклонения

- Linux измерен на сервере проекта, а не в WSL: сервер ближе к сборочной машине и CI. WSL — при необходимости.
- Повтор для варианта B не измерялся: установка разовая, кэш — сам каталог.
- Холодная сборка A статического варианта выполнена до перехода на динамический триплет; цифры приведены для сравнения.

## Windows — итог после решений В-1/В-2 (2026-12-14)

Ветка `codex/T-059` создана от `claude/S10@c746a76f`; `codex/T-053` не менялась.
Windows x64, MSVC 19.44.35223, CMake 4.2.0, vcpkg tool
`2026-09-26-51bf87ca6e9bf3e622d84ff323bd202ab1ca0c0b`, baseline
`9eec002df1cd109f8f104cd966a763daf9751489`. Порты используют CMake 4.4.3
и Ninja 1.13.2. Запрошено 12 потоков; другие сборки и тестовые наборы во время
замеров не запускались. Браузеры и IDE оставались в фоне: числа относятся
к этому рабочему столу, а не к изолированному стенду или hosted runner.

Основной A измерен заново после разрешения `deploy`, на исходниках `c37f83e`:
новые пустые кэши загрузок и двоичных пакетов, установки, buildtrees и packages
в `.cache/s10/w2/`. Общие `.cache/vcpkg-bin` и asset-кэши не использовались.
Манифест: `gl;linguist;deploy`, target = host = `x64-windows`, Qt динамический.
Qt собран **Debug + Release**, проба — Release; Release-only триплет не вводился.
В конфигурации порта `FEATURE_windeployqt:BOOL=ON`.

Старые кэши и данные сохранены до приёмки. Прежние **2616,042 с** относятся
к `gl;linguist` **без deployment tool**, это дополнительный замер, не основное
число A. Его JSON — [without-deploy](windows/without-deploy/measurements.json).
Прежний отказ неполной машинной установки B также исторический: после В-2
она больше не использовалась. Новый B полностью находится в `.cache/s10/w2/`.
Системные установщики и WSL не запускались.

### A. vcpkg 6.11.2 с windeployqt

| Показатель | Фактический результат |
|---|---:|
| Холодный configure, включая получение и сборку Qt и зависимостей | **2717,599 с (45,293 мин)** |
| Сборка пробы после configure | **8,575 с** |
| Холодный configure + проба | **2726,174 с (45,436 мин)** |
| Три новых configure/восстановления из двоичного кэша | 30,229 / 22,919 / 22,835 с |
| Их медиана | **22,919 с** |
| Три сборки пробы | 8,421 / 8,074 / 8,188 с; медиана **8,188 с** |
| Медиана полного повтора configure + build | **31,023 с** |
| Установка, включая обе конфигурации, инструменты, заголовки и PDB | **1792111655 B = 1709,09 МиБ** |
| Двоичный кэш всех зависимостей спайка | **504972858 B = 481,58 МиБ** |
| Каталог загрузок с распакованными инструментами | **2143675962 B = 2044,37 МиБ** |
| Только исходные скачанные payload | **20 файлов, 677625691 B** |

Все восемь configure/build завершились exit 0. Повторы создают новые каталоги
установки/пробы; Qt восстанавливается, не компилируется заново. Возможности:
`qtbase[core,doubleconversion,freetype,gui,network,opengl,png,thread,widgets,windeployqt]`,
`qttools[core,designer,linguist]`. Второй host-Qt не собирался.
Версии payload и SHA-256 — [downloads.json](windows/downloads.json);
vcpkg дополнительно проверяет закреплённые портами upstream-хеши.

### B. официальный Qt 6.10.2 через aqtinstall 3.3.0

Виртуальное окружение Python **3.10.11**, `aqtinstall==3.3.0`, kit
`win64_msvc2022_64`, ревизия архивов **6.10.2-0-202601261212**.
Скачивание — HTTPS-зеркало `https://qt.mirror.constant.com/`, контрольные суммы —
официальный `download.qt.io`. Каталог SDK —
`.cache/s10/w2/qt-b/6.10.2/msvc2022_64`; есть и `Qt6Cored.dll`.

| Показатель | Фактический результат |
|---|---:|
| Создание venv / установка aqt и зависимостей | 11,205 / 13,196 с |
| Получение и распаковка `qtbase` + `qttools` | **24,397 с** |
| Дополнительный `qtdeclarative` для lupdate | **48,956 с** |
| Полное получение нужного SDK, сумма двух этапов | **73,353 с** |
| Configure / сборка пробы | **5,394 / 8,729 с** |
| SDK только после base + tools | 409032552 B = 390,08 МиБ |
| Полный SDK с зависимостью lupdate | **2100776050 B = 2003,46 МиБ** |
| Сохранённые три архивных payload | **220695370 B = 210,47 МиБ** |

`qtbase` и `qttools` достаточны для сборки и запуска пробы и windeployqt,
но официальный `lupdate.exe` импортирует **Qt6Qml.dll** (подтверждено dumpbin).
До получения `qtdeclarative` его запуск завершился `-1073741515` за 0,077 с.
По разрешению В-2 добавлен этот архив; после этого lupdate и lrelease работают.
**QML/Quick не подключены к пробе и ни одной DLL этих модулей в поставках нет.**
Стоимость полного инструментария B — 73,353 с и 2003,46 МиБ, а не только
24,397 с и 390,08 МиБ. Это два последовательных этапа, не замер одной команды
с тремя архивами. Повторная установка не измерялась: повторно используется SDK.
Снимок размера каталога архивов после второго этапа — 220695502 B, включая
две уже сохранённые контрольные суммы; сумма самих .7z указана в таблице.
Времена bootstrap приведены отдельно; вместе с ним и configure/build — 111,877 с
до упаковки и selftest. Версии Python-зависимостей и хеши точных wheel payload:
[python-requirements.txt](windows/python-requirements.txt),
[python-wheels.json](windows/python-wheels.json) (24 файла).

**Проверка целостности установлена.** В
[конфигурации aqtinstall 3.3.0](https://aqtinstall.readthedocs.io/en/v3.3.0/configuration.html)
по умолчанию SHA-256 включён, отключение проверки — false. В установленном коде
`aqt/installer.py` вызывает `get_hash`, `aqt/helper.py` сравнивает digest и
выбрасывает `ArchiveChecksumError`. Журналы содержат запросы `.7z.sha256`.
Первое зеркало по умолчанию вернуло 320-байтные некорректные payload:
aqt отклонил их по хешу, exit 1 за 7,989 с. Проверку не отключали; сменили зеркало.
Дополнительно `win_b_sources.py` независимо сравнил **все три сохранённых архива**
с SHA-256 с `download.qt.io`: 3/3 PASS. URL, ревизии, размеры, SHA-256 и хеши
лицензий Qt 6.10.2 — [b-sources.json](windows/b-sources.json).

Это закрывает общий вопрос о поведении aqtinstall 3.3.0 из Linux-раздела:
проверка есть по умолчанию. Хеши исторических Linux-архивов здесь заново не проверялись.
Для продуктовой воспроизводимости потребуются закрепление ревизии архивов,
wheel-зависимостей и этих хешей; один номер версии Qt не фиксирует обновляемый репозиторий.

### windeployqt: обе обязательные команды и дополнительная проба

Каждый вариант использует **свой** windeployqt. Перед запуском в пустой каталог
копируется exe; для A также app-local DLL, которые скопировал vcpkg при сборке.
В обе обязательные команды добавлен `--include-plugins qoffscreen`: без этого
windeployqt копирует только qwindows и обязательный offscreen-selftest не стартует.
`qt.conf` (53 B) задаёт локальные Prefix/Plugins/Translations и исключает SDK fallback.

```text
# default
windeployqt --release --dir <stage> --include-plugins qoffscreen <stage>/am_qt_probe.exe
# minimal
windeployqt --release --dir <stage> --include-plugins qoffscreen \
  --no-compiler-runtime --no-system-d3d-compiler --no-opengl-sw --no-translations \
  <stage>/am_qt_probe.exe
```

| Вариант / профиль | Размер | Файлов | Время windeployqt |
|---|---:|---:|---:|
| A default | **73987565 B = 70,56 МиБ** | 30 | 1,418 с |
| A minimal | **43610309 B = 41,59 МиБ** | 28 | 0,512 с |
| B default | **77241197 B = 73,66 МиБ** | 23 | 0,178 с |
| B minimal | **46863941 B = 44,69 МиБ** | 21 | 0,161 с |
| A дополнительный Widgets-only (`oss`) | **27514421 B = 26,24 МиБ** | 21 | 0,314 с |
| B дополнительный Widgets-only (`oss`) | **30416285 B = 29,01 МиБ** | 13 | 0,158 с |

Размеры включают exe, DLL, плагины и qt.conf; это каталоги пробы, без установщика
и дополнительного комплекта лицензионных уведомлений продукта. Время в таблице —
только процесс windeployqt, копирование входов и аудит измеряются отдельно от него.
Файлы, размеры, SHA-256, владельцы портов и источники Microsoft DLL перечислены
по каждому профилю в [runtime-license-inputs.json](windows/runtime-license-inputs.json).

Дополнительный профиль **не заменяет две обязательные команды**. К minimal добавлены
`--no-system-dxc-compiler --no-network --skip-plugin-types generic,networkinformation,tls`.
Исключены ненужные пробе QtNetwork и его плагины. Только в B из дополнительного
каталога удалён `icuuc.dll`, после сравнения SHA-256 с System32 и проверки,
что путь внутри кэша: [b-oss-filter.json](windows/b-oss-filter.json).
Исходный OS-файл и обязательные поставки не менялись.

### DLL и лицензии Windows

| Файлы/группа | Основание и выбранная лицензия |
|---|---|
| Qt6Core, Qt6Gui, Qt6Widgets, Qt6OpenGL, Qt6OpenGLWidgets; плагины platforms, styles, imageformats | QtBase: **LGPL-3.0-only**, динамические DLL. A — `share/qtbase/copyright`; B — SBOM QtBase 6.10.2 и тексты `LICENSES` точного тега |
| Qt6Network, generic/qtuiotouchplugin, networkinformation, tls (default/minimal) | Qt — LGPL-3; **в QtNetwork SBOM также указаны данные public-suffix MPL-2.0**. Эти файлы исключены из дополнительного Widgets-only |
| A: brotlicommon, brotlidec | MIT, `share/brotli/copyright` |
| A: bz2 | пермиссивная лицензия bzip2, `share/bzip2/copyright` |
| A: double-conversion; pcre2-16 | BSD-3; BSD-подобная PCRE2, соответствующие copyright |
| A: freetype | **FTL**, выбранная альтернатива GPL-2; `share/freetype/copyright` |
| A: libpng16; md4c; z | Libpng; MIT; Zlib, соответствующие copyright |
| B: встроенные сторонние библиотеки QtBase | По замыканию runtime-зависимостей SBOM: Freetype **FTL**, HarfBuzz MIT, PCRE2 BSD-подобная, libpng, zlib, libjpeg IJG/BSD, double-conversion BSD; прочие уведомления BSD/MIT/Apache/CC0/Unicode/ICC/Imlib2/HPND/Lcs-Telegraphics сохранены в источниках аудита |
| default: d3dcompiler_47.dll; default/minimal: dxcompiler.dll, dxil.dll | **Windows SDK Redist**, не Qt DLL. Условия распространения конкретных SDK-бинарников не подтверждены как LGPL/permissive; открытая лицензия исходников DXC сама по себе этого не доказывает |
| B default/minimal: icuuc.dll | 29696 B, совпадает с **Windows System32**; это OS forwarder, не отдельный ICU-пакет с пермиссивной лицензией |
| default: vc_redist.x64.exe | Microsoft Visual C++ Redistributable; windeployqt копирует установщик, он здесь **не запускался** |

Отсюда нельзя объявить сырые default/minimal целиком LGPL/permissive.
Дополнительный Widgets-only содержит Qt LGPL-3 и сторонние компоненты с
пермиссивными лицензиями, без GPL-only runtime, Microsoft SDK-копий и MPL-данных
QtNetwork. Он **требует установленный Windows/VC Runtime**; проверен на этой
машине, не на чистой VM. Для настоящей поставки ещё нужны уведомления, выполнение
условий LGPL и отдельное решение об установке prerequisite. Спайк не задаёт
лицензионную политику продукта и не меняет ADR-0021.

В B сохранено замыкание runtime-зависимостей SBOM, включая полные выражения OR:
FTL выбрана для FreeType/grayraster, LGPL-3 — для Qt; MPL-2.0 не замаскирована
под MIT. В A лицензии проверены по copyright владельцев DLL, не по первому
совпадению строки GPL в общем QtBase copyright. `dumpbin /dependents` подтверждает
импорт пяти выбранных Qt DLL пробой. Ни QML/Quick, ни Designer DLL в поставках нет.

`lupdate`, `lrelease`, `windeployqt` — **GPL-3.0-only WITH Qt-GPL-exception-1.0**
(альтернатива коммерческой лицензии), это инструменты сборки, не LGPL runtime;
с пробой они не поставляются. На A lupdate/lrelease завершились exit 0 за
0,062/0,027 с; на B после qtdeclarative — за 0,110/0,046 с. Извлечено `Assets`,
создан непустой .qm, исходный каталог переводов не менялся.
Описание поведения упаковщика: [Qt 6.10 Windows deployment](https://doc.qt.io/qt-6.10/windows-deployment.html).

### Selftest из каталогов поставки

Все **12 обязательных + 6 дополнительных = 18 запусков** завершились exit 0.
Рабочий каталог — соответствующая поставка, PATH содержит только Windows/System32,
QT_PLUGIN_PATH и QML-пути очищены. QT_DEBUG_PLUGINS подтверждает загрузку QPA DLL
из каждой поставки; журнал проверен сборщиком переносимых свидетельств.

| Поставка | offscreen | windows GL | offscreen + PROBE_LANG=de |
|---|---:|---:|---:|
| A default | 6,566 с | 9,044 с | 6,374 с |
| A minimal | 6,415 с | 8,820 с | 6,540 с |
| B default | 5,583 с | 10,921 с | 5,551 с |
| B minimal | 5,851 с | 7,910 с | 5,866 с |
| A Widgets-only | 6,517 с | 9,858 с | 6,446 с |
| B Widgets-only | 6,606 с | 9,507 с | 6,242 с |

На всех: `rows=250000 fetches=250`, `qm_loaded=1`, `selftest=ok`; в de —
`title=Objekte`. Во всех шести windows-запусках `gl_initialized=1`, frames > 0,
непустой framebuffer (120×1164, у B default — 776×1164). На offscreen GL ожидаемо
недоступен. Точная версия/профиль GL пробой не печатаются; подтверждены успешная
инициализация её GL-функций и нарисованный кадр.

### Воспроизведение и свидетельства

```text
spikes\s10\tools\win_run.cmd -Phase a-cold -RunName w2 -Jobs 12
spikes\s10\tools\win_run.cmd -Phase a-warm -RunName w2 -Jobs 12
spikes\s10\tools\win_run.cmd -Phase b-bootstrap -RunName w2
spikes\s10\tools\win_run.cmd -Phase b-install -RunName w2
spikes\s10\tools\win_run.cmd -Phase b -RunName w2 -Jobs 12
spikes\s10\tools\win_run.cmd -Phase b-extra -RunName w2
# For each X = a, b, sequentially:
spikes\s10\tools\win_run.cmd -Phase linguist-X -RunName w2
spikes\s10\tools\win_run.cmd -Phase deploy-X -RunName w2
spikes\s10\tools\win_run.cmd -Phase verify-X -RunName w2
spikes\s10\tools\win_run.cmd -Phase mapping-X -RunName w2
spikes\s10\tools\win_run.cmd -Phase oss-X -RunName w2
spikes\s10\tools\win_run.cmd -Phase verify-oss-X -RunName w2
spikes\s10\tools\win_run.cmd -Phase imports-a -RunName w2
.cache\s10\w2\venv\Scripts\python.exe -I spikes/s10/tools/win_b_sources.py
.cache\s10\w2\venv\Scripts\python.exe -I spikes/s10/tools/win_wheels.py
python -I spikes/s10/tools/win_inventory.py
python -I spikes/s10/tools/win_evidence.py
tools\build_min.cmd --ci -j1
```

Это перечень фаз для повторения, не заявление об их точном хронологическом порядке:
qtdeclarative добавлялся после диагностики lupdate, дополнительный профиль — после
аудита. Скрипт отказывается затирать каталоги сборки/поставки; для нового полного
замера нужен новый RunName. `X` — обозначение, подставить `a` или `b`.
Python inventory/evidence используют Python 3.11+ (здесь 3.14); aqt и wheel-helper —
свой venv Python 3.10. Полные метрики и результаты проверок —
[measurements.json](windows/measurements.json), сырые журналы — `.cache/s10/w2/`.

Минимальные ворота после сборок реально выполнены:

```text
100% tests passed, 0 tests failed out of 189
Total Test time (real) =  93.07 sec
req_report: 43 IDs, 189 tests, 47 without req, 0 invalid IDs
```

JUnit: tests=189, failures=0, skipped=0, disabled=0; exit 0.
Лог и снимок JUnit — `.cache/s10/w2/windows-min.log`, `windows-min-junit.xml`.
Корневые манифест, CMake, пресеты, CI, продуктовые исходники и тесты не менялись.

## Общая таблица: вариант × платформа

Linux-числа перенесены из исходных разделов выше; новых Linux/WSL-измерений нет.
Версии A/B отличаются, поэтому это сравнение способов получения с текущими
baseline/эталоном, не чистое сравнение производительности одной версии Qt.

| Вариант × платформа | Холодный Qt; проба | Повтор | Установка / кэш | Поставка | Проверки и ограничения |
|---|---|---|---|---|---|
| A Windows, 6.11.2 | **2717,599 с; 8,575 с** | медиана restore 22,919 с, полный 31,023 с | 1709,09 / 481,58 МиБ binary | 70,56 / 41,59 МиБ; Widgets-only 26,24 | 9/9 selftest; MSVC/SDK/Ninja, без установки системных пакетов |
| B Windows, 6.10.2 | **73,353 с в два этапа; configure 5,394 + build 8,729 с** | готовый SDK, повтор загрузки не измерен | полный SDK 2003,46 МиБ; архивы 210,47 | 73,66 / 44,69 МиБ; Widgets-only 29,01 | 9/9 selftest; lupdate требует qtdeclarative; SHA-256 3/3 |
| C Windows | — | — | — | — | не предусмотрен |
| A Linux, 6.11.2 | **1232 с; 4,9–8,5 с** | restore 8,7/10,2/13,1 с, медиана 10,2 | 912 / 354 МиБ binary | 57,3 МиБ | offscreen и Xvfb/Mesa GL PASS; динамический триплет, системные dev-пакеты из Linux A.3 |
| B Linux, 6.10.2 | **23–26 с; 4–5 с** | готовый SDK, повтор не измерен | 280–297 МиБ | ~66 МиБ | offscreen и GL PASS; локальный GL sysroot без admin, xcb runtime-пакеты из Linux B.3 |
| C Linux | Qt не установлен | — | — | — | системный Ubuntu 24.04 Qt 6.4.2 ниже минимума 6.8 |

Windows default/minimal включают компоненты с отдельными условиями Microsoft
и QtNetwork с MPL-данными; LGPL/permissive-only относится к дополнительному
Widgets-only. Все поставки динамические. Linux-лицензии и системные требования
сохранены в исходном разделе; его историческая сводка не пересматривалась.

## Оценка CI после Windows-замера

В текущем `.github/workflows/ci.yml` CLI jobs имеют `timeout-minutes: 120`.
На этом Windows-хосте полный холодный Qt A с пробой занял **45,436 мин**,
37,9% такого бюджета. Это не полный job: остальные зависимости продукта,
сборка, тесты, скачивание/выгрузка actions/cache и различие CPU hosted runner
сюда не входят. Обещать прохождение 120 минут по этому замеру нельзя.
Тёплый локальный restore+probe — 31,023 с; сетевой actions/cache не измерялся.
Release-only триплет не является основным решением для MSVC Debug.

Для A двоичные Qt-кэши двух ОС: **481,58 + 354 = 835,58 МиБ** на один набор
версий/конфигураций. Если сохранять ещё полные каталоги загрузок, измеренный
объём — 2044,37 + 459 = 2503,37 МиБ дополнительно; вместе ~3,26 ГиБ.
Это не размер всего кэша репозитория: прочие зависимости, ветки и старые ключи
также занимают место. В
[GitHub Actions](https://docs.github.com/en/actions/reference/workflows-and-actions/dependency-caching)
лимит по умолчанию 10 GB на репозиторий **можно настраивать**; фактическая настройка
этого репозитория не запрашивалась. В рамках дефолтного бюджета один Qt-набор
помещается, но накопление ключей требует контроля eviction.

B сокращает холодное получение Qt до **73,353 с Windows / 23–26 с Linux**,
но Windows SDK для всего инструментария оказался **2003,46 МиБ**, а не малым
base-only каталогом. Два SDK — ~2283–2300 МиБ без Python, GL sysroot, архивов
и других зависимостей. Можно кэшировать SDK по ОС/kit/ревизии/хешам или получать
заново: это варианты будущего CI, workflow здесь не менялся. Сетевые отказы
зеркала реальны, проверка SHA-256 обязательна. Для Linux по-прежнему нужны
dev/runtime-пакеты либо согласованный sysroot; offscreen CI не проверяет GL,
для него нужен Xvfb/Mesa. Hosted Windows GL на runner в этом спайке не измерен.

## Рекомендация исполнителя

- **Windows — B**, с закреплением Qt 6.10.2, ревизии и хешей архивов, полного
  инструментария (включая qtdeclarative только ради lupdate) и Python-зависимостей.
  73,353 с вместо 2717,599 с холодного получения оправдывают отдельное закрепление;
  цена — SDK ~2 ГиБ и зависимость от зеркал. A остаётся рабочей альтернативой
  с единым vcpkg baseline и быстрым тёплым восстановлением.
- **Linux — B**, по уже выполненному управляющим сценарию без admin: 23–26 с
  вместо 1232 с; сохранить требования к GL-заголовкам/sysroot и xcb runtime.
  Установленное поведение hash checking aqt 3.3.0 применимо, но конкретные
  Linux-хеши надо закрепить отдельно.
- **CI — B на обеих ОС** как рекомендация по холодному времени; кэш SDK и
  инструментария проектировать отдельно с закреплёнными ключами. Если приоритет
  управляющего — единый baseline для всех зависимостей, A технически проверен;
  перед изменением CI нужен холодный hosted-прогон всего job.

Для упаковки продуктовый default windeployqt нельзя без аудита считать чистым
LGPL/permissive-набором. Дополнительный Widgets-only доказывает работоспособность
нужных пробе модулей без лишних сетевых и SDK-компонентов; политика prerequisite,
уведомления и окончательный состав продукта — решение управляющего. ADR в спайке
не принимается и не меняется.

## Отклонения и сохранённая диагностика Windows

- В-1/В-2 выполнены по `85d3f7a`; первоначальные результаты не удалены.
- B расширен разрешённым qtdeclarative после установленного импорта lupdate.
  Полный объём и время учтены, QML в приложение не добавлен.
- Первый default mirror отклонён SHA-256-проверкой, успешный замер сделан на
  другом зеркале в новых каталогах. Ошибочные payload и журнал сохранены в кэше.
- Первый пробный deploy B не имел qoffscreen: процесс остановлен после ошибки
  QPA, затем добавлен явный плагин. Это диагностический отказ, не PASS; итоговые
  шесть B-проверок обязательных каталогов выполнены повторно и успешны.
- Дополнительная поставка сначала включала QtNetwork; после аудита SBOM сделан
  Widgets-only профиль и заново выполнены все шесть его проверок. Предыдущие
  каталоги/метрики сохранены как `oss-with-network`, в итоговые числа не входят.
- Linux-раздел, Linux-скрипты и исходники пробы сохранены без изменений.
