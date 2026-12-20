# T-081. Аудит: резервные копии, восстановление, экспорт

**Исполнение:** по `AGENTS.md` в ветке `codex/T-081`.

**Статус:** ready · **Веха:** укрепление перед M5 (итог аудита T-061) · **Когда:** до T-074 (резервная копия из окна) · **Основание:** [отчёт 10](../reports/10_audit_before_M5.md), разделы 3 и 5; ADR-0030, T-038…T-041, T-055/T-056; `docs/specifications/backup.md` (`backup.v1` опубликован), `docs/architecture/export.md`

**Модель Codex:** Astra 6.3, High (уточнено управляющим 2026-12-20: та же модель, что в T-090/T-091). Новый чат на задачу.

## Зачем

Независимый аудит T-061 нашёл в этой области 18 находок (с повторами сеанса B). Подробности каждой — нарушенный контракт, ожидание, факт, доказательства, воспроизведение, направление исправления — в исходном отчёте под тем же ID. Серьёзность — после пересмотра управляющим (отчёт 10, раздел 3).

## Находки

| ID | Класс | Серьёзность | Место (база `76e65da`) | Подробности |
|---|---|---|---|---|
| A4-001 | defect | high | `src/services/backup/verify.cpp, structure, lines: 14–28` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |
| A4-002 | defect | high | `src/application/common/export_service.cpp, export_assets, li` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |
| A4-003 | defect | high | `src/services/backup/verify.cpp, structure / check, lines: 23` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |
| A4-004 | defect | high | `src/storage/library/library.cpp, schema_present / inspect_us` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |
| A4-005 | defect | high | `src/services/backup/restore_assets.cpp, restore_assets, line` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |
| A4-006 | defect | high | `src/services/export/run.cpp, relative_file / execute, lines:` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |
| A4-007 | defect | high | `src/services/export/run.cpp, ExportAsset::run / validate_req` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |
| A4-011 | risk | high | `src/services/backup/restore.cpp, detail::restore_impl, lines` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |
| A4-013 | risk | high | `src/services/backup/create.cpp, create / публикация копии, l` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |
| A4-009 | defect | medium | `src/services/export/run.cpp, execute / validate_request, lin` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |
| A4-010 | risk | medium | `src/storage/library/backup.cpp, queue_backup_schedule, lines` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |
| A4-012 | risk | medium | `src/services/backup/restore.cpp, detail::restore_impl, lines` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |
| A4-014 | risk | medium | `src/services/backup/restore.cpp, damaged_assets / detail::re` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |
| A4-015 | risk | medium | `src/storage/export/prepare.cpp, prepare, lines: 204–215, 243` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |
| A4-018 | defect | medium | `src/application/common/export_service.cpp, outcome / export_` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |
| A4-008 | defect | low | `src/services/backup/verify.cpp, check, lines: 47–67` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |
| A4-016 | defect | low | `docs/specifications/backup.md, Задание и расписание, lines: ` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |
| A4-017 | defect | low | `src/services/backup/create.cpp, create / checkpoint публикац` | [A-A4-backup-export.md](../reports/t061/A-A4-backup-export.md) |

Номера строк в отчётах относятся к `76e65da`. Перед правкой исполнитель сверяет их с текущим `main`.

## Решения управляющего

- **A4-001, A4-003, A4-004** — проверка резервной копии и сам ассет должны давать один ответ: копия, которую `verify-backup` признала верной, восстанавливается, а ассет, прошедший проверку, копируется. Формат `backup.v1` не меняется; если без этого нельзя — остановка-сверка.
- **A4-002** (`export` запускает чужие задания импорта из очереди) — экспорт выполняет только свои задания.
- **A4-006** (экспорт пишет и файл, и каталог с одним именем) — конфликт имён на выходе обнаруживается до записи, правило переименования — как в T-033.
- **A4-005** (связи при восстановлении без `sync`) — согласовать с T-079: восстановление не должно зависеть от того, синхронизирован ли индекс.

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

- `src/services/backup/**`, `src/services/export/**`, `src/storage/export/**`, `src/storage/library/backup.cpp`, `src/application/common/export_service.cpp`; тесты рядом; `docs/specifications/backup.md` (только уточнения текста, без изменения формата).
- `docs/tasks/README.md` (статус), этот файл (отчёт).
