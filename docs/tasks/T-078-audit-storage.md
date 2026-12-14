# T-078. Аудит: хранение — протокол фиксации, восстановление, сброс каталогов

**Исполнение:** по `AGENTS.md` в ветке `codex/T-078`.

**Статус:** ready · **Веха:** укрепление перед M5 (итог аудита T-061) · **Когда:** до M5, первой · **Основание:** [отчёт 10](../reports/10_audit_before_M5.md), разделы 3 и 5; ADR-0006, ADR-0025, ADR-0031, ADR-0036 п. 4; `docs/architecture/fs_support.md`

## Зачем

Независимый аудит T-061 нашёл в этой области 17 находок (с повторами сеанса B). Подробности каждой — нарушенный контракт, ожидание, факт, доказательства, воспроизведение, направление исправления — в исходном отчёте под тем же ID. Серьёзность — после пересмотра управляющим (отчёт 10, раздел 3).

## Находки

| ID | Класс | Серьёзность | Место (база `76e65da`) | Подробности |
|---|---|---|---|---|
| A1-002 | defect | critical | `src/storage/commit/protocol.cpp, recover, lines: 832–838, 87` | [A-A1-storage-integrity.md](../reports/t061/A-A1-storage-integrity.md) |
| A1-001 | defect | high | `src/storage/commit/protocol.cpp, commit_zip, lines: 552–561` | [A-A1-storage-integrity.md](../reports/t061/A-A1-storage-integrity.md) |
| A1-003 | defect | high | `src/storage/commit/protocol.cpp, commit_zip, lines: 429–439,` | [A-A1-storage-integrity.md](../reports/t061/A-A1-storage-integrity.md) |
| A1-004 | defect | high | `src/storage/commit/protocol.cpp, recover, lines: 822–825, 87` | [A-A1-storage-integrity.md](../reports/t061/A-A1-storage-integrity.md) |
| A1-006 | defect | high | `src/storage/repository/repository.cpp, AssetRepository::copy` | [A-A1-storage-integrity.md](../reports/t061/A-A1-storage-integrity.md) |
| A1-007 | risk | high | `src/storage/repository/repository.cpp, rebase, lines: 1520–1` | [A-A1-storage-integrity.md](../reports/t061/A-A1-storage-integrity.md) |
| A1-008 | risk | high | `src/storage/commit/protocol.cpp, commit_lifecycle, lines: 64` | [A-A1-storage-integrity.md](../reports/t061/A-A1-storage-integrity.md) |
| A1-009 | risk | high | `src/storage/commit/protocol.cpp, preserve_file, lines: 218–2` | [A-A1-storage-integrity.md](../reports/t061/A-A1-storage-integrity.md) |
| A1-010 | risk | high | `src/storage/repository/repository.cpp, AssetRepository::open` | [A-A1-storage-integrity.md](../reports/t061/A-A1-storage-integrity.md) |
| A1-012 | risk | high | `src/storage/commit/protocol.cpp, recover, lines: 835–838, 85` | [A-A1-storage-integrity.md](../reports/t061/A-A1-storage-integrity.md) |
| B1-001 | defect | high | `src/storage/commit/protocol.cpp, replace_file, lines: 272-30` | [B-B1-storage-integrity.md](../reports/t061/B-B1-storage-integrity.md) |
| B1-002 (повтор A1-007) | defect | high | `src/storage/repository/repository.cpp, rebase, lines: 1520-1` | [B-B1-storage-integrity.md](../reports/t061/B-B1-storage-integrity.md) |
| B1-004 | risk | high | `src/storage/commit/protocol.cpp, layout / replace_file, line` | [B-B1-storage-integrity.md](../reports/t061/B-B1-storage-integrity.md) |
| B1-005 (повтор A1-008) | risk | high | `src/storage/commit/protocol.cpp, move_no_replace / commit_li` | [B-B1-storage-integrity.md](../reports/t061/B-B1-storage-integrity.md) |
| A1-005 | defect | medium | `src/storage/commit/protocol.cpp, recover, lines: 878–890, 90` | [A-A1-storage-integrity.md](../reports/t061/A-A1-storage-integrity.md) |
| A1-011 | defect | medium | `src/storage/fs/publish.cpp, publish_no_replace, lines: 73–88` | [A-A1-storage-integrity.md](../reports/t061/A-A1-storage-integrity.md) |
| B1-003 (повтор A1-005) | defect | medium | `src/storage/commit/protocol.cpp, recover, lines: 874-890` | [B-B1-storage-integrity.md](../reports/t061/B-B1-storage-integrity.md) |

