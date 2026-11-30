# Status

Updated: 2026-11-30
Stage: 2 (редактор в standalone)
Plan step: 7.2 — Standalone `Export crossfade...`
Branch: `feat/crossfade-export`
PR: [#55, draft](https://github.com/maxeliseyev/beat-equalizer/pull/55)
Blockers: для 7.3 нужен `BEAT_REAL_KIT_DIR` и слуховой прогон

## Done

- В `main` влиты crossfade renderer и adapter (#46, #48), контракт
  онсетов (#53) и [ADR-предложение Rust-движка](decisions/rust-engine-target.md)
  (#54, `40332a8`).

## Now

- Шаг 7.2 готов на ветке: отдельный `Export crossfade...` после Detect.
  Release, Debug и GUI-тесты зелёные; Release Standalone запускался.
  [Заметка сессии](sessions/2026-11-30-crossfade-export.md).

## Next

- После 7.2 — шаг 7.3: сравнение static/glide/crossfade на YAN9 и слуховой
  протокол. Track 0.2 (маппинг событий) независим.

## Resume

1. `git fetch && git switch feat/crossfade-export`
2. `make test && make test-gui`; целевой кейс — `[crossfade-export]` в
   `build/release/tests/beat_gui_tests`.
3. После merge выполнить 7.3 по [дорожной карте](drum-editor-plan.md#этап-2--редактор-события-и-по-ударное-выравнивание).

## Open

- ADR Rust-движка пока `proposed`. Alignment-порт не начат.
