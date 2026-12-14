# T-079. Аудит: индекс и библиотека — согласованность с ZIP, миграции, блокировки

**Исполнение:** по `AGENTS.md` в ветке `codex/T-079`.

**Статус:** ready · **Веха:** укрепление перед M5 (итог аудита T-061) · **Когда:** до M5, после T-078; раньше T-062 (те же файлы) · **Основание:** [отчёт 10](../reports/10_audit_before_M5.md), разделы 3 и 5; ADR-0007, ADR-0042, T-017/T-018/T-049; `schemas/sql/index.sql`, `state.sql`, `userdata.sql`

**Модель Codex:** GPT-6.2, Extra High. Новый чат на задачу.

## Зачем

Независимый аудит T-061 нашёл в этой области 17 находок (с повторами сеанса B). Подробности каждой — нарушенный контракт, ожидание, факт, доказательства, воспроизведение, направление исправления — в исходном отчёте под тем же ID. Серьёзность — после пересмотра управляющим (отчёт 10, раздел 3).

## Находки

| ID | Класс | Серьёзность | Место (база `76e65da`) | Подробности |
|---|---|---|---|---|
| A2-001 | defect | high | `src/services/catalog/indexer.cpp, Catalog::Impl::observe / ~` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-002 | defect | high | `src/services/catalog/indexer.cpp, Indexer::read, lines: 458–` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-003 | defect | high | `src/services/catalog/indexer.cpp, Indexer::verify, lines: 68` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-004 | defect | high | `src/storage/library/library.cpp, schema_present / open_datab` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-005 | defect | medium | `src/services/catalog/indexer.cpp, Indexer::sync, lines: 520–` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-006 | defect | medium | `src/storage/db/index_store.cpp, mark_row, lines: 184–196` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-007 | defect | medium | `src/services/catalog/indexer.cpp, list_candidates, lines: 18` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-008 | defect | medium | `src/storage/library/library.cpp, open_database, lines: 371–3` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-009 | defect | medium | `src/storage/library/library.cpp, Library::open / open_databa` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-010 | defect | medium | `src/storage/library/library.cpp, open_database, lines: 348–3` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-011 | defect | medium | `src/application/common/library_service.cpp, list_library, li` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-012 | defect | medium | `src/application/common/library_service.cpp, sync_library, li` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-013 | risk | medium | `src/storage/library/library.cpp, Library::check_database / m` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-014 | risk | medium | `src/storage/library/library.cpp, stale, lines: 310–317` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-015 | risk | medium | `src/storage/db/index_store.cpp, IndexTransaction::observed /` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-016 | risk | medium | `include/am/services/catalog/indexer.hpp, Indexer::features_ ` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |
| A2-017 | recommendation | medium | `src/application/common/library_service.cpp, rebuild_library,` | [A-A2-database-index.md](../reports/t061/A-A2-database-index.md) |

Номера строк в отчётах относятся к `76e65da`. Перед правкой исполнитель сверяет их с текущим `main`.

## Решения управляющего

- **A2-001** (два ZIP — одна строка индекса, `rebuild_required=0`) и **A2-002** (сверка `sync` по имени после чтения через дескриптор) — сначала. Индекс не должен считать себя согласованным, когда это не так.
- **A2-003** (`quick` скрывает найденное полной проверкой повреждение): статус `health` не понижается до `ok` проверкой более слабого уровня.
- **A2-004, A2-009, A2-010, A2-013, A2-014** (неполная схема, частичная миграция, отсутствующие строки `meta`): одно правило проверки схемы при открытии вместо разных ответов `info`, `list`, `sync`, `rebuild`.
- **A2-008** (`database is locked` без `open_read_only`) — в духе T-058: занятая база даёт ожидание или `am.library.locked`, а не сырую ошибку SQLite.
- **A2-011, A2-012** — `list` читает одним снимком (одна транзакция чтения).
- Схема `index.sqlite` не меняется без остановки-сверки.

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

- `src/services/catalog/**`, `src/storage/db/index_store.cpp`, `src/storage/library/library.cpp`, `src/application/common/library_service.cpp`; тесты рядом.
- `docs/tasks/README.md` (статус), этот файл (отчёт).
