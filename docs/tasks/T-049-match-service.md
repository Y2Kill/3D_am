# T-049. Сервис совпадений, индекс v3 и `am dedup run --mode fast` (M4, часть 1)

**Исполнение:** по `AGENTS.md` в ветке `codex/T-049`. Если у Codex нулевой лимит, задачу выполняет управляющий.

**Статус:** ready (2026-12-03; сверена 2026-12-10) · **Веха:** M4 · **Основание:** ТЗ v1.8 §7.1 п. 1–2, §7.2, §7.5, §7.7 п. 1, 4; К-40 (быстрый режим), К-41 (файлы, комплекты, пересечение), К-44; ADR-0016, **ADR-0042** п. 1–6; ADR-0007, ADR-0024

**Зависит от:** ничего из M3b по коду. В очереди — после T-048 (начало M4).

## Цель

1. Сервис `services/match` даёт единый `MatchResult` по ADR-0042 для пар ассетов и файлов из индекса библиотеки.
2. `index.sqlite` версии 3: заполненный `asset_minhash`, полосы LSH, хеш комплекта.
3. `am dedup run --mode fast` ищет совпадения внутри библиотеки и выдаёт пары и группы с основаниями, постранично и без блокировки других операций.

## Контекст (что прочитать)

1. ADR-0016, ADR-0042, `open_questions_resolution.md` пп. 6, 28.
2. `schemas/sql/index.sql` (`files`, `input_objects`, `input_entries`, `asset_minhash`), `docs/specifications/versioning.md` (строка 5: индекс не мигрируется, а перестраивается).
3. `src/services/catalog/indexer.cpp`, `src/storage/db/index_store.cpp` (как индекс заполняется при sync и rebuild, T-017/T-018/T-025).
4. `src/services/import/scan.cpp` (функция сопоставления: какие виды совпадений уже есть).
5. Замеры масштаба: T-024/T-025 (`gen_library`, `.cache/perf/`), K-112.

## Решения управляющего (не пересматривать в задаче)

### 1. Индекс версии 3

- `PRAGMA user_version = 3`. Несовместимый индекс перестраивается, как сейчас. Строка 5 `versioning.md` → 3.
- `asset_minhash.sig` заполняется индексатором по ADR-0042 п. 2–3 для каждого ассета с непустым комплектом. Ассет с пустым комплектом строки не имеет.
- Новая таблица полос: `asset_lsh(band INTEGER, bucket INTEGER, asset_id TEXT REFERENCES assets ON DELETE CASCADE, PRIMARY KEY(band, bucket, asset_id))`, где `bucket` — 64-битный хеш четырёх значений полосы.
- В `assets` — колонка `set_sha256`: SHA-256 отсортированного списка SHA-256 комплекта (байты подряд), NULL у пустого комплекта. Индекс по ней. Равенство `set_sha256` — `set_equal` без сравнения списков.
- `meta`: `minhash_algo = "splitmix64-sha256-128x32/lsh-32x4"` и версия алгоритма. Индекс с другим значением — несовместим и перестраивается.
- Заполнение — в той же транзакции, что строки ассета. Инкрементальная синхронизация (T-018) обновляет их вместе с ассетом.
- **Замер:** время rebuild и размер индекса до и после на корпусе 100 тыс. ассетов (`.cache/perf/t024-measurement/library-100000`, тем же `tests/performance/run_scale.py --operations rebuild`; иначе `gen_library` заново, с проверкой места на D:) — в отчёт, без нормативов. **База «до» — замер после T-057** (`nfr_measurement_plan.md`, раздел 10: rebuild 100k = 482.8 с, ~4.8 мс на ассет; цифры T-025 устарели), а не новый замер «до» на коде задачи. Там же отмечена умеренная сверхлинейность rebuild (4.0 → 5.7 мс на ассет от 10k до 250k, рост в записи индекса): дать время на ассет на 10k и 100k и сказать, усиливает ли её запись `asset_minhash`/`asset_lsh`. Рост времени rebuild больше чем в 1,5 раза — сообщить в отчёте и предложить ускорение, не скрывать.

### 2. Сервис `services/match`

- API (уровень services, без зависимостей от application):
  - `find_for_asset(asset_id, options)` — совпадения одного ассета с остальными;
  - `run_library(options, sink)` — все пары библиотеки потоково (sink получает пары порциями, отмена через токен);
  - `MatchResult{a{asset, rev, ref?}, b{…}, level, evidence[]}`, где `evidence{method, kind, exact, score?, details}`.
