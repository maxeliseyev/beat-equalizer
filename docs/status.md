# Status

Updated: 2026-11-30
Stage: 2 (редактор в standalone)
Plan step: этап 2 шаг 7.2 — Standalone `Export crossfade...`
Branch: `docs/rust-core`
PR: https://github.com/maxeliseyev/beat-equalizer/pull/51
Blockers: none

## Done

- PR #49 смёржен в `main` squash-коммитом `f4ce518` 2026-09-04:
  macOS onboarding prerequisites.
- Принят ADR `docs/decisions/rust-core.md`: volumetric входит как модуль
  динамики; порт alignment DSP на Rust не стартует; identity `Bteq`/`Algn`
  и `Bvlt`/`Lvld` не сливаются.
- Полный план композиции и очередь PR —
  `docs/sessions/2026-11-30-rust-core-feasibility.md`.
- `VERSION` 0.28.2, `CHANGELOG.md` обновлён. Код DSP/doc/plugin не менялся.

## Now

- Документационное решение в PR #51.
- Следующий продуктовый шаг по-прежнему 7.2, этот PR его не заменяет.

## Next

После merge этого PR — этап 2 шаг 7.2: Standalone `Export crossfade...`
поверх adapter + `CrossfadeRenderer`. Параллельно допустим Track 0
(onset-vectors на C++), без Rust в этом репо.

## Resume

1. `git fetch && git checkout docs/rust-core && git pull`
2. Читать `docs/decisions/rust-core.md`
3. После merge: шаг 7.2 по `docs/drum-editor-plan.md` §9

## Open

- Crossfade-render ещё не доступен из UI/export.
- YAN9 crossfade gate ещё не выполнен.
- WSOLA на decay ещё не реализован.
- Sidecar JSON и RPP export зафиксированы в плане, но не реализованы.
- Track 0 (потребление `contract/onset-vectors/` equalizer-детектором)
  ещё не начат.
