# Status

Updated: 2026-12-02
Stage: 2 (редактор в standalone)
Plan step: 8.4 — Миграции схем (v2+)
Branch: `main` (PR #61 merged)
Blockers: нет

## Done

- Crossfade и YAN9 smoke в `main` (#55, #56, #58); диагностика 7.4 в
  `main` (#59, `6795836`).
- WSOLA (7.5–7.6) отложена: не блокирует работу над файлом проекта.
- 8.1: схема sidecar v1, синтетические fixtures, тест контракта.
- 8.2: Save/Open sidecar v1 в Standalone (кнопки Save project / Open project),
  сериализация Document, загрузка аудио, восстановление detect-результатов.
- 8.3: Relink — рекурсивный поиск файлов по SHA-256 fingerprint + имени,
  диалог выбора при неоднозначности/отсутствии, обновление путей и отпечатков.
  Release, Debug, тесты схемы и unit-тесты прошли.
- PR #61 влит в `main` (`1acbafc`).

## Now

- 8.4 — Миграции схем (v2+).

## Next

- 8.4 — Миграции схем (v2+).

## Resume

1. `git checkout main && git pull`
2. Создать ветку для 8.4: `git switch -c feat/sidecar-migrations`
3. Начать с поддержки версионирования схемы в загрузчике.

## Open

- Сравнительного A/B на других китах пока нет; WSOLA не планируется без
  отдельного показания. ADR самостоятельного Rust-движка `proposed`.
- Миграции (8.4) не начато.