- Методы этой задачи: `sha256_file` (общие файлы двух ассетов: число и байты), `set_equal`, `set_overlap` (кандидаты по полосам LSH, затем точный Жаккар по `files` у кандидатов), `sha256_input` (общий исходный объект `input_objects.sha256`), `name_size` (по `files` и `input_objects`, эвристический), `crc32_size` (по `input_entries`, эвристический, только с `--include-weak`).
- **Агрегация (К-44):** одна строка на неупорядоченную пару `(asset, ref)`, все основания в `evidence[]`. Пара ассета с самим собой не выдаётся. Совпадение файлов внутри одного ассета — вне задачи.
- **Пороги** — константы-гипотезы с параметрами CLI: `--min-jaccard` (0,3 по умолчанию), граница «близкий комплект» 0,9 — `kind` `set_near` при 0,9 ≤ J < 1 и не `set_equal`. Значения в выводе.
- **Частые файлы.** Файл, который есть больше чем в N ассетах (по умолчанию 50, гипотеза, `--max-file-fanout`), не порождает пары `sha256_file` сам по себе (типичный `readme.txt` или рекламная картинка дали бы квадратичный взрыв пар). В Жаккаре он участвует. Число отброшенных таких файлов — в сводке.
- **Группы:** union-find по рёбрам выбранных видов (`--group-by set_equal,set_near,sha256_input` по умолчанию). Группа — список ассетов и ссылки на пары-рёбра.

### 3. CLI

```
am dedup run <library> --mode fast [--min-jaccard X] [--group-by ...] [--include-weak] [--max-file-fanout N] [--page-size N] [--json] [--out <file.jsonl>]
```

- Открывает библиотеку только на чтение (без блокировки писателя). Индекс не перестраивает: при несовместимом индексе — `am.match.index_rebuild_required` (exit 4) с подсказкой `library rebuild`.
- Вывод: `--out` — JSON Lines (пары, затем группы, затем сводка), публикация атомарная; без `--out` — постранично в stdout (`--page-size`). Прогресс в stderr, Ctrl+C — exit 3, без частичного файла.
- `--mode deep` в этой задаче → `am.cli.unsupported_mode` (exit 2). Углублённый режим — T-052.
- Новые схемы: `schemas/match-result.v1.schema.json` (пара, группа, сводка), строка в `versioning.md`. **Перечень методов и видов схемы — сразу полный по ADR-0042 п. 1**, включая `image_phash` (`image_identical`, `image_similar`) и `same_asset_id`, хотя их выдают T-051/T-052: после приёмки схема v1 опубликована и не меняется (T-052 добавлять в неё не будет).

### 4. Чего в T-049 нет

Заключения пользователя (T-050), lookup (T-051), изображения и кэш признаков (T-052), интеграция с импортом (T-053), уровень `group` (GroupID), GUI.


## Сверка управляющего (2026-12-10)

Задача написана 2026-12-03. Сверена с принятыми после этого T-043…T-057 и текущим кодом; уточнения ниже имеют силу решений управляющего.

- **Тесты с артефактами** создают производителей только внутри `scratch.runner` (`tests/support/scratch.py`; вне его — исключение, T-057). Прирост scratch после прогонов — 0 (T-047).
- **Публикация файлов результатов** — только через `storage::fs::publish_no_replace` (T-054): сбой сброса каталога после переименования — успех с предупреждением `am.storage.publish_not_durable`.
- **Текстовые таблицы CLI** выравниваются по `display_width` (`main.cpp`, T-057), не по байтам.
- **Большой результат** выдаётся потоком: без построения всего документа в памяти и без копии строки результата в реестре команд CLI (T-056: строка реестра стоила 360–520 МиБ на 100 тыс.). Пиковая память — в отчёт.

## Тесты

Синтетические библиотеки строятся в тестах (как T-017/T-024), ожидания — из построения. `RecordProperty("req", "K-40|K-41|K-44")`.