Номера строк в отчётах относятся к `76e65da`. Перед правкой исполнитель сверяет их с текущим `main`.

## Решения управляющего

- **A1-002 — первой.** Перенос библиотеки с незавершённой фиксацией не должен удалять проверенный ZIP. Тест: настоящий перенос каталога библиотеки между шагами фиксации (внедрённый сбой по образцу T-036), затем открытие под новым путём.
- **Сброс каталогов** (A1-008, A1-009, A1-012, B1-004, B1-005): одно общее правило вместо точечных правок. После создания, переименования или удаления имени сбрасывается каталог, где имя изменилось, а после создания каталога — и его родитель. Это правило дописывается в `fs_support.md`. Тесты — внедрённые сбои между операцией и сбросом: журнал не переходит в `committed`/`indexed`, пока сброс не выполнен.
- **Публикация без замены** (A1-001, B1-001): создание и замена публикуют так, чтобы чужой объект под тем же именем не мог быть молча заменён, и проверяют идентичность до потери старого имени. Если на какой-то ФС этого нельзя гарантировать, нужна явная диагностика `publish_unsupported` (как в T-038), а не замена.
- **A1-004 (WSL против Windows)** — разобрать причину. Если это известная особенность drvfs (T-040, T-054), отклонение с тестом-пробой по тому же образцу.
- **A1-010** (у `AssetRepository::open` нет связи с владельцем записи). Если исправление меняет публичное API репозитория, сначала остановка-сверка по п. 4 `AGENTS.md` с вариантами.
- Попутно проверить замечание приёмки T-041: `recover` сообщает `rolled_back` для изменённой цели `committed/indexed`. Если всё ещё так — исправить здесь.

## Общие правила (отчёт 10, раздел 5)

1. **Сначала воспроизведение.** Для каждой находки — тест, который падает на текущем коде. Для рисков, где падение требует отказа питания или гонки ОС, — тест с внедрённым сбоем (образец T-036) или обоснование, почему тест невозможен.
2. Затем исправление и тот же тест, но уже зелёный.
3. **Отклонение допустимо**, если находки нет: это доказывается тестом или ссылкой на код и контракт.
4. Опубликованные контракты (схема 1.0, golden ZIP, `backup.v1`, планы v1–v6, `match-result.v1`, `relations.v1`, `lookup-result.v1`) не меняются. Если без этого нельзя — остановка по п. 4 `AGENTS.md`.
5. Находку, которая оказалась частью другой области, исполнитель не правит здесь. Он записывает её в отчёт с указанием задачи (T-078…T-084, T-062…T-065).
6. Тесты-воспроизведения получают `RecordProperty("req", ...)` по требованию, которое нарушала находка (если оно есть в `acceptance_matrix.md`), и имя с ID находки в комментарии.

## Результат и критерии приёмки

1. В отчёте задачи — таблица «находка → тест → исход (исправлено / отклонено / перенесено) → коммит».
2. Все тесты-воспроизведения зелёные, существующие тесты не ослаблены.
3. Обязательные прогоны по `AGENTS.md`: Windows и Linux (WSL). Повтор ×10 новых тестов, если в них есть процессы или потоки.
4. Опубликованные контракты не изменились: golden ZIP, `schema_check`, `golden_regen_check`, побайтовые сравнения из прежних задач.

## Файлы

- `src/storage/commit/**`, `src/storage/repository/**`, `src/storage/fs/**`, `src/storage/library/**`, `src/storage/db/state_journal.cpp`; тесты рядом; `docs/architecture/fs_support.md`.
- `docs/tasks/README.md` (статус), этот файл (отчёт).
