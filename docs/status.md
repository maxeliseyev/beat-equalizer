# Status

Updated: 2026-11-30
Stage: 2 (редактор в standalone)
Plan step: Track 0.1 — контракт онсетов; продуктовый шаг 7.2 не меняется
Branch: `test/onset-vector-contract`
PR: [#53, draft](https://github.com/maxeliseyev/beat-equalizer/pull/53)
Blockers: нет для 7.2 и Track 0

## Done

- В `main` влиты crossfade renderer и adapter (#46, #48), ADR Rust (#51)
  и [план исполнения](rust-core-execution.md) (#52, `6924a6d`).

## Now

- Track 0.1 готов на ветке: [C++-baseline](../tests/contract/onset-vectors/README.md)
  на шести общих сценариях, без смены детектора. Release и Debug зелёные.
- [Заметка сессии](sessions/2026-11-30-onset-vector-contract.md): baseline и
  долгосрочная цель самостоятельного Rust-движка.

## Next

- Продуктовый шаг 7.2: отдельный Standalone `Export crossfade...` поверх
  adapter и `CrossfadeRenderer`. По Track 0 после тестов — 0.2 (маппинг).

## Resume

1. `git fetch && git switch test/onset-vector-contract`
2. Запустить `make test` и `build/release/tests/beat_tests '[contract]'`.
3. После merge продолжить по §1 [плана исполнения](rust-core-execution.md).

## Open

- Интеграция левелера ждёт полного DAW gate и публичного gain API в Volumetric.
- Долгосрочная цель — самостоятельный Rust-движок с минимумом C++; для
  снятия текущего ограничения на порт нужен отдельный ADR и критерии перехода.
