# T-080. Аудит: импорт — план, исполнение, скан, архивный хост

**Исполнение:** по `AGENTS.md` в ветке `codex/T-080`.

**Статус:** ready · **Веха:** укрепление перед M5 (итог аудита T-061) · **Когда:** до T-075 (импорт из окна) · **Основание:** [отчёт 10](../reports/10_audit_before_M5.md), разделы 3 и 5; ADR-0011, ADR-0012, ADR-0040, ADR-0041; `docs/architecture/import_pipeline.md`, `docs/specifications/archive_host.md`; планы v1–v6 (опубликованы)

**Модель Codex:** GPT-6.2, High. Новый чат на задачу.

## Зачем

Независимый аудит T-061 нашёл в этой области 20 находок (с повторами сеанса B). Подробности каждой — нарушенный контракт, ожидание, факт, доказательства, воспроизведение, направление исправления — в исходном отчёте под тем же ID. Серьёзность — после пересмотра управляющим (отчёт 10, раздел 3).

## Находки

| ID | Класс | Серьёзность | Место (база `76e65da`) | Подробности |
|---|---|---|---|---|
| A3-001 | defect | high | `src/services/import/zip_execution.cpp, append_zip_execution,` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-002 | defect | high | `src/services/import/zip_scan.cpp, Inventory, обработка вложе` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-003 | defect | high | `src/services/import/run.cpp, формирование FileInput для файл` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-004 | defect | high | `src/services/import/run.cpp, deferred, lines: 120–132` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-005 | defect | medium | `src/services/import/run.cpp, формирование problem для EntryD` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-006 | defect | medium | `docs/specifications/archive_host.md, Transport / ошибки хост` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-007 | defect | medium | `src/services/import/scan.cpp, scan_sources / ScanEnd, lines:` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-008 | defect | medium | `src/services/import/scan.cpp, Scanner::file, lines: 332–348` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-009 | risk | medium | `src/application/common/import_service.cpp, run_import, lines` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-010 | risk | medium | `src/services/import/plan.cpp, source_path, lines: 619–630` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-012 | risk | medium | `src/services/import/scan.cpp, Scanner::file, lines: 291–307` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-013 | risk | medium | `src/services/import/scan.cpp, Scanner::walk, lines: 382–391,` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-014 | risk | medium | `src/storage/archive/host_client.cpp, ArchiveHostClient::open` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-015 | risk | medium | `src/storage/asset_zip/reader.cpp, parse_archive, lines: 99–1` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| A3-016 | risk | medium | `src/services/import/zip_scan.cpp, inventory_zip_entries, lin` | [A-A3-untrusted-input.md](../reports/t061/A-A3-untrusted-input.md) |
| B3-002 (повтор A3-008) | risk | medium | `src/services/import/scan.cpp, Scanner::file, lines: 332-348` | [B-B3-untrusted-input.md](../reports/t061/B-B3-untrusted-input.md) |
| B3-003 (повтор A3-013) | risk | medium | `src/services/import/scan.cpp, Scanner::walk, lines: 383-440` | [B-B3-untrusted-input.md](../reports/t061/B-B3-untrusted-input.md) |
| B3-004 (повтор A3-015) | risk | medium | `src/storage/asset_zip/reader.cpp, parse_archive, lines: 100-` | [B-B3-untrusted-input.md](../reports/t061/B-B3-untrusted-input.md) |
| B3-005 | risk | medium | `src/services/import/scan.cpp, Scanner::walk / Scanner::file,` | [B-B3-untrusted-input.md](../reports/t061/B-B3-untrusted-input.md) |
| B3-006 (повтор A3-006) | defect | low | `docs/specifications/archive_host.md, Limits and process life` | [B-B3-untrusted-input.md](../reports/t061/B-B3-untrusted-input.md) |

Номера строк в отчётах относятся к `76e65da`. Перед правкой исполнитель сверяет их с текущим `main`.

## Решения управляющего

- **A3-001…A3-004** — сначала. A3-001 (каталог `included` без `rename_reason`, а файл в нём переименован) и A3-003 (NFD-имя с диска) затрагивают записи о вводе. Если исправление требует нового значения в плане или манифесте, сначала остановка-сверка: планы v1–v6 и формат 1.0 опубликованы.
- **B3-005** (подмена источника ссылкой между проверкой и открытием): проверять тип у открытого дескриптора, а не по имени. Это тот же приём, что в хранении: `node_info` для открытого объекта.
- **A3-006 / B3-006** — документ хоста и поведение клиента приводятся в соответствие. Если меняется текст ошибки или `message_id` — строка в каталоге сообщений.
- Риски, требующие только больших входов (A3-013, A3-015, A3-016), — тест с генерированным входом и пределом, без длинных прогонов в `ctest` по умолчанию (метка `periodic`).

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

- `src/services/import/**`, `src/application/common/import_service.cpp`, `src/storage/archive/**`, `src/storage/asset_zip/reader.cpp`; тесты и корпус `tests/fixtures/import/**` (только новыми случаями); `docs/specifications/archive_host.md`.
- `docs/tasks/README.md` (статус), этот файл (отчёт).
