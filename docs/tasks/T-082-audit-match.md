# T-082. Аудит: совпадения, lookup, реестр заключений

**Исполнение:** по `AGENTS.md` в ветке `codex/T-082`.

**Статус:** ready · **Веха:** укрепление перед M5 (итог аудита T-061) · **Когда:** до T-073 (сведения и правка в окне) · **Основание:** [отчёт 10](../reports/10_audit_before_M5.md), разделы 3 и 5; ADR-0042; `relations.v1`, `lookup-result.v1`, `match-result.v1` (опубликованы)

**Модель Codex:** Astra 6.3, High. Новый чат на задачу.

## Зачем

Независимый аудит T-061 нашёл в этой области 10 находок (с повторами сеанса B). Подробности каждой — нарушенный контракт, ожидание, факт, доказательства, воспроизведение, направление исправления — в исходном отчёте под тем же ID. Серьёзность — после пересмотра управляющим (отчёт 10, раздел 3).

## Находки

| ID | Класс | Серьёзность | Место (база `76e65da`) | Подробности |
|---|---|---|---|---|
| A5-001 | defect | high | `src/services/match/relations.cpp, import_document, lines: 33` | [A-A5-matches.md](../reports/t061/A-A5-matches.md) |
| A5-002 | defect | high | `src/services/match/relations.cpp, decisions / Relations::run` | [A-A5-matches.md](../reports/t061/A-A5-matches.md) |
| A5-003 | defect | high | `src/services/match/lookup.cpp, objects / Service::find_for_o` | [A-A5-matches.md](../reports/t061/A-A5-matches.md) |
| A5-005 | defect | high | `src/services/match/lookup.cpp, objects / Service::find_for_o` | [A-A5-matches.md](../reports/t061/A-A5-matches.md) |
| A5-010 | risk | high | `src/services/match/relations.cpp, Relations::verdict / Relat` | [A-A5-matches.md](../reports/t061/A-A5-matches.md) |
| A5-012 | risk | high | `src/services/match/match.cpp, Engine::connect / Engine::run,` | [A-A5-matches.md](../reports/t061/A-A5-matches.md) |
| A5-006 | defect | medium | `src/services/match/lookup.cpp, objects, lines: 107–121, 216–` | [A-A5-matches.md](../reports/t061/A-A5-matches.md) |
| A5-007 | defect | medium | `src/services/match/lookup.cpp, objects, lines: 280–289` | [A-A5-matches.md](../reports/t061/A-A5-matches.md) |
| A5-009 | defect | medium | `src/services/match/relations.cpp, import_document / Relation` | [A-A5-matches.md](../reports/t061/A-A5-matches.md) |
| A5-011 | risk | medium | `src/services/match/relations.cpp, Relations::run, lines: 531` | [A-A5-matches.md](../reports/t061/A-A5-matches.md) |

Номера строк в отчётах относятся к `76e65da`. Перед правкой исполнитель сверяет их с текущим `main`.

## Решения управляющего

- **A5-002, A5-010** — заключение должно устаревать после замены содержимого ассета (ADR-0042: устаревание выводится при чтении). Эта находка заменяет п. 2 T-065: там предлагалось только описать поведение `--hide-decided`.
- **A5-001** (импорт реестра меняет местами стороны пары) — тест на направленную связь с обеих сторон; исправление не меняет `relations.v1`.
- **A5-003** (`lookup` неполной поставки даёт `complete`/`set_equal`) — согласовать с правилом полноты T-043 (V-6).
- **A5-012** (двойное хранение рёбер в `Engine`) — замер памяти до и после на 100 тыс. (`tests/performance`).
- **Д-1 (перенесено из T-065 п. 3, 2026-12-17).** `guard()` в `relations.cpp` превращает любое непредвиденное исключение в `am.relations.file_invalid`, и сообщение вводит в заблуждение. Ожидаемые ошибки чтения файла связей остаются как есть. Остальные исключения дают `Errc::internal` / `am.internal`, как в других сервисах (`foundation/error.cpp`, `match_service.cpp`). Нужен тест с внедрённым исключением. Выдача `relations` на существующих тестах не меняется, кроме `message_id` в непредвиденном случае.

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

- `src/services/match/**`, `src/processing/image/**` (только если нужно для A5-*), тесты рядом, `docs/user/cli.md`.
- `docs/tasks/README.md` (статус), этот файл (отчёт).
