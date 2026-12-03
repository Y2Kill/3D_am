# S8. Локальные модели для каталога

Спайк вехи M11 (ТЗ §11, этапы A и E §11.5). Вопрос: какие задачи каталога решает локальная модель на доступной видеокарте (ноутбучная, 6 ГБ), где хватает правил без ML и при каких задачах оправдана карта на 16 ГБ. Результаты — сведения для решения, а не норматив (ТЗ §11.5.5, §14.9.13). Итоги — [RESULTS.md](RESULTS.md).

## Тесты

- **A** — метаданные из имени папки и списка файлов архива: студия, предмет, франшиза, масштабы, предподдержки, NSFW, тип ассета. `meta.py` (LLM), `rules.py` (базовые правила без ML).
- **B1** — тип ассета и NSFW по превью без LLM: zero-shot SigLIP2. `siglip_tags.py`.
- **B2** — то же по превью vision-LLM, плюс теги и описание по-русски. `vision.py`.
- **C** — поиск по-русски по английским именам: эмбеддинги, recall@k. `search.py`.

## Инструменты

- `sample.py` — выборка из коллекции **только на чтение**. Берёт по одному превью на ассет (уменьшено до 512 px) и пишет манифест: имя папки, файлы, список записей архивов через `7z l -slt` без извлечения.
- `common.py` — загрузка данных, клиент LM Studio (OpenAI-совместимый API, `response_format: json_schema`), замер времени.
- `report.py` — сводка по `_out/*.jsonl` с пересчётом по текущему эталону.
- `run_meta.ps1`, `run_vision.ps1`, `run_search.sh` — прогоны по моделям: выгрузить всё, загрузить одну модель, замерить видеопамять, запустить тест.

## Окружение

| Переменная | Назначение | По умолчанию |
|---|---|---|
| `LMS_URL` | адрес сервера LM Studio | `http://127.0.0.1:1234` |
| `LMS_EXE` | CLI `lms` | `lms` из `PATH` |
| `S8_PYTHON` | Python с пакетами из `requirements.txt` | `python` |
| `SEVENZIP` | `7z` для чтения списков архивов | `7z` из `PATH` |
| `HF_HOME` | кэш весов SigLIP2 | `_models/hf` |
| `S8_CONFIG` | локальный конфиг выборки и запросов | `_data/config.json` |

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
python -X utf8 spikes/ml_local/report.py
lms unload --all
```

Модели вызываются только через локальный LM Studio, в сеть данные не уходят. Ключи моделей и квантования приведены в RESULTS.md.

## Локальные данные (вне git, ADR-0029)

- `_data/previews/NNN.jpg` — уменьшенные превью; `_data/manifest.jsonl` — текстовый контекст ассетов; `_data/config.json` — конфиг.
- `gold.jsonl` — ручной эталон на 40 записей (чётные номера 0–78). `"?"` означает, что поле не оценивается.
- `_out/` — ответы моделей и журналы прогонов.
- `_models/hf` — кэш весов SigLIP2 (около 1,5 ГБ).
