# Rust-ядро equalizer и volumetric как модуль

Status: accepted  
Date: 2026-11-30

Актуальная очередь PR и критерии приёмки: [план исполнения](../rust-core-execution.md).
[Самостоятельный Rust-движок](rust-engine-target.md) — отдельное предложение;
оно пока не меняет решение о Track B.
Исходное исследование и карта крейтов:
`docs/sessions/2026-11-30-rust-core-feasibility.md`.
Прецедент в volumetric: `../beat-volumetric/docs/decisions/0002-rust-core.md`
(если checkout рядом).

## Context

Beat Volumetric перенёс потоковое ядро на Rust (`no_std` без `alloc`, C ABI,
dual-impl, оракул). Beat Equalizer — соседний продукт: N-in/N-out выравнивание
и standalone-редактор ударной установки. Этап 2 (кроссфейд, WSOLA, sidecar)
ещё пишется на C++.

Продуктовое намерение: equalizer становится multicombine работы с китом;
volumetric входит как модуль динамики — на одном стеме и на секции кита.
Вопрос был: портировать ли alignment DSP на Rust по тому же рецепту.

У equalizer другой профиль, чем у volumetric. `processBlock` не считает FFT
(инвариант 1): только delay и rotator. Анализ — worker, `AnalysisRing` 8 с
≈ 147 МБ на 24 ch / 192 кГц, `beat_doc` — векторы событий и пути. `no_std`
без `alloc` сюда не лезет. Dual-impl tax volumetric уже виден; копировать его
на ещё движущийся GCC/WSOLA — заморозить этап 2 ради языка.

## Decision

1. **Порт alignment DSP на Rust (Track B) не стартует.** Delay, rotator,
   GCC-PHAT, onset остаются C++. Новое решение нужно, чтобы открыть Track B.
2. **Rust в equalizer — только закон левелера.** `beat-leveler-core` и
   `beat-event` подключаются git+rev как rlib. Единственный `staticlib` в
   бандле — будущий `beat-equalizer-ffi`. Не линковать volumetric
   `beat_leveler_ffi` (два staticlib, leak `BEAT_LEVELER_RUST=1`). Не
   `path = "../beat-volumetric"`.
3. **`beat-event` живёт в volumetric**, пока пин не начнёт блокировать
   equalizer. Репозиторий `beat-crates` и subtree — нет.
4. **Композиция левелера: C → A → B.**
   - **C** — офлайн per-event gain в редакторе (этап 3).
   - **A** — opt-in превью того же расписания в `processBlock` после TDOA.
   - **B** — kit-bus: один `g_bus(t)` с `global.reference`, умножается на
     `g_stem[ch](t)`. Не новая выходная шина, не сумма в callback.
5. **Детекция не в `processBlock`.** Не импортировать
   `StreamingLeveler::process` (FFT/медиана). Worker/документ публикует
   working set `ScheduledGain`; RT считает envelope посэмплово. Живой кит
   без Detect — отдельный инстанс volumetric (`Bvlt`/`Lvld`) на стеме.
6. **PDC этапа 1 не растёт.** `levelerMode = off` и пустой working set —
   identity. Lookahead 56 мс volumetric в equalizer не переносится.
7. **Identity плагинов стабильны.** Equalizer `Bteq`/`Algn`, volumetric
   `Bvlt`/`Lvld`. Multicombine — фичи внутри `Algn`, не слияние бандлов.
   Volumetric остаётся отдельным продуктом (в том числе гитара, 1–2ch).
8. **Контракт онсетов сейчас — CSV**, не ABI. Equalizer гоняет
   `contract/onset-vectors/` своим детектором. `beat::doc::Event` и
   `OnsetEvent` связывает [семантический контракт импорта](onset-event-mapping.md);
   внешний ID не становится ID документа.
9. **Плагин-слой остаётся JUCE/C++.** nih-plug / CLAP-first rewrite
   отвергнут. UI, `FilePlayer`, exporters не портируются.
10. **Этап 2 не замораживается.** Crossfade, WSOLA при необходимости,
    sidecar и ручная правка пишутся на C++. RPP остаётся delivery этапа 4.

Инварианты `AGENTS.md` 1–18 сменой языка не вырезаются.

## Alternatives

1. **Остаться на C++ в equalizer навсегда, volumetric — чёрный ящик C ABI.**
   Близко к принятому. Отличие: принятый путь берёт `beat-leveler-core` как
   rlib через свой ffi, а не volumetric staticlib, и отдаёт тот же закон
   офлайн-редактору (режим C), не только live-плагину.
2. **Порт только RT delay/rotator (первый срез Track B).** Возможен позже.
   Сейчас не окупает dual-impl: callback и так тонкий, этап 2 важнее.
3. **Полный `no_std` на dsp+doc.** Неверно: 8 с × 24 ch, `Document` с путями
   и `GccPhat` с переменным FFT — это alloc. ADR 0002 volumetric сам режет
   `no_std` по аудиопотоку.
4. **Монорепо / subtree `rust/` сейчас.** Ломает автономную сборку volumetric
   и identity двух продуктов. Два репо + git pin.
5. **nih-plug / CLAP-first.** Этап 1 уже VST3+AU в Reaper; UI этапа 2 на JUCE;
   инвариант 10 (splash) никуда не девается.

## Consequences

Очередь работ (не этот спринт целиком):

1. Этап 2 шаг 7.2 — `Export crossfade...`.
2. Track 0 — тест `[contract]` на `onset-vectors` в equalizer, без Rust.
3. Volumetric: услышать Rust в DAW, default ON, удалить C++-копию, публичный
   `ScheduledGain` + `envelope` (без детектора и без 56 мс).
4. Track C в equalizer: ffi → офлайн gain-план и слуховой gate экспорта
   → нарезка `processBlock` (стадия 3 = passthrough) → opt-in превью на
   стемах → linked kit-bus. Default `levelerMode = off`.

Не делать без нового ADR: порт `FractionalDelay` / `GccPhat` / `OnsetAnalysis`;
FFT в `processBlock`; +56 мс к PDC этапа 1; слияние кодов плагинов;
`path = "../beat-volumetric"`; два Rust staticlib.

Working set RT — 64 одновременных огибающих на плоскость (bus и per-channel
отдельно), не «первые 64 события Detect». Документ хранит все события.
`start_sample` — сэмплы сессии, та же эпоха, что `Event.timeSamples`.
