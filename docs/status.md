# Status

Updated: 2026-11-30
Stage: 2 (редактор в standalone)
Plan step: этап 2 шаг 7.2 — Standalone `Export crossfade...`
Branch: `docs/rust-core`
PR: https://github.com/maxeliseyev/beat-equalizer/pull/51
Updated: 2026-09-05
Stage: 2 (редактор в standalone)
Plan step: продуктовая дорожная карта этапов 2+
Branch: `docs/product-roadmap`
PR: #50 draft — https://github.com/maxeliseyev/beat-equalizer/pull/50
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
  macOS onboarding prerequisites зафиксированы в документации.
- Ветка `docs/product-roadmap` начата от актуального `main`.
- `docs/drum-editor-plan.md` расширен: этапы 2–5 получили продуктовые срезы,
  gates, релизную линию и post-v1 discovery-очередь.
- Reaper `.RPP` export убран из этапа 2 и оставлен delivery-адаптером этапа 4.
- `VERSION` поднят до `0.28.2`, `CHANGELOG.md` и handoff обновлены.
- `rtk git diff --check` и `rtk make test` зелёные.

## Now

- Документационная правка готова; draft PR #50 открыт.
- Код DSP/doc/plugin и поведение приложения не менялись.

## Next

- После merge продолжить этап 2, шаг 7.2: Standalone
  `Export crossfade...` поверх adapter + `CrossfadeRenderer`.

## Resume

1. `git fetch && git checkout docs/product-roadmap && git pull`
2. Читать секцию 9 в `docs/drum-editor-plan.md`
3. `rtk git diff --check && rtk make test`
4. Проверить PR #50; после merge начать Standalone `Export crossfade...`.

## Open

- Crossfade-render ещё не доступен из UI/export.
- YAN9 crossfade gate ещё не выполнен.
- WSOLA на decay ещё не реализован.
- Sidecar JSON и RPP export зафиксированы в плане, но не реализованы.
- Track 0 (потребление `contract/onset-vectors/` equalizer-детектором)
  ещё не начат.