1. **Индекс v3:** схема, `user_version`, `meta`; индекс v2 → `rebuild_required`; rebuild и sync заполняют `asset_minhash`, `asset_lsh`, `set_sha256`; удаление ассета убирает строки; пустой комплект — без строк.
2. **Детерминизм MinHash:** фиксированные SHA-256 → фиксированная подпись (эталон из независимой реализации на Python в тесте, `tools/` или `tests/`), одинаково на Windows и Linux.
3. **Методы:** пары с `set_equal` (разные пути, тот же набор), `set_near`, `set_overlap` (J около 0,5, точное значение из построения), общий файл без пересечения комплектов выше порога, общий исходный архив, `name_size` без общих хешей (эвристический, `exact = false`), `crc32_size` только с `--include-weak`.
4. **Пустые и сгенерированные файлы** не связывают ассеты; частый файл выше `--max-file-fanout` не даёт пар `sha256_file`, но учитывается в Жаккаре; счётчик в сводке.
5. **Агрегация:** пара, найденная тремя методами, — одна строка с тремя основаниями; порядок `a`/`b` канонический.
6. **Группы:** цепочка A–B–C по `set_near` — одна группа, рёбра перечислены; A–C без ребра не утверждается.
7. **Масштаб:** 100 тыс. ассетов (метка `periodic`): время `dedup run --mode fast`, пиковая память, число пар — замеры в отчёт.
8. **CLI:** `--json`, `--out` (JSON Lines по схеме), постраничный вывод, отмена, read-only (параллельно открытая на запись библиотека не блокирует и не блокируется).
9. **Схемы:** `schema_check` проверяет `match-result.v1` на выводе тестов.

## Файлы (что можно менять)

- `src/services/match/` (новый), `include/am/services/match/` (новый).
- `schemas/sql/index.sql`, `src/storage/db/index_store.cpp`, `src/services/catalog/indexer.cpp`, связанные заголовки.
- `src/application/cli/main.cpp`, `src/application/common/` (новый файл сервиса для CLI).
- `schemas/match-result.v1.schema.json` (новый), `tests/schema/schema_check.py`.
- `tests/unit/`, `tests/integration/`, `tests/cli/`, `tests/CMakeLists.txt`; `tools/arch_check/` — только если новый сервис требует записи в матрицу уровней (по ADR-0024, без новых связей).
- `resources/messages/en.toml`, `docs/user/cli.md`, `docs/specifications/versioning.md`, `docs/architecture/` (новый `matching.md`), `docs/plan/acceptance_matrix.md`, `CHANGELOG.md`, этот файл, строка в `docs/tasks/README.md`.

Выход за список — вопросом.

## Критерии приёмки

1. Индекс v3 по п. 1; rebuild и sync заполняют признаки; замер rebuild записан.
2. `dedup run --mode fast` выдаёт пары с основаниями по ADR-0042, одна строка на пару, группы с рёбрами; точные и эвристические основания различаются.
3. Пустые, сгенерированные и частые файлы не порождают ложных пар по п. 2.
4. Библиотека открывается только на чтение; результаты не пишутся в `userdata`.
5. Прогоны: `build_min --ci`, `build_cli --ci -LE periodic`, `build_cli --offline --ci -LE periodic`, WSL `build_linux.sh cli --offline --ci -LE periodic` — без провалов, с логами; замер масштаба (метка `periodic`) — отдельным прогоном.

## Отчёт исполнителя

_Пусто._

## Уточнения после сверки с кодом (2026-12-11)

Предварительная сверка постановок M4 с кодом (ветка `codex/T-058`) выполнена исполнителем до начала работ. Решения управляющего ниже **имеют приоритет над текстом выше**; при расхождении действует этот раздел.

1. **Файлы.** Добавляются:
   - `src/services/CMakeLists.txt`, `src/application/CMakeLists.txt` (подключение новых исходников);
   - новые заголовки фасада в `include/am/application/`;
   - `src/storage/library/library.cpp` — только поддерживаемая версия индекса `2 → 3` в `supported()` и проверка `meta.minhash_algo` при открытии (несовпадение → `rebuild_required`, как при прочей несовместимости индекса);
   - `tests/performance/` — расширение `run_scale.py` операцией `dedup` или новый измеритель рядом.
2. **Разрешённые изменения существующих ожиданий** (и только они):
   - `tests/unit/test_library.cpp`: версия индекса `2 → 3`; в `DatabaseVersionsAndIndexRecreation` искусственная «новая версия» — `4`;
   - `tests/unit/test_database_checks.cpp`: восстановленный индекс версии `3`;
   - `tests/cli/test_library_cli.py`: `databases.index.user_version == 3`;
   - `tests/unit/test_indexer.cpp`, `GoldenFullMapsEverySupportedTableAndNames`: ожидаемое число строк `asset_minhash` и `asset_lsh` для `pos-full` — по его комплекту (одна строка подписи и 32 строки полос при непустом комплекте);
   - `tests/unit/test_sync.cpp`, helper `snapshot()`: добавить `asset_lsh` в перечень таблиц.

   Golden `tests/fixtures/golden/pos-full/asset.zip` и его `expected.json` не меняются.
