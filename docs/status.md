# Status

Updated: 2026-12-02
Stage: 2 (редактор в standalone)
Plan step: 8.4 — Миграции схем (v2+)
Branch: `feat/sidecar-migrations`
PR: none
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
- 8.4 (в прогрессе): `detectSchemaVersion`, `migrate` в `SidecarSerializer`,
  `kCurrentSidecarSchemaVersion = 1`. Загрузчик теперь проверяет версию и
  мигрирует (пока no-op для v1→v1). Release, Debug, тесты прошли.

## Now

- 8.4 — Миграции схем (v2+): инфраструктура готова, ждём v2 схемы.

## Next

- Когда появится v2 схемы: добавить `migrateV1toV2`, обновить `kCurrentSidecarSchemaVersion`,
  тест round-trip v1→v2→v1.

## Resume

1. `git fetch && git switch feat/sidecar-migrations`
2. Release/Debug тесты проходят. `make test`.

## Open

- Сравнительного A/B на других китах пока нет; WSOLA не планируется без
  отдельного показания. ADR самостоятельного Rust-движка `proposed`.
- v2 схемы не существует — миграция v1→v2 будет добавлена когда понадобится.