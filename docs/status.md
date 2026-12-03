# Status

Updated: 2026-12-02
Stage: 2 (редактор в standalone)
Plan step: 8.3 — Relink sidecar v1
Branch: `feat/sidecar-schema`
PR: [#61](https://github.com/maxeliseyev/beat-equalizer/pull/61)
Blockers: нет
Plan step: 8.1 — схема sidecar v1
Branch: `feat/sidecar-schema`
PR: [#60, draft](https://github.com/maxeliseyev/beat-equalizer/pull/60)
Blockers: нет для 8.1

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

## Now

- 8.4 — Миграции схем (v2+).

## Next

- 8.4 — Миграции схем (v2+).

## Now

- 8.1 готов на ветке: [sidecar v1](sidecar-v1.md), схема, синтетические
  fixtures и тест контракта. Save/Open не добавлялись. Тесты схемы,
  Release и Debug прошли. [Заметка сессии](sessions/2026-12-02-sidecar-schema.md).

## Next

- Шаг 8.2 — Save/Open проекта на базе sidecar v1.

## Resume

1. `git fetch && git switch feat/sidecar-schema`
2. Проверка формата — команда в [sidecar-v1.md](sidecar-v1.md).
3. После merge взять 8.4 отдельным срезом.
3. После merge взять 8.2 отдельным срезом по дорожной карте.

## Open

- Сравнительного A/B на других китах пока нет; WSOLA не планируется без
  отдельного показания. ADR самостоятельного Rust-движка `proposed`.
- Миграции (8.4) не начато.