3. **Алгоритм MinHash, версия 1 — полностью** (это часть формата индекса v3; эталоны тестов строятся по этому тексту, не по коду):
   - `mix64(z)`: `z += 0x9E3779B97F4A7C15; z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9; z = (z ^ (z >> 27)) * 0x94D049BB133111EB; return z ^ (z >> 31)` (беззнаковая арифметика по модулю 2⁶⁴).
   - Ключ элемента `x` — первые 8 байт SHA-256 файла как **big-endian** `uint64` (первый байт — старший; совпадает с порядком hex-записи).
   - Зёрна: `seed_i = mix64(i)`, `i = 0..127`.
   - Значение: `v_i = min по x из комплекта (uint32)(mix64(x ^ seed_i) >> 32)` — старшие 32 бита.
   - Хранение `asset_minhash.sig`: 512 байт, 128 значений `uint32` **little-endian** по порядку `i`.
   - Полосы: `b = 0..31`, строки `4b..4b+3`. `k = mix64(b)`; для `r = 0..3`: `k = mix64(k ^ v_{4b+r})`; ключ полосы — `k` как `INTEGER` SQLite (знаковое представление тех же 64 бит).
   - Пустой комплект — нет подписи и полос; ассет не участвует в `set_*`.
   - `meta.minhash_algo` = `minhash-v1;k=128;bands=32x4;mix=splitmix64;key=sha256be8`.
   - Тест: эталонные подписи и ключи полос для двух малых комплектов, записанные в тесте как числа, выведенные из этого описания независимой реализацией в Python (скрипт в `tests/tools/`), и совпадение на Windows и Linux.
4. **Параметр границы «близкий комплект»:** `--near-jaccard X` (по умолчанию 0,9; `0,3 ≤ min-jaccard ≤ near-jaccard ≤ 1`, иначе exit 2). Значения обоих порогов — в сводке вывода.
5. **Ключ результата и уровень** (уточнение ADR-0042 п. 5, записано в ADR):
   - строка результата — **неупорядоченная пара ассетов** (`a.asset < b.asset` по строке AssetID);
   - файловые основания (`sha256_file`, позже `image_phash`) — `evidence[]` этой пары: `details.files` — до 20 пар `{a_ref, b_ref}` FileID и итоги `shared_files`, `shared_bytes`;
   - `level` строки: `asset`, если есть хотя бы одно ассетное основание (`set_*`, `sha256_input` на уровне исходного архива, `same_asset_id`); иначе `file`;
   - `ref` на верхнем уровне пары не используется. T-050 хранит заключения с `ref = NULL` — это согласовано.
6. **`match-result.v1` — сразу с полями следующих задач** (необязательные; T-049 их не выдаёт, но схема их описывает, чтобы T-050/T-052 не меняли опубликованную схему):
   - у пары: `verdict` — `{kind: duplicate|related|not_duplicate|deferred, state: current|stale|orphan|superseded, rel_id, updated_at}` (T-050);
   - у основания: `details.distance` (целое, для `image_phash`), `details.files[].a_ref/b_ref`;
   - в сводке: `params.image` — `{identical_max: int, similar_max: int}`, `completeness` — `{images_without_features: int, assets_excluded: {trash, missing, corrupt, unsupported}}`;
   - матрица `method → kind` в схеме: `sha256_input → same_input`, `sha256_file → same_file`, `set_equal → set_equal`, `set_overlap → set_near|set_overlap`, `name_size → name_size`, `crc32_size → crc32_size`, `same_asset_id → same_revision|newer|older`, `image_phash → image_identical|image_similar`. Если исполнитель видит в существующем коде другие названия видов — вопрос до публикации схемы.
7. **Область поиска:** участвуют ассеты с `in_trash = 0` и `health IN ('ok','warn')`. Корзина и `missing`/`corrupt`/`unsupported` не участвуют; их число — в `completeness.assets_excluded`.
8. **Транзакции.** Границы сохраняются: `rebuild` — одна транзакция `BEGIN IMMEDIATE`, `sync` — одна на пакет; новые строки (`asset_minhash`, `asset_lsh`, `assets.set_sha256`, `meta.minhash_algo`) пишутся внутри них. Дробление не делается (решение управляющего). Известное ограничение, установленное аудитом T-058: фиксация во время длинного `rebuild` ждёт до 10 с и получает `locked`. Замер прироста времени `rebuild` из-за новых таблиц — обязателен (10 тыс. и 100 тыс., по методике nfr §10); вопрос дробления решается после него отдельной задачей.
9. **`image_hashes` в индексе v3** (для T-052, чтобы не менять схему индекса второй раз): добавить столбец `algo_ver INTEGER NOT NULL`; комментарий `ref` — «FileID записи `files[]` (превью — тоже FileID)». Строк в таблице T-049 не пишет.
