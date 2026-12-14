# T-083. Аудит: задания, ресурсы, журналы, реестр команд, основа

**Исполнение:** по `AGENTS.md` в ветке `codex/T-083`.

**Статус:** ready · **Веха:** укрепление перед M5 (итог аудита T-061) · **Когда:** до M5 (центр заданий и реестр команд GUI строятся на этом коде) · **Основание:** [отчёт 10](../reports/10_audit_before_M5.md), разделы 3 и 5; ADR-0015, ADR-0032, T-026, T-027, T-040; ТЗ §10.10 (К-68)

**Модель Codex:** GPT-6.2, High. Новый чат на задачу.

## Зачем

Независимый аудит T-061 нашёл в этой области 17 находок (с повторами сеанса B). Подробности каждой — нарушенный контракт, ожидание, факт, доказательства, воспроизведение, направление исправления — в исходном отчёте под тем же ID. Серьёзность — после пересмотра управляющим (отчёт 10, раздел 3).

## Находки

| ID | Класс | Серьёзность | Место (база `76e65da`) | Подробности |
|---|---|---|---|---|
| A6-001 | defect | high | `src/jobs/executor.cpp, ExecutorState::run / shutdown, lines:` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-002 | defect | high | `src/services/match/image_features.cpp, FeatureJob::run, line` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-003 | defect | high | `src/jobs/executor.cpp, ExecutorState::control, lines: 638–68` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-004 | defect | high | `src/jobs/executor.cpp, ExecutorState::run, lines: 514–528` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-005 | defect | medium | `src/jobs/executor.cpp, ExecutorState::shutdown / run, lines:` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-006 | defect | medium | `src/application/common/library_service.cpp, run_jobs / JobSe` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-007 | defect | medium | `src/jobs/resources.cpp, ResourceManager::acquire, lines: 145` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-009 | defect | medium | `src/automation/command_registry.cpp, CommandRegistry::invoke` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-010 | defect | medium | `src/foundation/log.cpp, error_json / serialize, lines: 126–1` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-012 | risk | medium | `src/foundation/paths.cpp, windows_node_data, lines: 195–209,` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-013 | risk | medium | `src/application/common/logging.cpp, quota, lines: 55–100` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-014 | risk | medium | `src/application/common/logging.cpp, FileLog::emit / open_fil` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-015 | risk | medium | `src/application/common/diagnostics.cpp, export_diagnostics, ` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-016 | risk | medium | `src/automation/command_registry.cpp, CommandRegistry::invoke` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-017 | risk | medium | `src/storage/db/job_store.cpp, StateJobStore::remove_finished` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-008 | defect | low | `src/jobs/executor.cpp, ExecutorState::report / launch, lines` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |
| A6-011 | defect | low | `src/foundation/text_encoding.cpp, text::encode, lines: 173–1` | [A-A6-jobs-foundation.md](../reports/t061/A-A6-jobs-foundation.md) |

Номера строк в отчётах относятся к `76e65da`. Перед правкой исполнитель сверяет их с текущим `main`.

## Решения управляющего

- **A6-004** (`std::terminate` при исключении, пока второй поток ещё `joinable`) — сначала: это падение процесса, а GUI держит исполнитель всё время работы.
- **A6-001, A6-002, A6-003, A6-005, A6-006** — состояния заданий после остановки и отмены: родитель и дети не расходятся, отмена повторяема, `jobs show` не теряет итог. Тесты с настоящим процессом по образцу T-037.
- **A6-009, A6-016** — реестр команд не пропускает исключения наружу и учитывает атрибуты `dangerous`/`scriptable`. На этом реестре будет строиться GUI (ADR-0044 п. 8), поэтому правила фиксируются тестами.
- **A6-010** — обрезка строк журнала не нарушает схему записи: обрезаются только свободные тексты, а значения из перечислений не обрезаются никогда.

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

- `src/jobs/**`, `src/automation/command_registry.cpp`, `src/foundation/**`, `src/application/common/logging.cpp`, `src/application/common/diagnostics.cpp`, `src/application/common/library_service.cpp`, `src/storage/db/job_store.cpp`; тесты рядом.
- `docs/tasks/README.md` (статус), этот файл (отчёт).
