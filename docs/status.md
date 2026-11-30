# Status

Updated: 2026-11-30
Stage: 2 (редактор в standalone)
Plan step: архитектура будущего Rust-движка; продуктовый шаг 7.2 не меняется
Branch: `docs/rust-engine-target`
PR: [#54, draft](https://github.com/maxeliseyev/beat-equalizer/pull/54)
Blockers: нет для 7.2 и Track 0.2

## Done

- В `main` влиты ADR интеграции Volumetric (#51), план исполнения (#52)
  и C++-baseline онсетов (#53, `6eb2886`).

## Now

- На документационной ветке — [ADR-предложение](decisions/rust-engine-target.md)
  о самостоятельном Rust-движке и [заметка сессии](sessions/2026-11-30-rust-engine-target.md).
  Реализация alignment-порта не начата. Release и Debug — зелёные.

## Next

- Продуктовый шаг 7.2: отдельный Standalone `Export crossfade...` поверх
  adapter и `CrossfadeRenderer`. По Track 0 — 0.2 (маппинг событий).

## Resume

1. `git fetch && git switch docs/rust-engine-target`
2. Проверить предложение отдельно от действующего ADR интеграции: целевая
   граница, B.0 после crossfade gate, отдельное переключение и удаление.

## Open

- Порт ждёт отдельного принятия архитектуры и выполнения условий старта.
- Интеграция левелера ждёт DAW gate и публичного gain API в Volumetric.
