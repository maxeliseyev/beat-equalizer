# Status

Updated: 2026-12-01
Stage: 2 (редактор в standalone)
Plan step: Track 0.2 — семантический контракт событий
Branch: `docs/onset-event-mapping`
PR: [#57, draft](https://github.com/maxeliseyev/beat-equalizer/pull/57)
Blockers: для завершения 7.3 нужен вердикт инженера на слух

## Done

- Шаг 7.2, Standalone `Export crossfade...`, в `main` (#55).
- Числовая часть 7.3 в `main` (#56, `9ba4008`): 58 стыков, 0 пропущено;
  на close-паре по медиане crossfade не улучшил static.

## Now

- Track 0.2 готов на ветке: [контракт импорта событий](decisions/onset-event-mapping.md),
  без runtime-адаптера и без порта DSP. Release/Debug тесты прошли.
  [Заметка сессии](sessions/2026-12-01-onset-event-mapping.md).

## Next

- Сравнить YAN9 на слух и записать вердикт 7.3; до этого не выбирать
  алгоритм для 7.4. Адаптер 0.3 нужен только с реальным потребителем.

## Resume

1. `git fetch && git switch docs/onset-event-mapping`
2. Для 7.3 — WAV из `[.real-kit-export]`; команда и указания по A/B в
   [протоколе](real-kit-protocol.md).

## Open

- ADR самостоятельного Rust-движка остаётся `proposed`. Alignment-порт не начат.
