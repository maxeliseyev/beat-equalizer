# Status

Updated: 2026-12-01
Stage: 2 (редактор в standalone)
Plan step: 7.4 — decision model и Advanced-диагностика
Branch: `feat/edit-decision-diagnostics`
PR: [#59, draft](https://github.com/maxeliseyev/beat-equalizer/pull/59)
Blockers: нет для диагностик

## Done

- Шаг 7.2 в `main` (#55); числовой и слуховой smoke YAN9 в `main`
  (#56, #58 `8fd1d79`). Static остаётся базой сравнения.
- Track 0.2 (импорт онсетов) в `main` (#57).

## Now

- 7.4 готов на ветке: кандидаты для соседних событий показаны в Advanced;
  экспорт не переключается. Release с YAN9, Debug, GUI и скрытый export-тест
  зелёные. Release Standalone запускался.
  [Заметка сессии](sessions/2026-12-01-edit-decision-diagnostics.md).

## Next

- Выделить слышимый случай, где Glide/Crossfade недостаточны, прежде чем
  запускать 7.5 (WSOLA primitive). Иначе продолжать с sidecar (8.1).

## Resume

1. `git fetch && git switch feat/edit-decision-diagnostics`
2. `make test && make test-gui`; YAN9 — `[.real-kit-export]` с `BEAT_REAL_KIT_DIR`
   по [протоколу](real-kit-protocol.md).

## Open

- Сравнительного A/B рендеров и gate на других китах пока нет.
- ADR самостоятельного Rust-движка `proposed`, alignment-порт не начат.
