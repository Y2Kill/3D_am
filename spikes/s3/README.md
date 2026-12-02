# S3. Кодировки имён ZIP

Спайк вехи M0 (roadmap, «S3»). Вопрос: насколько надёжно ядро декодирует имена записей входных ZIP без флага UTF-8 (ADR-0012, шаги 3–4) и что менять. Итоги — [RESULTS.md](RESULTS.md).

## Инструменты

- `tools/survey.py` — читает только центральные каталоги ZIP коллекции (чтение на месте, без извлечения) и считает классы имён.
- `tools/from_inventory.py` — восстанавливает исходные байты имён из снимка инвентаризации 2026-11-05 (CP437 в Python `zipfile` обратим). Снимок читается в памяти.
- `src/guess_harness.cpp` — обвязка над **исходником продукта** `src/foundation/text_encoding.cpp`.
- `tools/synth_eval.py` — синтетические имена 3D-моделей (ru, zh, ja, ko, западные) в устаревших кодировках; прогон через обвязку.
- `tools/archive_proto.py` — прототип решения «одна кодировка на архив» (не код продукта).
- `tools/holdout.py` — отложенные слова и архивы из 1, 3, 12 имён для обоих подходов.

## Запуск

```
python -X utf8 -I spikes/s3/tools/survey.py "<collection root>" .cache/s3/survey.json
python -X utf8 -I spikes/s3/tools/from_inventory.py data/inventory/<snapshot>.zip .cache/s3/inventory_names.json
wsl g++ -std=c++20 -O1 -Iinclude spikes/s3/src/guess_harness.cpp src/foundation/text_encoding.cpp -o .cache/s3/guess_harness
python -X utf8 -I spikes/s3/tools/synth_eval.py <harness> .cache/s3/synth_eval.json --wsl
python -X utf8 -I spikes/s3/tools/archive_proto.py .cache/s3/archive_proto.json
python -X utf8 -I spikes/s3/tools/holdout.py <harness> --wsl
```

Из Git Bash путь к обвязке в WSL передавать с `MSYS_NO_PATHCONV=1`.
