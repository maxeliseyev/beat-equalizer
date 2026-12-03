# Status

Updated: 2026-12-02
Stage: 2 (редактор в standalone)
Plan step: 8.2 — Save/Open sidecar v1
Branch: `feat/sidecar-schema`
PR: [#60, draft](https://github.com/maxeliseyev/beat-equalizer/pull/60)
Blockers: нет

## Done

- Crossfade и YAN9 smoke в `main` (#55, #56, #58); диагностика 7.4 в
  `main` (#59, `6795836`).
- WSOLA (7.5–7.6) отложена: не блокирует работу над файлом проекта.
- 8.1: схема sidecar v1, синтетические fixtures, тест контракта.
- 8.2: Save/Open sidecar v1 в Standalone (кнопки Save project / Open project),
  сериализация Document, загрузка аудио, восстановление detect-результатов.
  Release, Debug, тесты схемы и unit-тесты прошли.

## Now

- 8.3 — Relink: поиск стемов по fingerprint + имени, диалог при неудаче.

## Next

- 8.4 — Миграции схем (v2+).

## Resume

1. `git fetch && git switch feat/sidecar-schema`
2. Проверка формата — команда в [sidecar-v1.md](sidecar-v1.md).
3. После merge взять 8.3 отдельным срезом.

## Open

- Сравнительного A/B на других китах пока нет; WSOLA не планируется без
  отдельного показания. ADR самостоятельного Rust-движка `proposed`.
- Relink (8.3) пока заглушка — требует рекурсивного скана и UI.
