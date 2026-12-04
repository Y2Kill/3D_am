# S8. Локальные модели для каталога

Спайк вехи M11 (ТЗ §11, этапы A и E §11.5). Вопрос: какие задачи каталога решает локальная модель на доступной видеокарте (ноутбучная, 6 ГБ), где хватает правил без ML и при каких задачах оправдана карта на 16 ГБ. Результаты — сведения для решения, а не норматив (ТЗ §11.5.5, §14.9.13). Итоги — [RESULTS.md](RESULTS.md).

## Тесты

- **A** — метаданные из имени папки и списка файлов архива: студия, предмет, франшиза, масштабы, предподдержки, NSFW, тип ассета. `meta.py` (LLM), `rules.py` (базовые правила без ML).
- **B1** — тип ассета и NSFW по превью без LLM: zero-shot SigLIP2. `siglip_tags.py`.
- **B2** — то же по превью vision-LLM, плюс теги и описание по-русски. `vision.py`.
- **B3** — надписи на превью (логотип студии, дата выпуска, «pre-supported», масштаб) читает vision-LLM вместо отдельного OCR. `ocr.py`.
- **E** — несоответствие превью и архива (сдвиг сообщений, ошибка при загрузке). Метки синтетические: у каждого ассета есть верная пара и две подмены — случайное превью и ближайшее по времени превью того же канала. Признаки: SigLIP «превью ↔ картинки внутри архива» (читаются через `7z e -so` только в память, с согласия владельца), слова с превью против имён файлов, SigLIP «имя ↔ превью», vision-LLM-судья. Отдельно выводится список реальных пар с наименьшим баллом для ручной проверки. `mismatch.py`.
- **C** — поиск по-русски по английским именам: эмбеддинги, recall@k. `search.py`.
- **C2** — запрос на естественном языке превращается в структурированный: LLM переводит русский запрос в английские ключевые слова и фильтры, ищет обычный полнотекстовый индекс (SQLite FTS5, BM25, стемминг porter). LLM только строит запрос (ТЗ §11.5.2 б). `nlq.py`.
- **C3** — поиск по превью без имён файлов: SigLIP2 сравнивает текст запроса (русский или английские слова из C2) с изображениями; плюс слияние рангов C2 и C3 (reciprocal rank fusion). `siglip_search.py`.

## Инструменты

- `sample.py` — выборка из коллекции **только на чтение**. Берёт по одному превью на ассет (уменьшено до 512 px) и пишет манифест: имя папки, файлы, список записей архивов через `7z l -slt` без извлечения.
- `common.py` — загрузка данных, клиент LM Studio (OpenAI-совместимый API, `response_format: json_schema`), замер времени.
- `report.py` — сводка по `_out/*.jsonl` с пересчётом по текущему эталону.
- `run_meta.ps1`, `run_vision.ps1`, `run_search.sh` — прогоны по моделям: выгрузить всё, загрузить одну модель, замерить видеопамять, запустить тест.
- `hybrid.py` — оценка конвейера целиком: правила для структурных полей, текстовая LLM для предмета, студии и франшизы, модель по превью для типа. Собирается из готовых результатов прогонов; основной и отложенный эталон оцениваются отдельно.
- `run_night.ps1` — прогон без участия человека: повтор замеров на GPU по всем 80 размеченным записям, гибрид, варианты только на CPU (`--gpu off`). Пишет в `_out/night_<дата>/{gpu,cpu}`: журнал с посторонней нагрузкой перед каждым шагом, пик видеопамяти по шагам (`vram_*.csv`), вывод шагов и сводки `report.txt`.

## Окружение

| Переменная | Назначение | По умолчанию |
|---|---|---|
| `LMS_URL` | адрес сервера LM Studio | `http://127.0.0.1:1234` |
| `LMS_EXE` | CLI `lms` | `lms` из `PATH` |
| `S8_PYTHON` | Python с пакетами из `requirements.txt` | `python` |
| `SEVENZIP` | `7z` для чтения списков архивов | `7z` из `PATH` |
| `HF_HOME` | кэш весов SigLIP2 | `_models/hf` |
| `S8_CONFIG` | локальный конфиг выборки и запросов | `_data/config.json` |
| `S8_GOLD` | эталон: `dev` (чётные, по ним писались правила), `holdout` (нечётные), `all` | `dev` |
| `S8_OUT` | каталог результатов прогона | `_out` |
| `S8_DEVICE` | устройство SigLIP2: `cuda` или `cpu` | `cuda`, если доступна |
| `S8_LIMIT` | взять только первые N записей (пробный прогон) | все |

Конфиг содержит квоты по каналам, префиксы каналов для взрослого контента и запросы теста C с номерами релевантных записей. В нём есть имена из коллекции, поэтому он лежит вне git. Его форма показана в `config.example.json`.

## Запуск

```
pip install -r spikes/ml_local/requirements.txt
lms server start
python -X utf8 spikes/ml_local/sample.py "<collection root>" data/inventory/<snapshot>.zip
python -X utf8 spikes/ml_local/meta.py <model key>            # test A, one model
powershell -File spikes/ml_local/run_meta.ps1 -Models <key1>,<key2>
python -X utf8 spikes/ml_local/rules.py                        # test A baseline
python -X utf8 spikes/ml_local/siglip_tags.py                  # test B1; HF_HUB_OFFLINE=1 after first run
python -X utf8 spikes/ml_local/vision.py <vlm key> [--with-text] [--gold-only]
powershell -File spikes/ml_local/run_vision.ps1
bash spikes/ml_local/run_search.sh [<embedding key> ...]       # test C
python -X utf8 spikes/ml_local/nlq.py <lms model key>          # test C2, model loaded in LM Studio
python -X utf8 spikes/ml_local/siglip_search.py [_out/nlq_<model>.jsonl]   # test C3
python -X utf8 spikes/ml_local/report.py
python -X utf8 spikes/ml_local/hybrid.py <meta_*.jsonl> --kind <siglip.jsonl> [--kind <vision_*.jsonl>]
python -X utf8 spikes/ml_local/mismatch.py embed | judge <vlm key> | score [_out/ocr_<model>.jsonl]   # test E
powershell -File spikes/ml_local/run_night.ps1 [-DelayMinutes N] [-Limit 4]
lms unload --all
```

Модели вызываются только через локальный LM Studio, в сеть данные не уходят. Ключи моделей и квантования приведены в RESULTS.md.

## Локальные данные (вне git, ADR-0029)

- `_data/previews/NNN.jpg` — уменьшенные превью; `_data/manifest.jsonl` — текстовый контекст ассетов; `_data/config.json` — конфиг.
- `gold.jsonl` — ручной эталон на 40 записей (чётные номера 0–78). `"?"` означает, что поле не оценивается.
- `gold_holdout.jsonl` — отложенный эталон на 40 записей (нечётные номера 1–79), размечен после того, как правила были написаны.
- `_out/` — ответы моделей и журналы прогонов.
- `_models/hf` — кэш весов SigLIP2 (около 1,5 ГБ).
- `_data/review/NNN/` — миниатюры 256 px всех внешних фото (до 8) и картинок из архивов (до 6) для страницы проверки теста E; сохраняются с согласия владельца, только локально.
- `_out/mismatch_report.html` — локальная страница визуальной проверки (`mismatch_report.py`): карточка на ассет, вердикт, все картинки, признаки, отметки «верно / не то фото / картинка от другого» с выгрузкой в JSON. Показывает реальные данные коллекции, не публиковать.
