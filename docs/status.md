# Status

Updated: 2026-11-30
Stage: 2 (редактор в standalone)
Plan step: этап 2, шаг 7.2 — Standalone `Export crossfade...`
Branch: `docs/rust-core-execution`
PR: [#52, draft](https://github.com/maxeliseyev/beat-equalizer/pull/52)
Blockers: нет для 7.2 и Track 0

## Done

- В `main` влиты crossfade renderer и adapter (#46, #48), продуктовая
  дорожная карта (#50, `8483dd4`) и ADR Rust (#51, `f510196`).

## Now

- На документационной ветке — [план исполнения интеграции динамики](rust-core-execution.md).
  Код DSP/doc/plugin не менялся. `make test` и `make CONFIG=debug test`
  зелёные. Порт alignment DSP не запланирован.

## Next

- Продуктовый шаг 7.2: вывести отдельный `Export crossfade...` поверх adapter
  и `CrossfadeRenderer`. Track 0 можно делать параллельно отдельным PR.

## Resume

1. `git fetch && git switch docs/rust-core-execution` — сверить план с ADR.
2. После merge открыть отдельную ветку от актуального `main` для 7.2 по
   [дорожной карте](drum-editor-plan.md#этап-2--редактор-события-и-по-ударное-выравнивание).

## Open

- Интеграция Rust-левелера ждёт подтверждённого DAW gate и публичного
  gain API в `beat-volumetric`. Это не блокирует этап 2.
