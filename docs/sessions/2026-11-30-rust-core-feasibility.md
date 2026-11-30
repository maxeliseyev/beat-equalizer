# 2026-11-30 — Rust-ядро и volumetric как модуль

Актуальный порядок работ и критерии приёмки — в
[плане исполнения](../rust-core-execution.md). Ниже — исходное исследование.

## Context

В соседнем `beat-volumetric` звуковое ядро перенесено на Rust. Нужно было
оценить порт equalizer и то, как volumetric станет частью multicombine
ударной установки (один канал и секция кита).

## What

Принят ADR `docs/decisions/rust-core.md`. Ниже — полный feasibility-план:
карта крейтов, точки вставки C/A/B, проблемы и очередь PR. Код DSP/plugin
не менялся.

## Why

Alignment DSP equalizer — worker + тонкий `processBlock`, не потоковый
детектор. Копировать `no_std` volumetric на GCC и `beat_doc` — dual-impl
на ещё пишущемся этапе 2. Закон усиления уже на Rust; его и берём как rlib.
Альтернативы (полный порт, монорепо, nih-plug, FFT в callback) разобраны
в ADR.

## Status

status.md обновлён: да. Ветка: `docs/rust-core`.

## Next

Этап 2 шаг 7.2 — Standalone `Export crossfade...`. Параллельно можно Track 0
(onset-vectors на C++).

## Open

Нет. Решения пользователя 2026-11-30 закрыты в секции «Решения пользователя»
этого файла и в ADR.

---

# Rust-ядро beat-equalizer и volumetric как модуль

| Поле | Значение |
|---|---|
| Автор | (принято решениями пользователя 2026-11-30) |
| Дата | 2026-11-30 |
| Статус | Accepted |
| Канон | `docs/decisions/rust-core.md` |
| Репозитории | `beat-equalizer` @ `f4ce518` (`main`, `VERSION` 0.28.1); `beat-volumetric` @ `66543dd` (`main`, `VERSION` 0.16.0) |
| Канон продукта | `docs/drum-editor-plan.md` §9; инварианты `AGENTS.md` 1–18 |
| Прецедент | `beat-volumetric/docs/decisions/0002-rust-core.md` (принято; шаги 1–5 сделаны, 6–7 нет) |

Это feasibility + architecture + migration plan. Код по этому документу
**не начинается** в том же спринте, в котором пишется этап 2 шаг 7.2.

Канон следующего продуктового шага — `drum-editor-plan.md` §9, шаг 7.2
(`Export crossfade...`).

---

## Overview

Beat Equalizer — многомикрофонный выравниватель ударных: этап 1 (статический N-in/N-out плагин, `Bteq`/`Algn`) сделан; этап 2 (standalone-редактор, события, по-ударное выравнивание) в работе. DSP — C++20, ~3149 строк в `src/dsp/`, документ — ~2565 строк в `src/doc/`, JUCE-адаптер — ~5620 строк в `src/plugin/`. Ядра на Rust в этом репозитории нет.

Beat Volumetric — одно-/двухканальный потоковый левелер ударов. Его звуковое ядро перенесено на Rust за C ABI (`rust/beat-event`, `beat-leveler-core`, `beat-leveler-ffi`; ADR 0002). Шаги 1–5 закрыты; `BEAT_LEVELER_RUST` по умолчанию всё ещё `OFF`; C++-копия `src/dsp/` жива. Контракт с equalizer уже описан: модель `OnsetEvent`, формула `flux_increase`, эталонные векторы в `contract/onset-vectors/`. Equalizer эти векторы **ещё не потребляет**.

**Вердикт.** Полный Rust-порт DSP equalizer **возможен**, но **Track B не стартует**: выравнивание (delay/rotator/GCC/onset) остаётся C++. Rust в equalizer — только закон левелера + крошечный `beat-equalizer-ffi` вокруг `beat-leveler-core` (git+rev rlib). Не портировать `FractionalDelay` / `AllpassRotator` / `GccPhat` / `OnsetAnalysis` «чтобы язык совпадал». Это не старт на этой неделе.

Последовательность жёсткая:

1. **Сейчас (без Rust в equalizer):** закрыть контракт онсетов — equalizer начинает гонять `contract/onset-vectors/`.
2. **В volumetric:** дослушать шаг 6 в DAW, включить Rust по умолчанию, удалить C++-копию, отдать `ScheduledGain` + `envelope` (A.3).
3. **В equalizer:** не замораживать этап 2 ради языка. Шаги 7.2–7.8 пишутся на C++. Порта alignment DSP **нет в плане**. После volumetric A.3 — Track C (динамика: C.0, C.1, C.3pre, C.3…).
4. **Сборка продуктов:** volumetric остаётся отдельным плагином (`Bvlt`/`Lvld`) и потребляется equalizer как **rlib** (`beat-leveler-core`, `beat-event` по git+rev). Единственный `staticlib` — `beat-equalizer-ffi`. Не слияние identity.

Оценка полного RT+analysis dual-impl (если когда-нибудь откроют Track B) — **месяцы, не неделя**. Сейчас это не календарь работ.

---

## Background & Motivation

### Где мы

Equalizer, слой за слоем (`AGENTS.md`, дерево):

| Слой | Библиотека | LOC | Зависимости | Поток |
|---|---|---|---|---|
| `src/dsp/` | `beat_dsp` | 3149 | нет JUCE (свой `Fft`) | RT: delay/rotator; worker: GCC/onset |
| `src/doc/` | `beat_doc` | 2565 | `beat_dsp`, нет JUCE | message/worker |
| `src/plugin/` | JUCE plugin | 5620 | `beat_doc`, JUCE | `processBlock`, UI, workers |
| `tests/` | Catch2 | 7802 | `beat_dsp` / plugin | — |

Realtime-путь — `BeatEqualizerAudioProcessor::processBlock` (`src/plugin/PluginProcessor.cpp:147`). Он:

- пишет сырой вход в `AnalysisRing` (аудиопоток — единственный writer);
- читает APVTS-атомики (`chNN.delayMs`, polarity, enabled, rotator), **не** `AlignmentSnapshot`;
- считает `applied ≥ 0` и `LatencyModel::reportedLatency`;
- гоняет `FractionalDelay` + `AllpassRotator` во вложенном цикле «сэмпл × канал» (`:296–313`), затем mute/solo/монитор/scope в том же внутреннем цикле;
- в хосте — N-out passthrough; на стенде — монитор-микс (инварианты 3, 15).

`AnalysisRing` — это **8 с**, не 1 с. `AnalysisRing::capacityForSampleRate` по умолчанию берёт `kAnalysisSeconds = 8.0f`; `prepareToPlay` так и готовит кольцо (`PluginProcessor.cpp:112–113`). `kMaxRingTimeMs = 1000` — это `ScopeRing` (осциллограф), другой буфер. Live Analyze без файлов читает `analysisRing.readLast`. Worker держит вторую копию в `AnalysisWorker::scratch`. На 24 ch × 192 кГц × 8 с × 4 Б ≈ **147 МБ** кольцо плюс столько же scratch.

`AlignmentSnapshot` заполняется в message thread из `AnalysisWorker` (`applyAnalysisResult`) и уходит в APVTS. Это не тройной буфер volumetric `SnapshotBuffer`: снимок для UI, звук берёт атомики параметров.

Анализ — не в callback (инвариант 1):

- `AnalysisWorker` — окно 8 с (`kAnalysisSeconds`), `AlignmentEngine` → `GccPhat` + медиана + `Coherence`.
- `DetectWorker` — окно 20 с (`kDetectSeconds`), калибровка, `SpectralFluxDetector`, `CrossMicMatcher`.

`Fft` (`src/dsp/Fft.cpp`) — итеративный radix-2, порядок 4…16, без JUCE и без pffft. FFTW запрещён.

Volumetric, состояние на 2026-11-30 (git `main`, не ветка из его `status.md`):

- ADR 0002 принято, шаги 1–5 сделаны (`docs/plan.md` «Перенос ядра на Rust»).
- Workspace `rust/`: toolchain 1.100.0, `panic = "abort"`, clippy denies unwrap/expect/panic.
- `StreamingLeveler` — 1–2 канала, lookahead 56 мс (`LatencyBudget{4, 50, 2}` в `StreamingLeveler.cpp:34`), ~590 КБ, `zeroed_in` не на стеке.
- Оракул требует побитовое совпадение; C++ собирается с `-ffp-contract=off`.
- Векторы `contract/onset-vectors/` готовы; volumetric `status.md` явно просит сообщить equalizer.
- Плагин ещё используют на гитаре. Standalone 1–2ch продукт **не отменяется**.

### Зачем вообще смотреть на Rust

В volumetric причина была конкретной: инварианты «нет alloc/lock в callback» держались дисциплиной; в 0.15.1 гонка `HitScope` ушла от ThreadSanitizer. `#![no_std]` без `alloc` делает alloc/mutex/I/O ошибкой компиляции.

В equalizer тот же аргумент относится **только к RT-пути** (`FractionalDelay`, `AllpassRotator`, будущий apply расписания). `AnalysisRing` уже no-alloc SPSC на C++ и весит ~147 МБ — в первый порт `no_std` его не тащим (см. Key Decision 11). Worker уже аллоцирует: `GccPhat` держит `std::vector<std::complex<float>>`, `OnsetAnalysis::run` возвращает динамические массивы, `DetectWorker::Result` несёт целый `Document`. Тащить `no_std`-без-`alloc` на анализ, документ и 147 МБ кольцо — не прецедент volumetric (там scope ~1 МБ).

Второй мотив — не язык, а продукт: equalizer становится multicombine (выравнивание, по-ударный монтаж, динамика, позже bleed, delivery). Volumetric — модуль этого combine, на одном стеме и на секции кита. Язык модуля уже Rust. Equalizer может потреблять его через C ABI **без** собственного Rust. Это альтернатива 1, и она валидна как первая фаза композиции.

### Боль

- Контракт онсетов описан в ADR 0002 и в CSV, equalizer его не гоняет → расхождение параметров (hop 2.5 vs 5 мс, полоса, опора) всплывёт только когда кто-то сядет портировать детектор.
- Dual-implementation tax volumetric уже виден: каждое DSP-исправление (0.15.2 хвост, 0.15.3 handover, 0.16.0 release) правится в двух копиях. Порт equalizer, пока пишутся WSOLA и кроссфейд, умножит этот налог на движущуюся цель.
- Вставить «потому что модуль есть» полный `StreamingLeveler::process` в `processBlock` — это FFT/медиана на аудиопотоке, что **запрещает инвариант 1** equalizer (у volumetric свой инвариант 1 это разрешает). Его 56 мс — бюджет *потокового* детектора (`LatencyBudget{4, 50, 2}`), а не закона Hold/Release. Документ-driven apply этот lookahead не нужен: события уже есть. Default off, детекция не в callback, PDC этапа 1 не растёт.

---

## Goals & Non-Goals

### Goals

1. Ответить: возможно ли Rust-ядро equalizer, в какой нарезке крейтов и в каком порядке.
2. Зафиксировать, как volumetric входит в equalizer как модуль (три точки вставки, latency, ID параметров, identity плагинов).
3. Закрыть контракт онсетов **до** любого `rust/` в equalizer.
4. Дать инкрементальный план PR, совместимый с «один PR = один шаг» (`docs/git-workflow.md`).
5. Не сломать инварианты 1–18 сменой языка.

### Non-Goals

- Начать порт в этом спринте или заморозить этап 2 (шаги 7.2–7.8).
- Переписать `src/plugin/` на Rust / nih-plug / CLAP.
- Слить репозитории в монорепо «с сегодня».
- Сделать `beat_doc` `no_std`.
- Включить ARA / Celemony SDK (инвариант 9).
- Выключить splash JUCE (инвариант 10).
- Молча добавить 56 мс к этапу 1.
- Превратить N-out passthrough в микшер (инварианты 3, 15).
- Заменить GCC-PHAT сетью (инвариант 12).
- Поддержать Windows в первых PR порта (Windows — после стабильного macOS, но CMake не должен предполагать только Apple-triples).

---

## Key Decisions

1. **Вердикт: feasible, не этот спринт, Track B не стартует.** `start_this_sprint = false`, `start_track_B = false` до нового решения. Alignment DSP остаётся C++. Rust в equalizer — закон левелера + `beat-equalizer-ffi`. Gate A (volumetric шаг 6 услышан) — перед production-зависимостью от `beat-leveler-core`. 7.2–7.8 не замораживать. Track B в PR Plan — *возможный поздний* трек, не очередь.

2. **Крейты режутся по потоку и аллокации, не «всё Rust = всё no_std».** Аудиопоток — `no_std` без `alloc`. Worker-анализ — `std` + `alloc`. Документ — `std`, без JUCE. 8 с × 24 ch и `Document` с путями в модель volumetric не влезают.

3. **`beat-leveler-core` и `beat-event` — git+rev *rlib*, не второй `staticlib` и не CMake-таргет volumetric.** Один cargo workspace в equalizer, когда появляется любой Rust. Единственный `staticlib` — `beat-equalizer-ffi`; он же реэкспортирует C ABI левелера, если Track C включён. Не линковать `beat_leveler_ffi` volumetric: два Rust `staticlib` дублируют panic/allocator/compiler-rt, а imported target ставит `BEAT_LEVELER_RUST=1` в TU equalizer. Один `rev` на все пакеты volumetric. CI — read access к репо volumetric (тот же org / deploy key), не `path = "../"`. Volumetric checkout собирается сам.

4. **Точки вставки левелера — три, порядок C → A → B. Детекция не в `processBlock`. 56 мс lookahead — не часть C/A/B.**  
   **C** офлайн per-event gain в редакторе (этап 3) — latency как у файла, без PDC.  
   **A** то же расписание, opt-in превью в `processBlock` после TDOA.  
   **B** kit-bus: один `g_bus` с document observations **опорного канала сессии** (`global.reference`). Не live sidechain, не сумма.  
   RT не вызывает `StreamingLeveler::process` и не считает FFT/медиану (инвариант 1 **не вырезается**). Живой кит без Detect → отдельный volumetric (`Bvlt`/`Lvld`) на стеме. `BeatAlignLookahead` / +56 мс **нет**. `beat_doc` хранит **все** события (alloc, C.1). RT держит только **working set**: слоты, чей `[start, end]` пересекает текущий блок `[start_sample, start_sample + n]` плюс хвост одного блока (Hold/Release ещё звучит). 64 = max *одновременно живых* огибающих (`LEVELER_SCHEDULES` в `leveler.rs:18`), не размер Detect. Каждый `publish` **заменяет** working set этой плоскости. Overflow — oldest + dropped. Две плоскости: bus `[64]` и per-channel `[24][64]`. `start_sample` — сэмплы сессии (= `Event.timeSamples`): стенд = `FilePlayer`; хост = playhead, `reset` на stop/seek. Стадия 3 **посэмплово** считает `envelope` (`protectedUntil`, инвариант 17). `global.levelerMode = off` или пустой working set → identity, PDC = align + интерполятор.

5. **Identity плагинов стабильны.** Equalizer `Bteq`/`Algn`, volumetric `Bvlt`/`Lvld`. Multicombine — композиция, не silent merge. Volumetric остаётся продуктом (гитара, 1–2ch).

6. **Контракт сейчас — CSV, не ABI.** Equalizer подключает `contract/onset-vectors/` тестом на C++. `beat::doc::Event` и `OnsetEvent` — семантический маппинг, не `repr(C)`. `EventId` — `int` (`kInvalidId = -1`); `OnsetEvent.id` — `u64` (0 = не событие). `SamplePos` — `double`; `onset_sample` — `i64`. Адаптер отвергает id 0, проверяет, что id влезает в `int`, пишет `timeSamples = (double)onset_sample`; субсэмпл после GCC остаётся полем equalizer.

7. **Оракул GCC-PHAT: bitwise, пока живёт тот же `Fft`; иначе ULP 0.1 сэмпла.** Существующие тесты уже требуют ошибку `< 0.1` (`tests/test_gcc_phat.cpp`). Побитово — цель dual-impl, не продуктовый инвариант. Смена FFT (pffft) — отдельный PR, не в порте.

8. **Плагин-слой остаётся JUCE/C++.** Как ADR 0002. Dual-impl — **блочный** (`process(block)`), как volumetric `RustDsp.h`. `PluginProcessor` не делает FFI на каждый сэмпл. `processSample` в адаптере — только для юнит-тестов. nih-plug/CLAP-first отвергается. UI, `FilePlayer`, exporters, Catch2 GUI — не портируются.

9. **Флаг `BEAT_EQUALIZER_RUST` в Track C включает только ffi левелера**, default OFF, `make test` без Rust зелёный до C.0. Не смешивать смену поведения DSP с PR порта. Alignment C++ не удалять «заодно».

10. **`beat-event` живёт в volumetric, git+rev pin.** Третий `beat-crates` — только когда пин начнёт блокировать equalizer. Не subtree. Не `path = "../"`.

11. **`AnalysisRing` остаётся C++.** 8 с (`kAnalysisSeconds`), ~147 МБ @ 24×192 кГц. Track B отложен — кольцо не портируется. Не урезать Analyze до 1 с.

12. **`processBlock` после C.3pre — четыре стадии:** (1) `AnalysisRing::write`, (2) delay+rotator **блоком** (C++ `FractionalDelay` / `AllpassRotator`), (3) apply расписания **блоком** (внутри — per-sample envelope; FFI не на каждый сэмпл), (4) mute/solo/monitor/mono-sum/scope. Стадия 2 на Rust — только если будущий Track B. Стадия 3 не добавляет latency.

---

## Proposed Design

### Вердикт и гейты

```
feasible(equalizer Rust core) = true
start_this_sprint             = false
start_track_B                 = false   # deferred; new decision required

gate_A = volumetric step 6 heard in Reaper/Logic (RUST=ON)
gate_C = onset-vectors consumed by equalizer C++ tests
```

7.2–7.8 остаются на C++. Alignment DSP не портируется. `gate_B` (узкий freeze GCC-файлов) имеет смысл **только если** Track B когда-нибудь откроют; в очереди его нет.

Пока `gate_C` не закрыт, любой разговор про «общий детектор» — пожелание. Пока нет `gate_A`, equalizer не берёт `beat-leveler-core` как production-зависимость.

### Карта крейтов

Имена рабочие. `beat-align-rt` / `beat-align-analysis` — **Track B, deferred**; в ближайшей работе их нет. Сейчас equalizer заводит только `beat-equalizer-ffi` + git+rev `beat-leveler-core` / `beat-event`.

```
                    ┌─────────────────────────────────────────┐
                    │  JUCE plugin (C++)                      │
                    │  PluginProcessor, APVTS, editor,        │
                    │  AnalysisWorker, DetectWorker,          │
                    │  AnalysisRing (C++, 8 s), FilePlayer,   │
                    │  Exporter   IDs: Bteq/Algn              │
                    └───────────────┬─────────────────────────┘
                                    │ один C ABI, один staticlib
                    ┌───────────────▼─────────────────────────┐
                    │  beat-equalizer-ffi  (единственный       │
                    │  staticlib; alloc только *_new/prepare;  │
                    │  реэкспорт leveler ABI при Track C)      │
                    └─┬─────────────┬─────────────┬───────────┘
                      │ rlib        │ rlib        │ git+rev rlib
         no_std/no alloc      std+alloc        no_std/no alloc
                      │             │             │
              ┌───────▼──────┐ ┌────▼──────────┐ ┌▼──────────────────┐
              │ beat-align-rt│ │beat-align-    │ │ beat-leveler-core │
              │ Fractional-  │ │ analysis      │ │  + beat-event     │
              │ Delay,       │ │ GccPhat, Fft, │ │  (git+rev, НЕ     │
              │ Allpass-     │ │ Coherence,    │ │   staticlib, НЕ   │
              │ Rotator,     │ │ OnsetAnalysis,│ │   volumetric      │
              │ LatencyModel │ │ PeakPicker,   │ │   CMake target)   │
              │              │ │ Envelope,     │ └───────────────────┘
              │ apply: lock- │ │ AlignmentEng. │
              │ free working │ │               │
              │ set (64/plane)│ │               │
              └──────────────┘ └───────────────┘

                     later, optional:
                     beat-doc (std)  — Document, DelayField, EditLog
                     НЕ no_std. AnalysisRing и SpectralFluxDetector сюда
                     не входят.
```

Один workspace `rust/` в equalizer, как только появляется любой Rust (включая Track C без Track B: тогда workspace содержит только `beat-equalizer-ffi` + git-deps). `beat-leveler-ffi` volumetric **не** член этого workspace и **не** линкуется.

| Крейт | std | alloc | Что владеет | Откуда код |
|---|---|---|---|---|
| `beat-event` | `no_std` | нет | `OnsetEvent`, `EventProvenance`, `flux_increase` | git+rev на volumetric `rust/beat-event` |
| `beat-align-rt` | `no_std` | нет | `FractionalDelay` (Lagrange 5, 24 ch, ёмкость на ~30 мс), `AllpassRotator`, `LatencyModel`; apply: lock-free **working set** `ScheduledGain` (64 concurrent / плоскость, без alloc) | порт `src/dsp/{FractionalDelay,AllpassRotator,LatencyModel}` — **Track B deferred**. **Не** `AnalysisRing`. **Не** 56 мс delay |
| `beat-align-analysis` | `std` | да | `Fft` (order 4..16), `GccPhat`, `Coherence`, `AlignmentEngine`, `OnsetAnalysis`, `PeakPicker`, `Envelope`, `HitSegment` | порт worker-части `src/dsp/`. **Не** `SpectralFluxDetector` (`beat_doc`) |
| `beat-equalizer-ffi` | `std` | только `*_new`/`prepare` | единственный `staticlib`, cbindgen, `zeroed_in`, реэкспорт leveler C ABI | писать здесь, не импортировать volumetric `cmake/Rust.cmake` target |
| `beat-leveler-core` | `no_std` | нет | детектор + gain law (не N× `StreamingLeveler`) | git+rev rlib |
| `beat-doc` (позже) | `std` | да | источники, события, поле задержек, журнал | порт `src/doc/`; RPP/ARA остаются адаптерами |

**Почему нет единого `beat-fft` в первом приближении.** Детектор volumetric держит FFT ≤ 4096 (`DETECTOR_MAX_FFT` в `detector.rs`) в `no_std` без alloc. GCC-PHAT equalizer — порядок по умолчанию 13 (8192), `fftOrderFor` растёт с окном, верх 16 (65536) в `Fft.cpp:13`. Это разные контракты ёмкости. Общий FFT-крейт — отдельное решение **после** двух живых портов, не precondition. Формула потока общая (`flux_increase`); реализация FFT — нет.

**Почему `beat-align-rt`, а не `beat-rt`.** Имя `beat-rt` слишком широко: туда начнут тащить leveler и scope. RT equalizer — delay/rotator + apply снимка. Закон Hold/Release остаётся в `beat-leveler-core` (`envelope` / `ScheduledGain`). Кольцо анализа — в C++.

**Ёмкости на prepare (куча, не стек хоста 512 КБ):**

| Объект | Где | Оценка @ 192 кГц, 24 ch |
|---|---|---|
| `FractionalDelay` | RT, Rust или C++ | ~5800 сэмплов/ch × 24 × 4 Б ≈ 0.55 МБ (`kMaxDelayMs` ≈ 30.15 мс из 10 м / 343 + 1) |
| `AllpassRotator` | RT | единицы КБ |
| Gain working set | RT reader / worker writer | две плоскости: bus `[64]` + per-channel `[24][64]` слотов `ScheduledGain` (десятки КБ). 64 = concurrent envelopes, не документ. Документ — `vector<Event>` в `beat_doc` (alloc) |
| 56 мс integer delay | **нет** | OQ 9 = нет. `BeatAlignLookahead` не заводить. Не растить `kMaxDelayMs` |
| `AnalysisRing` 8 с | C++, уже есть | 24 × 192000 × 8 × 4 Б ≈ **147 МБ** |
| `AnalysisWorker::scratch` | worker, C++ | ещё ≈ 147 МБ на время Analyze |
| `ScopeRing` 1 с | plugin, C++ | `kMaxRingTimeMs`; не путать с AnalysisRing |

Худший RT-инстанс этапа 1 + A/B: 0.55 + 147 ≈ **148 МБ** плюс worker scratch на Analyze. 24 × `StreamingLeveler` (~14 МБ и 24 FFT) **не создаём**. На стек — ничего из этой таблицы; `zeroed_in` для delay (~0.55 МБ уже больше стека хоста 512 КБ).

Worker-анализ **не** пытается быть без alloc: Detect режет окно 20 с вокруг playhead (`kDetectSeconds`) именно потому, что полный клип × 24 ch не влезает. Live Analyze читает те самые 8 с кольца, не «окно с диска вместо кольца».

### Потоки и инвариант 1

Язык не лицензирует перенос FFT/GCC/медианы в `processBlock`. Инвариант 1 equalizer **не** совпадает с volumetric: там потоковый детектор в callback законен. Сюда `StreamingLeveler::process` не импортируем.

```mermaid
sequenceDiagram
    participant Host
    participant PB as processBlock
    participant Ring as AnalysisRing C++
    participant Align as delay+rotator BLOCK
    participant Apply as schedule apply BLOCK
    participant Doc as beat_doc
    participant Worker as DetectWorker
    participant APVTS

    Worker->>Doc: Detect: все Event в документ (alloc)
    Host->>PB: buffer N-in
    Note over PB: stage 1
    PB->>Ring: write (no alloc, 8 s cap)
    PB->>APVTS: load delayMs/polarity/rotator atomics
    Note over PB: stage 2
    PB->>Align: beat_align_rt_process(block)
    Note over Worker: playhead движется; не один publish на Detect
    Worker->>Doc: выбрать Event, чей [start,end] ∩ блок+хвост
    Worker->>Apply: publish working set ≤64 / плоскость
    opt global.levelerMode != off and working set non-empty
        Note over PB: stage 3, PDC unchanged; start_sample = session samples
        PB->>Apply: envelope(working set, t) per sample inside block FFI
        Note over Apply: bus[64] × ch[24][64]; unused gain=1
    end
    Note over PB: stage 4 C++/JUCE
    PB->>Host: mute/solo/monitor/scope then N-out
```

После B.5 / C.3pre callback — четыре стадии (Key Decision 12). Rust не делает `Vec::push` на аудиопотоке. Документ держит полный список; RT — только пересекающее окно. Не memcpy первых 64 событий Detect. Пустой working set = identity, без +PDC.

### Точки вставки volumetric

Три места. Не одно «включить модуль».

```mermaid
flowchart LR
    IN[N-in 2..24] --> RING["AnalysisRing write C++ 8s"]
    RING --> DELAY["FractionalDelay + Rotator BLOCK"]
    DELAY --> MODE{levelerMode}
    MODE -->|off or empty schedule| OUT[stage 4 then N-out]
    MODE -->|A or B| APPLY["per-sample envelope from snapshot"]
    APPLY --> OUT
    DELAY -.->|offline same law| C["C: per-event gain in editor"]
    C --> EXP[Export aligned / sidecar]
```

Live detection без документа **не** продукт этапа 1 (**решено: нет**). Для «уровнять живой кит без Detect» — отдельный инстанс volumetric (`Bvlt`/`Lvld`) на стеме. Инвариант 1 не вырезается. +56 мс нет. `BeatAlignLookahead` нет.

#### A — per-stem apply после выравнивания

- Где в графе: **стадия 3** после delay/rotator **блока**, до mute/solo/монитора (стадия 4). Место в сегодняшнем цикле `:296–313` — правильная *точка* для host N-out (bench-микс по-прежнему *после* `y`), но не drop-in вызов. Нарезка цикла — **B.5 или C.3pre**, не C.3.
- Что в RT: **не** `StreamingLeveler::process` и **не** скаляр `gain_per_channel` на блок. Документ после Detect содержит все `Event` (alloc). По мере playhead worker выбирает те, чей `[start, end]` пересекает `[start_sample, start_sample + n]` плюс один блок хвоста, считает закон из `beat-leveler-core` и **заменяет** working set слотов `ScheduledGain` (`StreamingLeveler.h:86–95` / `leveler.rs:161` + `protectedUntil`). 64 — concurrent envelopes, не «первые 64 удара сессии». Overflow: oldest out, `dropped++`. Callback: `apply(block, start_sample)` внутри `envelope` на каждый сэмпл post-TDOA буфера. `start_sample` — сэмплы сессии (= `Event.timeSamples`): стенд — позиция `FilePlayer`; хост — часы от playhead, `gain_reset` на stop/seek. Каналы с `chNN.levelerEnabled = 0` — gain 1.
- Почему не 56 мс: бюджет volumetric нужен, чтобы *найти* удар до выхода атаки из delay line. События уже в документе; выходной сэмпл `t` берёт `g(t)` сразу. Скаляр на блок не даёт Hold/Release и не держит gain на защищённой атаке.
- Почему не K × `StreamingLeveler`: каждый несёт FFT и свою `DelayLine` (1–2 ch). Это callback-детекция и 24 медианы.
- На каких каналах: default — инженер включает close; роль не ветка алгоритма (инвариант 8). OH/room default off.
- Latency: **align + интерполятор**, как этап 1 и как режим C. Пустое расписание или `levelerMode = off` — identity, PDC не растёт. Dry/A-B той же (инвариант 2).
- Память: working set десятков КБ (две плоскости), не 14 МБ × leveler и не `Vec` на 20 с.
- Параметры: `ch01.levelerEnabled` через `channelParamId(i, "levelerEnabled")`; `global.levelerStrength` / `global.levelerLength`. Слотов 24 (инвариант 7). `global.levelerMode = off` игнорирует per-channel enable и не меняет PDC.

#### B — kit-bus / master section

Это **не** стерео-сумма вместо N-out и **не** новые именованные шины (инвариант 3: один входной и один выходной bus, `in == out`).

Интерпретация, которая не ломает разводку стемов:

- **Опора `g_bus`** = document observations канала `global.reference` (1-based, тот же, что alignment). Worker собирает снимок. В `processBlock` нет суммы для детекции и нет live FFT. max-energy close — только Advanced, если когда-нибудь добавят; не default и не C.4.
- Не смешивать противофазные close в этот офлайн-выбор (volumetric invariant 4) — это аргумент против «суммы L+R как опоры», не RT-сумматор.
- Один envelope `g_bus(t)` на группу каналов. Баланс микрофонов не пляшет от удара к удару.
- Применяется к N-out, если режим включён — это обработка, не монитор. Монитор-микс (pan/level/solo/mute/mono sum) по-прежнему не попадает в export (инвариант 15).
- Не делать extra stereo pair «Kit Bus» как вторую выходную шину в MVP. Если инженеру нужна сумма — он суммирует N-out в DAW и ставит **отдельный** volumetric (`Bvlt`/`Lvld`). Это валидный путь и остаётся.

B внутри equalizer имеет смысл, когда linked-gain нужен **до** разводки стемов, с общей временной шкалой и теми же событиями документа. Это родственник volumetric 1.1, но внутри одного N-канального инстанса.

Если включены и A, и B: **две плоскости** working set — `publish(..., channel = -1)` для bus и `publish(..., channel = 0..23)` для стемов. Выход `g_bus(t) * g_stem[ch](t)`. Один массив на 64 вытеснил бы стемы ради шины — запрещено. Без второй delay. A.3 отдаёт schedule+envelope.

#### C — офлайн per-event gain в standalone

Этап 3 `drum-editor-plan.md` («выравнивание динамики»). Редактор уже знает `Event` с границами (`ChannelObservation`, `ProtectedZone`). Закон усиления берётся из `beat-leveler-core` (Hold/Release/Amount, тот же `LengthMacro`), но:

- нет потокового детектора — события уже в документе;
- нет extra latency — файл целиком; A в хосте — та же огибающая, тот же PDC, что этап 1;
- gain считается на удар, атака защищена (`protectedUntil`, инвариант 17), переход в decay;
- в `Export aligned` / будущий sidecar попадает, в монитор-микс — как превью.

**Порядок по умолчанию: C, затем A, затем B.**

Почему C первым:

- этап 3 и так в плане; не требует RT-порта equalizer;
- после volumetric A.3 можно звать **schedule + envelope** из `beat-leveler-core` (rlib через `beat-equalizer-ffi`), без `StreamingDetector` и без lookahead;
- нет конфликта с PDC этапа 1 (A превью = тот же PDC);
- проверяет, что закон усиления на многомикрофонном событии вообще звучит (один gain vs per-stem).

A — когда realtime-превью уже найденных событий нужно в хосте на стемах. B — когда per-stem разъезжает баланс OH/close; это отдельный слуховой вопрос, не первый PR. Оба — тот же снимок, не callback-FFT.

Этап-1 плагин **по умолчанию не включает** ни A, ни B (`levelerMode = off`). `DetectWorker` сегодня бежит только по `FilePlayer`; хост без документа → пустой working set → identity, PDC не меняется.

### Два репозитория, не монорепо с дня один

```mermaid
flowchart TB
    subgraph now [Сейчас]
      EQ[beat-equalizer C++]
      VOL[beat-volumetric C++ + rust/]
      VOL -->|CSV contract| VEC[contract/onset-vectors]
      EQ -.->|не потребляет| VEC
    end

    subgraph phase1 [Фаза 1: git+rev rlib]
      VOL2[beat-volumetric owns rust/]
      EQ2[beat-equalizer workspace]
      FFI2[beat-equalizer-ffi единственный staticlib]
      EQ2 --> FFI2
      FFI2 -->|git+rev rlib| EVT[beat-event]
      FFI2 -->|git+rev rlib| CORE[beat-leveler-core]
      VOL2 --> EVT
      VOL2 --> CORE
    end

    subgraph phase2 [Фаза 2: если трение пина велико]
      CRATES[beat-crates: beat-event, maybe FFT]
      VOL3[beat-volumetric]
      EQ3[beat-equalizer]
      VOL3 --> CRATES
      EQ3 --> CRATES
      VOL3 -->|owns| CORE[beat-leveler-core still here]
    end
```

Правила:

- Volumetric `AGENTS.md`: «Не подключать [equalizer] через абсолютный путь». Симметрично: equalizer не делает `path = "../beat-volumetric/rust/beat-event"` в Cargo.toml на машине разработчика как канон. CI и второй клон сломаются.
- `git` dependency с `rev`: volumetric тег (например `v0.16.0`) + `Cargo.toml` `git = "…", rev = "…", package = "beat-event"`. Один rev на `beat-event` и `beat-leveler-core`. CI: credentials/read access к volumetric (тот же GitHub org или deploy key). Не FetchContent дерева volumetric и не его `add_library(beat_leveler_ffi)`.
- `beat-leveler-core` живёт в volumetric, пока volumetric — продукт. Вынос ядра в `beat-crates` — когда equalizer станет основным заказчиком изменений. Сейчас это не так (гитара, 1.0 план volumetric ещё идёт).
- `git subtree` `rust/` в equalizer отвергается как канон: две копии `beat-event`, dual-impl tax × 2.
- Поглощение volumetric в дерево equalizer — продуктовое решение «снимаем отдельный плагин». Пока плагин нужен на гитаре и как 1–2ch модуль в чужой сессии — два репозитория.

### Что портировать / не портировать

| Портировать (когда гейты) | Не портировать (в Track B) |
|---|---|
| `FractionalDelay`, `AllpassRotator`, `LatencyModel` для **processBlock** | `PluginProcessor` / `PluginEditor` |
| apply working set `ScheduledGain` (64 concurrent / плоскость) | `AnalysisRing` (остаётся C++, 8 с); 56 мс delay **нет** |
| `GccPhat`, `Fft`, `Coherence`, `AlignmentEngine` после узкого gate_B | `FilePlayer`, `ScopeStrip`, `ChannelRow` |
| `OnsetAnalysis`, `PeakPicker`, `Envelope`, `HitSegment` | `SpectralFluxDetector` (живёт в `beat_doc`) |
| опционально позже: `GlideRenderer`, `CrossfadeRenderer`, `Exporter` delay | Catch2 GUI; JUCE APVTS, buses, splash |
| `beat_doc` — отдельное решение | nih-plug rewrite; WSOLA пока 7.5–7.6 пишутся |

`GlideRenderer.cpp`, `CrossfadeRenderer.cpp` (два `FractionalDelay`) и `Exporter.cpp` / `exportRotator` **конструируют C++** `FractionalDelay`/`AllpassRotator`. Смешанный граф (`processBlock` → Rust, export → C++) — допустимый **переход**, не лицензия разъехаться: оракул покрывает объект, который ещё зовут рендереры. Удалять `FractionalDelay.cpp` / `AllpassRotator.cpp` нельзя, пока эти callers не переключены на тот же C ABI (Key Decision 9). Это не B.10, а отдельный PR после порта рендереров.

### Контракт онсетов сейчас (Track 0)

Это самый дешёвый замок. Делается **без** `rust/` в equalizer.

Факт расхождения (ADR 0002 + `OnsetAnalysis.cpp:111` + `StreamingDetectorConfig`):

| | equalizer `OnsetAnalysis` | volumetric `StreamingDetector` |
|---|---|---|
| Hop | 2.5 мс (`kOnsetHopMs`) | 5 мс |
| Полоса | 100–8000 Hz | 250–12 000 Hz |
| Опора бина | предыдущий кадр | max бина за 50 мс (0.15.2) |
| Порог | `1.7·median + 0.10·mean` (`kOnsetThresholdFactor/Bias`) | `max(0.1, 3·median + 1.5·mean)` |
| Refractory | 12 мс (`kOnsetMinIntervalMs`) | 100 мс |
| Формула бина | `max(0, log1p(1000·\|X\|) − log1p(1000·ref))` | то же, `beat_event::flux_increase` |
| Выход | `beat::doc::Event` (каналы, kind, energy[24], observations) | `OnsetEvent` (epoch, id, onset, decisionReady, confidence, provenance) |

Общее: формула потока, provenance enum (detector/templateMatch/model/user), 64-битные отсчёты, воспроизводимость (detector-design 1.6).

`contract/onset-vectors/README.md` уже говорит: «у beat-equalizer другие параметры, поэтому его ожидаемые события будут другими: общими остаются сценарии, формат и правила сверки».

Track 0 делает:

1. Скопировать или submodule-пин **файлов** `scenarios.csv` (генератор — формула, не git-submodule всего volumetric). Предпочтительно: vendored copy `tests/contract/onset-vectors/` с указанием commit volumetric и скриптом сверки, либо CMake `FetchContent` только этой папки. Не `../beat-volumetric`.
2. Тест `[contract]` в equalizer: построить синтетику по README, прогнать `OnsetAnalysis` **со своими** hop/полосой/опорой, сверить формат (число кадров, колонки). Отдельный файл `events-equalizer.csv` — ожидаемые события **equalizer-детектора**, не volumetric. Сценарии те же.
3. Документ маппинга (ADR или секция в detector-design): как `OnsetEvent` вкладывается в `beat::doc::Event`.

Семантический маппинг (не ABI):

```
OnsetEvent.epoch                 → не в Event; epoch — транспорт volumetric.
                                  В документе время — сэмплы от нуля сессии.
OnsetEvent.id (u64, 0 = не событие)
                                 → Event.id (EventId = int, kInvalidId = -1)
                                   отвергнуть 0; если id > INT_MAX — ошибка,
                                   не молчаливое усечение
OnsetEvent.onset_sample (i64)    → Event.timeSamples (SamplePos = double)
                                   timeSamples = (double)onset_sample
                                   субсэмплевый приход после GCC-PHAT —
                                   поле только equalizer, адаптер его не
                                   выдумывает
OnsetEvent.decision_ready_sample → нет поля; у офлайн-детектора решение
                                  готово в конце analyze()
OnsetEvent.confidence            → Event.confidence
OnsetEvent.provenance            → Event.origin  (тот же enum 0..3)
—                                → Event.referenceChannel
—                                → Event.kind
—                                → Event.channels[24]  ChannelObservation
—                                → Event.energy[24]
```

Тонкий C++-адаптер `beat::doc::Event beat::doc::fromOnsetEvent(const OnsetEvent&, int referenceChannel)` — односторонний. Обратный (`Event` → `OnsetEvent`) теряет kind/energy/observations **и** дробную часть `timeSamples`. Не делать `static_assert` на sizeof: 40 байт vs структура с массивами 24 каналов. Не изобретать 40-байтовый `Event`.

### Оценка трудозатрат

Калибровка по volumetric, не по желаемому календарю.

| | volumetric (факт) | equalizer (оценка) |
|---|---|---|
| C++ DSP на старте порта | 1612 | RT ≈ 0.8–1.0k; analysis ≈ 2.0k; doc 2.6k |
| Rust после порта | 5512 src (×3.4) | RT ×3–4 ≈ 3k; analysis ×3 ≈ 6k; ffi ≈ 1.5k |
| Шаги dual-impl | 5 PR до default; 2 после | см. PR Plan Track B: ~8 PR до default RT+analysis |
| Скрытый налог | FMA, `std::min` vs `f32::min`, libm, `zeroed_in`, universal lipo | то же + 24 ch + переменный FFT order |
| Календарь | больше исходных 5–6 дней; шли недели на фоне фиксов 0.15.x | **не неделя.** Порядок: 6–12 недель чистого времени на RT+analysis dual-impl **после** гейтов, не параллельно с WSOLA |

Doc-порт — отдельная пачка, не в том же квартале, что RT. Track C раньше Track B всё равно требует **крошечный** `beat-equalizer-ffi` staticlib в workspace equalizer (реэкспорт gain law); не линковать volumetric `beat_leveler_ffi.a`. C не требует `beat-align-rt`.

---

## API / Interface Changes

Плагин-слой остаётся. Новые поверхности — C ABI и CMake. Ниже — **предлагаемый** ABI, не существующий код.

### CMake

По образцу volumetric `CMakeLists.txt:17` и `cmake/Rust.cmake`:

```cmake
option(BEAT_EQUALIZER_RUST "Build the Rust workspace (see design doc)" OFF)
# make test RUST=ON|OFF — собирает rust/beat-equalizer-ffi, НЕ volumetric target
```

Свой `cmake/Rust.cmake` в equalizer: `cargo build -p beat-equalizer-ffi`, lipo, imported `beat_equalizer_ffi` с `INTERFACE_COMPILE_DEFINITIONS BEAT_EQUALIZER_RUST=1` (не `BEAT_LEVELER_RUST`). Corrosion не берём. Не `include` volumetric `cmake/Rust.cmake` и не `target_link_libraries(... beat_leveler_ffi)`.

Git-deps в `rust/Cargo.toml`:

```toml
beat-event = { git = "https://github.com/maxeliseyev/beat-volumetric", rev = "<pin>", package = "beat-event" }
beat-leveler-core = { git = "https://github.com/maxeliseyev/beat-volumetric", rev = "<same pin>", package = "beat-leveler-core" }
```

Path-deps внутри checkout volumetric резолвятся там; equalizer видит только rlib. Один pin. CI: секрет с read access, если репо приватный.

Первые PR — macOS triples; `else` линкует `Threads`, `dl`, `m`. `make test` без Rust зелёный. С `RUST=ON`: cargo test/clippy/fmt, оракул, `--check` заголовка.

### C ABI RT (предлагаемый)

Имена в духе `beat_leveler_*`, префикс `beat_align_`.

Dual-impl с B.3 — **блочный**. Оракул зовёт `process(block)`, не `processSample` в цикле. `PluginProcessor` после B.5 тоже.

```c
#define BEAT_ALIGN_FFI_ABI_VERSION 1
#define BEAT_ALIGN_MAX_CHANNELS 24

typedef struct BeatAlignRt BeatAlignRt; /* opaque, ~0.55MB delay+rotator, zeroed_in */
/* AnalysisRing сюда не входит — C++, 8 s */

int32_t beat_align_rt_new(BeatAlignRt** out);
int32_t beat_align_rt_prepare(BeatAlignRt*, double sample_rate, int32_t channels);
void    beat_align_rt_reset(BeatAlignRt*);
void    beat_align_rt_free(BeatAlignRt*);

void beat_align_rt_set_delay(BeatAlignRt*, int32_t ch, float delay_samples);
void beat_align_rt_set_invert(BeatAlignRt*, int32_t ch, bool invert);
void beat_align_rt_set_rotation(BeatAlignRt*, int32_t ch, float hz, float amount);
void beat_align_rt_snap(BeatAlignRt*); /* offline: без 5 ms smoothing */

int32_t beat_align_rt_reported_latency(const BeatAlignRt*); /* ceil(max applied)+2 */

/* in-place, planar, блок. PluginProcessor не вызывает это по сэмплу. */
void beat_align_rt_process(BeatAlignRt*,
                           float* const* channels,
                           int32_t num_channels,
                           int32_t num_samples);

/* Track C apply: working set, не документ и не Vec сэмплов.
   BEAT_ALIGN_GAIN_SLOTS == 64 — max overlapping envelopes на плоскость
   (как LEVELER_SCHEDULES), не размер Detect. Две плоскости, чтобы A+B
   не вытесняли стемы: bus[64] и ch[24][64]. */
#define BEAT_ALIGN_GAIN_SLOTS 64
typedef struct BeatAlignGainApply BeatAlignGainApply; /* opaque, zeroed_in */
typedef struct BeatAlignGainSlot {
    int64_t start, onset, hold_end, protected_until, end; /* session samples */
    float gain;          /* target linear; 1.f = unused channel */
    uint32_t curve;      /* linear / curved */
    uint8_t active;
} BeatAlignGainSlot;

int32_t beat_align_gain_new(BeatAlignGainApply** out);
void    beat_align_gain_reset(BeatAlignGainApply*); /* stop/seek: та же эпоха, пустой set */
void    beat_align_gain_free(BeatAlignGainApply*);

/* Заменяет working set одной плоскости (не append в документ).
   channel -1 = bus, 0..23 = stem. count > 64 → oldest out, dropped++.
   Слоты, чей [start,end] пересекает ближайший блок+хвост. */
int32_t beat_align_gain_publish(BeatAlignGainApply*,
                                const BeatAlignGainSlot* slots, int32_t count,
                                int32_t channel);

/* start_sample — сэмплы сессии, эпоха Event.timeSamples.
   Bench = FilePlayer position; host = playhead clock.
   Пустой set = identity. PDC не меняет. */
void beat_align_gain_apply(BeatAlignGainApply*,
                           float* const* channels, int32_t nch, int32_t n,
                           int64_t start_sample);
```

`processSample` может остаться в C++-адаптере `src/rust/RustDsp.h` **для тестов**. `PluginProcessor` и оракул dual-impl идут блоком. Фасад `RealtimeAligner` = delay+rotator. Apply — отдельный handle с тем же циклом жизни, что `BeatAlignRt` (`new`/`reset`/`free`). Delay/rotator в Track C остаются C++; `BeatAlignRt` появляется только если откроют Track B. `BeatAlignLookahead` **не вводится**. Планарные `nch × n` коэффициенты для осциллографа считаются *внутри* `apply`.

Пока dual-impl жив, C++ `FractionalDelay` остаётся для Glide/Crossfade/Exporter. Адаптер не подменяет эти callers псевдонимом `#if` посэмплово.

### C ABI analysis (предлагаемый, позже)

Worker может звать Rust без opaque DSP-машины на каждое поле: `GccPhat` владеет FFT-буферами, alloc при создании — это `*_new`, не callback.

```c
typedef struct BeatAlignGcc BeatAlignGcc;
int32_t beat_align_gcc_new(BeatAlignGcc**, int32_t fft_order, float weighting);
BeatAlignGccResult beat_align_gcc_estimate(BeatAlignGcc*,
    const float* reference, const float* signal,
    int32_t num_samples, int32_t max_lag, double sample_rate);
```

`BeatAlignGccResult` — `repr(C)` копия `GccPhat::Result` (`lagSamples`, `phatPeak`, `peakRatio`, `unweightedAtLag`, `invert`, `valid`). Полярность — знак невзвешенной корреляции в лаге (инвариант 6).

ABI `AlignmentEngine` / `OnsetAnalysis` **не фиксируем в этом документе** — проектируются в PR B.7–B.8. Контракт, который уже верен:

- alloc только в `*_new` / `prepare`; worker не аллоцирует в `estimate`/`run` сверх заранее выделенного scratch;
- `OnsetFeatures` — либо буферы caller-owned (`float* flux, loudness, bands` + длины), либо opaque handle, который worker `free` в том же потоке; не `Vec` через ABI;
- `Document` ABI не пересекает (инвариант 18);
- `SpectralFluxDetector` остаётся в `beat_doc` / C++; B.8 может брать `OnsetFeatures` из Rust, детектор — нет.

### Параметры APVTS при композиции с левелером

Инвариант 7: существующие ID не переименовывать, слотов 24.

Не трогать: `global.*`, `ch01.enabled`, `ch01.delayMs`, `ch01.polarity`, `ch01.rotatorAmount`, `ch01.rotatorHz`, `ch01.mute/solo/role/pan/levelDb`.

Добавлять только новым PR Track C, version bump minor:

```
global.levelerMode          # off / perStem / kitBus / perStemAndBus
                            # off или пустой снимок → identity, PDC = align+interpolator
global.levelerStrength      # 0..1, как volumetric strength
global.levelerLength        # 0..1 → Hold/Release через LengthMacro
ch01.levelerEnabled         # bool, default off; channelParamId(i, "levelerEnabled")
                            # слоты 1..24 есть; OH/room default off
```

`g_bus` кормится `global.reference` (уже существующий ID). Отдельный `global.levelerSidechain` в MVP не заводить.

Не копировать все Advanced-ручки volumetric в таблицу каналов в первом PR. Amount + Length + per-channel enable. Остальное — когда C услышан.

Volumetric ID (`strength`, `length`, …) живут в другом плагине; коллизий нет. Не пытаться разделить state между двумя бандлами.

---

## Data Model Changes

Язык не меняет модель документа (инвариант 18).

`beat::doc::Event` остаётся богаче `OnsetEvent`. Поле задержек (`DelayField`) по-прежнему хранит сырой TDOA и `returnFactor` (инвариант 16, `decisions/room-delay-is-returned-not-removed.md`):

```
applied[i] = max(d) − (1 − r[i]) · d[i]   ≥ 0
```

Порт на Rust, если дойдёт до `beat-doc`, обязан сохранить:

- `Origin` / provenance при переанализе (правка пользователя не затирается);
- признаки отдельно от решений (`FeatureCache`);
- пути — строки, время — сэмплы от нуля сессии;
- нет JUCE, нет окон, нет хоста.

Миграция стейта плагина этапа 1: не нужна для Track 0/B. Track C добавляет параметры с дефолтом «выключено»; старые сессии звучат как сейчас (0 мс extra latency). Тест миграции — по образцу volumetric `test_state_migration.cpp`.

Sidecar JSON (шаг 7.7) проектируется **до** Rust-doc: схема не должна предполагать `OnsetEvent` 40 байт. Если sidecar пишется на этапе 2 на C++, Rust-doc потом читает ту же схему.

Расписание динамики: полный список живёт в `Document` / C.1 (alloc, все удары сессии). RT working set — не часть документа и не sidecar; это окно playhead. Не сериализовать 64 слота как «все события».

Нет ABI-совместимости `Event` ↔ `OnsetEvent`. Есть функция маппинга и тест: id ≠ 0, id в диапазоне `int`, `timeSamples = (double)onset_sample`, provenance 0..3.

---

## Alternatives Considered

### 1. Остаться на C++ в equalizer навсегда; volumetric — чёрный ящик за C ABI

**Суть.** Equalizer не портирует delay/GCC. Track C заводит **минимальный** workspace (`beat-equalizer-ffi` + git+rev `beat-leveler-core`) и вставляет gain law. Анализ, delay, документ остаются C++. Не линковать `beat_leveler_ffi.a`.

**За.** Нулевой dual-impl tax на GCC-PHAT; этап 2 не тормозит; контракт онсетов всё равно полезен; JUCE/Catch2 не трогаем; 24-ch delay уже слышен и покрыт тестами.

**Против.** Два языка в combine навсегда; инварианты RT equalizer по-прежнему дисциплина; общий `flux_increase` живёт в Rust и дублируется в `OnsetAnalysis.cpp:111`; вынос `beat-event` без потребителя-Rust в equalizer бессмыслен, пока нет ffi-крейта.

**Решение 2026-11-30:** выбранный путь для alignment DSP. Track 0 + C. Track B отложен до нового решения, не «потом в том же квартале».

### 2. Портировать только RT (delay/rotator); analysis, `AnalysisRing` и `beat_doc` оставить C++

**Суть.** `beat-align-rt` + ffi для delay/rotator. `AnalysisRing`, `GccPhat`, `beat_doc` остаются C++.

**За.** Именно delay/rotator выигрывает от `no_std` без 147 МБ `Zeroable`. Объём ~1k LOC C++. Analysis ещё может двигаться; кольцо 8 с трогать незачем. Смешанный граф: `processBlock` стадия 2 → Rust, `AnalysisWorker` → C++ `AlignmentEngine`, export → C++ `FractionalDelay` пока рендереры не переключены.

**Против.** Пока export зовёт C++ delay, это две реализации одного блока — оракул обязан покрывать C++-объект. Долгоживущий гибрид: `beat_dsp` не исчезает.

**Решение 2026-11-30:** не делать. Delay/rotator остаются C++. Если Track B когда-нибудь откроют — это будет первый срез, не сейчас.

### 3. Полный порт dsp+doc в `no_std` everywhere, как «volumetric но больше»

**Суть.** Всё, включая `Document`, `FeatureCache`, 8-секундные окна, GCC с переменным FFT, — `no_std` без `alloc`, ёмкости-константы на 192 кГц × 24.

**За.** Одна дисциплина памяти.

**Против, и поэтому это неверно.**

- Live `AnalysisRing` уже 8 с × 24 ch ≈ 147 МБ, плюс worker scratch. Это не гипотеза «если держать целиком». `OnsetAnalysis::run` дополнительно возвращает `vector<float> flux` на hop 2.5 мс. Volumetric детектор ограничивает историю 128 кадрами, потому что он **потоковый**. Equalizer анализ — файловый/оконный плюс 8-секундное live-кольцо.
- `Document` хранит `std::string` путей, журнал правок, `std::map` поля задержек (`DelayField.h`). Без alloc это искусственный arena-allocator на максимальный проект. Это не RT-инвариант, это самодельный heap.
- `GccPhat` уже аллоцирует спектры под `fftOrder`. Worker имеет право.
- Volumetric ADR 0002 сам ограничивает `no_std` **аудиопотоком**. Следовать прецеденту — значит не расширять его на документ.

**Решение:** отвергнуть. Split по потоку обязателен.

### 4. Монорепо сейчас vs два репо + shared crates vs git subtree

| | Монорепо сейчас | Два репо + git pin | subtree `rust/` |
|---|---|---|---|
| Сборка volumetric без equalizer | ломается или submodule-ад | как сейчас, его инвариант | volumetric не меняется |
| Dual-impl tax | один раз | пин + bump | две копии, хуже |
| История / PR-культура | надо склеивать два `main` | без изменений | subtree merge шум |
| Продуктовая identity | риск слить ID «заодно» | ID стабильны | стабильны |
| Гитара как отдельный релиз | DMG из монорепо странный | `make release-dmg` volumetric | ок |

**Решение:** сейчас — два репо. Equalizer берёт crates гитом с `rev`. Третий `beat-crates` — когда пин volumetric начнёт блокировать equalizer (цикл «ждём релиз volumetric ради одной правки `flux_increase`»). subtree — нет. Монорепо — не раньше, чем оба продукта выйдут из 0.x и будет отдельное решение; не hidden side-effect порта.

### 5. nih-plug / CLAP-first rewrite плагин-слоя

ADR 0002 для volumetric это **явно исключил**. Для equalizer — тем более:

- этап 1 уже шипится как VST3+AU+Standalone в Reaper, ID `Bteq`/`Algn`, APVTS схема, Basic/Advanced UI, стенд с `FilePlayer`;
- целевой хост MVP — Reaper + Standalone, не CLAP-экосистема;
- GPL JUCE, splash обязателен (инвариант 10); уход на nih-plug не отменяет лицензионный вопрос, если JUCE всё ещё в бандле, и создаёт новый, если нет;
- UI редактора этапа 2 (стек волн, маркеры, source-centric таблица) — основная стоимость, она уже на JUCE;
- Windows и так отложен; менять plugin framework = третий фронт.

**Решение:** отвергнуть. JUCE-адаптер остаётся. CLAP — неблокер после VST3/AU, отдельное решение, не часть Rust-ядра.

---

## Security & Privacy

Угроза не «удалённый атакующий», а **хост-процесс**.

| Угроза | Серьёзность | Митигация |
|---|---|---|
| `panic` в callback убивает DAW (`panic = "abort"`) | высокая | clippy deny unwrap/expect/panic; `Result` на prepare; индексация колец только с доказанным модулем ёмкости (как ADR 0002) |
| FFI use-after-free / aliasing `&mut` между аудио и UI | высокая | opaque handle; объект, который делят потоки, не превращается в `&mut`; writer/reader — отдельные `UnsafeCell`, правило в заголовке; `no_alloc.rs` |
| `Box::new` большого RT-объекта на стеке 512 КБ | средняя | `zeroed_in` для delay (~0.55 МБ). Снимок расписания — десятки КБ. `AnalysisRing` 147 МБ остаётся C++ `std::vector` на куче в `prepare` |
| Поставка закрытого бинаря без коммерческой JUCE | юридическая | инвариант 10; Rust не меняет лицензию JUCE-адаптера |
| FFTW / GPL-зависимость в Rust | юридическая | не брать; pffft допустим; dev-зависимости MIT/Apache, как volumetric |
| Сеть, телеметрия наружу | нет | плагин офлайн; не добавлять |

Персональных данных нет. Пути файлов в `Document` остаются локальными. Sidecar не должен писать абсолютные пути чужих машин без решения — это уже правило этапа 2, не Rust.

---

## Observability

Порт без наблюдаемости = «зелёный и бесполезный» (AGENTS.md про синтетику vs реальный кит).

| Слой | Что | Где |
|---|---|---|
| Dual-impl оракул | побитово delay/rotator/gcc **блоком** при `-ffp-contract=off`; иначе ULP | `tests/test_rust_oracle.cpp` по образцу volumetric. C++ delay, пока его зовут рендереры, тоже под оракулом |
| Продуктовые DSP-тесты | 0 / 0.25 / 1 / 5.5 / 11.3 сэмпла @ 48 и 96 кГц, ошибка < 0.1; инверсия; ложный период 20 мс при τmax = 12 мс; `applied ≥ 0`; dry/wet | уже в `tests/test_gcc_phat.cpp`, `test_fractional_delay.cpp`, `test_latency_model.cpp` — гонять обе реализации |
| Контракт онсетов | CSV scenarios + equalizer events | Track 0; precision/recall раздельно (инвариант 13) |
| `no_alloc` | считающий аллокатор вокруг RT process | `rust/.../tests/no_alloc.rs` |
| Сборка | clippy `-D warnings`, rustfmt, cbindgen `--check` | ctest, как volumetric |
| Слух | Standalone / Reaper; PDC; блок 32 | gate перед default ON; `docs/reaper-testing.md` |
| Реальный кит | `BEAT_REAL_KIT_DIR`, `[real-kit]` skip без переменной | не заменять оракулом |
| CPU | 24 ch × delay+rotator блок; стадия 3 — envelope на сэмпл из working set (≤64 / плоскость), **без** FFT и без extra delay | замер до default ON; регресс > 2× CPU при `levelerMode=off` — блокер cutover. Отдельный замер стадии 3 на блоке 32 |

Логирования из callback нет и не будет (volumetric invariant 1). Статус анализа — строки UI (`analysisStatus`, `detectStatus`), как сейчас.

Метрик в проде (OTel и т.п.) нет; это десктоп-плагин. «Алертинг» = красный ctest и сломанный слуховой gate.

---

## Rollout Plan

Фича-флаг: `BEAT_EQUALIZER_RUST` (CMake) + `make test RUST=ON|OFF`. Default OFF до явного PR cutover.

Стадии:

1. **Track 0** на C++ — можно вливать в `main` сейчас, не ждёт Rust.
2. **Track A** в volumetric — не блокирует этап 2 equalizer.
3. **Track C** после A.3 и gate_A: крошечный `beat-equalizer-ffi`, git+rev `beat-leveler-core`. Не volumetric CMake target. C.3pre режет callback; C.3 — apply. Delay остаётся C++.
4. **Track B** — не в rollout, пока нет нового решения.

Флаг `BEAT_EQUALIZER_RUST` в Track C включает только ffi левелера. Default OFF, пока C.0 не стабилен; cutover ffi — не удаление `FractionalDelay.cpp`.

Rollback: `BEAT_EQUALIZER_RUST=OFF` (C++ delay как сейчас; без apply). Export/glide всегда на C++ delay, пока не откроют Track B.

Windows: не в тех же PR. `cmake/Rust.cmake` сразу с non-Apple веткой, чтобы не закладывать Apple-only.

---

## Проблемы и решения

| # | Проблема | Severity | Решение |
|---|---|---|---|
| 1 | Порт GCC параллельно с `feat` на тех же файлах | высокая | Узкий gate_B: нет in-flight `feat` на `GccPhat`/`Fft`/`OnsetAnalysis`/`AlignmentEngine`. 7.2–7.4 не блокер. WSOLA-порт — после 7.5–7.6 в `main`. RT delay/rotator от этапа 2 не зависит. |
| 2 | Молчаливые +56 мс к этапу 1 ломают PDC кита относительно сессии | высокая | Документ-driven C/A/B **не** добавляют 56 мс. PDC = align + интерполятор. Пустой снимок и `levelerMode=off` — identity. Live detection без документа запрещена. |
| 3 | Скаляр `gain_per_channel` на блок / `Vec` сэмплов / memcpy первых 64 Event | высокая | Документ = все события. `publish` заменяет working set пересекающего окна. 64 = concurrent envelopes, overflow = oldest+dropped. Две плоскости bus/stem. `start_sample` = session samples. |
| 4 | N-out превращается в микшер «kit bus stereo» | высокая | Инварианты 3 и 15. B — скалярный/групповой gain на существующих выходах. Сумма для слуха — монитор. Отдельный volumetric на шине кита в DAW остаётся валидным. |
| 5 | FFT/медиана `StreamingLeveler::process` в `processBlock` ломает инвариант 1 | высокая | Не импортировать callback-детектор. Worker/документ публикует расписание; RT только delay+apply. Live без документа — не продукт этапа 1. |
| 6 | `no_std` без alloc на GCC/doc | высокая | Не делать. Split крейтов по потоку. |
| 7 | Clang FMA vs Rust never-FMA | средняя | `-ffp-contract=off` на C++-копии, пока жив оракул. libm через explicit extern. Повторить `std::min`/`max` семантику NaN/знака нуля. |
| 8 | Оракул GCC не бьётся побитово после смены FFT | средняя | Пока тот же radix-2 — bitwise. Смена на pffft — отдельный PR, допуск ULP; продуктовый порог уже 0.1 сэмпла. Полярность — точное равенство знака. |
| 9 | `beat::doc::Event` ≠ `OnsetEvent` по layout, ширине id и времени | средняя | Не ABI. Адаптер: reject id 0, id влезает в `int`, `timeSamples = (double)onset_sample`. Субсэмпл — поле equalizer после GCC. |
| 10 | `path = "../beat-volumetric"` ломает CI и второй клон | средняя | Git pin / tag. Volumetric не зависит от equalizer. |
| 11 | Третий потребитель правит `beat-event`, volumetric не замечает | средняя | Пока крейт живёт в volumetric — bump через PR там. После выноса в `beat-crates` — semver и pin. |
| 12 | Panic в callback | высокая | Как ADR 0002: abort, clippy deny, без unwrap. |
| 13 | Universal binary + Corrosion | средняя | Не Corrosion; `cmake/Rust.cmake` + lipo. Скопировать уроки volumetric шаг 1. |
| 14 | Rust как обязательный toolchain у второго разработчика equalizer | средняя | До default ON — нет: `make test` без cargo. После — rustup, как volumetric README. Зафиксировать в `docs/onboarding.md` в том же PR, что default ON. |
| 15 | Этап 2 UI/export откладывается «пока не перепишем на Rust» | высокая | Явный non-goal. 7.2–7.8 идут на C++. Этот документ не лицензия остановить монтаж. |
| 16 | Dual-impl: фикс бага только в одной копии | высокая | Как volumetric: DSP-фикс либо до порта в C++, либо в обоих под оракулом, либо после удаления C++. Не в PR порта. |
| 17 | AnalysisRing 147 МБ + scratch + FilePlayer на 192 кГц | средняя | Это уже факт `prepareToPlay`, не новость порта. Кольцо не переносить в `no_std` в Track B. Не урезать Analyze до 1 с. Снимок apply — десятки КБ. |
| 18 | Identity merge `Algn`+`Lvld` ломает сессии | высокая | Не делать. Два бандла. Multicombine — фичи внутри `Algn`, не новый код плагина взамен обоих. |
| 19 | GPL JUCE + закрытый шип «потому что ядро Rust» | высокая | Инвариант 10. Язык ядра не меняет лицензию адаптера. |
| 20 | Windows triples забыты в `rust-toolchain.toml` | низкая | Сейчас volumetric pins только Apple targets. Когда Windows — добавить triple в toolchain **отдельным** PR, не блокируя macOS. CMake else-ветка уже есть. |
| 21 | Equalizer `OnsetAnalysis` опорой «предыдущий кадр» ловит хвосты бочки, volumetric это уже чинил (0.15.2) | средняя | Не менять equalizer-детектор «заодно» с подключением векторов. Track 0 фиксирует **текущее** поведение CSV. Перенос опоры 50 мс — отдельный `fix/` с precision/recall, не порт. |
| 22 | Два Rust `staticlib` / leak `BEAT_LEVELER_RUST=1` | высокая | Один workspace, один `beat-equalizer-ffi`. `beat-leveler-core`/`beat-event` — git+rev rlib. Не volumetric CMake target. |
| 25 | B.10 удаляет `FractionalDelay.cpp`, а Glide/Crossfade/Exporter ещё линкуют его | высокая | Удалять только нессылаемые файлы. C++ delay/rotator живут, пока все callers не на C ABI. Оракул покрывает C++-объект рендереров. |
| 26 | FFI `processSample` × 24 × N в `processBlock` | высокая | Dual-impl блоком с B.3. B.5 режет callback на 4 стадии. `processSample` — тесты. |
| 23 | `AlignmentSnapshot` vs APVTS: порт «снимка» не тот объект, что звучит | средняя | Звук = атомики delayMs. Не строить lock-free snapshot «как volumetric HitScope» без нужды. Snapshot остаётся UI. |
| 24 | Оценка «неделя» | высокая | Не обещать. Калибр — volumetric × сложность 24ch/worker. 6–12 недель чистого RT+analysis после гейтов. |

---

## Решения пользователя (2026-11-30)

Открытых вопросов, которые блочат план, нет. Ниже — принятые ответы.

### Решено явно

1. **Track B не стартует.** Alignment DSP остаётся C++. Rust в equalizer — только закон левелера + `beat-equalizer-ffi`. Не портировать delay/rotator/GCC/onset «чтобы язык совпадал». Track B в PR Plan — deferred / not scheduled; очередь его не содержит. Новое решение нужно, чтобы открыть.
2. **`beat-event` остаётся в volumetric с git+rev pin.** Репозиторий `beat-crates` — только когда пин начнёт блокировать equalizer. Не subtree.
3. **Нет живой детекции без документа в host-плагине этапа 1.** Инвариант 1 не вырезается. Нет +56 мс PDC. Нет `BeatAlignLookahead`. Живой кит без Detect → отдельный volumetric (`Bvlt`/`Lvld`) на стеме.
4. **`g_bus` кормится `global.reference`.** Не live-сумма. max-energy close — не default; в C.4 не входит.

### Решено рекомендацией документа

5. **Per-stem на OH:** default off; ID `chNN.levelerEnabled` есть на всех 24 слотах.
6. **API `beat-leveler-core`:** `ScheduledGain` + `envelope` (A.3) до C.3. Не `Vec` сэмплов, не `StreamingLeveler::process`.
7. **Общий FFT:** нет в v1 (и Track B отложен).
8. **Лицензия крейтов:** `publish = false`; MIT-сплит не делать, пока кто-то не публикует crates.io.
9. **По-ударное выравнивание vs язык:** слух этапа 2 важнее языка. Track B deferred это закрепляет. Вопрос `drum-editor-plan.md` §11 остаётся продуктовым, не блокером этого документа.

---

## References

- `/Users/maximeliseyev/Code/beat-equalizer/AGENTS.md` — инварианты 1–18, слои, запрет FFTW, процесс PR.
- `/Users/maximeliseyev/Code/beat-equalizer/docs/drum-editor-plan.md` §9 — этапы; шаг 7.2 следующий продуктовый.
- `/Users/maximeliseyev/Code/beat-equalizer/docs/detector-design-recommendations.md` — лестница, 1.6 воспроизводимость, сменный детектор.
- `/Users/maximeliseyev/Code/beat-equalizer/docs/hit-segmentation-recommendations.md` — инвариант 17.
- `/Users/maximeliseyev/Code/beat-equalizer/docs/decisions/room-delay-is-returned-not-removed.md` — инвариант 16.
- `/Users/maximeliseyev/Code/beat-equalizer/docs/decisions/editor-in-standalone-ara-is-delivery.md` — документ без хоста.
- `/Users/maximeliseyev/Code/beat-equalizer/src/plugin/PluginProcessor.cpp` — фактический `processBlock`.
- `/Users/maximeliseyev/Code/beat-equalizer/src/dsp/Constants.h`, `GccPhat.{h,cpp}`, `Fft.cpp`, `FractionalDelay.cpp`, `OnsetAnalysis.cpp`, `LatencyModel.h`, `AnalysisRing.h`.
- `/Users/maximeliseyev/Code/beat-equalizer/src/doc/Event.h`, `Document.h`, `DelayField.h`, `SpectralFluxDetector.h`.
- `/Users/maximeliseyev/Code/beat-volumetric/docs/decisions/0002-rust-core.md` — прецедент порта.
- `/Users/maximeliseyev/Code/beat-volumetric/docs/plan.md` — шаги 1–7 Rust.
- `/Users/maximeliseyev/Code/beat-volumetric/cmake/Rust.cmake` — cargo + lipo, не Corrosion.
- `/Users/maximeliseyev/Code/beat-volumetric/rust/beat-event/src/lib.rs` — `OnsetEvent`, `flux_increase`.
- `/Users/maximeliseyev/Code/beat-volumetric/contract/onset-vectors/README.md` — генератор и правила сверки.
- `/Users/maximeliseyev/Code/beat-volumetric/src/dsp/StreamingLeveler.cpp` — `LatencyBudget{4, 50, 2}` = 56 мс.
- `/Users/maximeliseyev/Code/beat-volumetric/src/plugin/CMakeLists.txt` — `Bvlt` / `Lvld`.
- `/Users/maximeliseyev/Code/beat-equalizer/src/plugin/CMakeLists.txt` — `Bteq` / `Algn`.

---

## PR Plan

Два репозитория, четыре трека. Трек можно переплетать только там, где указаны зависимости. Каждый PR — один шаг, independently reviewable.

Культура: ветка `feat/` | `fix/` | `chore/` | `docs/` | `test/` от `main`, squash, не мешать DSP и UI.

### Track 0 — замок контракта (equalizer, без Rust)

Делать **сейчас-ish**, параллельно этапу 2. Не блокирует 7.2.

#### PR 0.1 — `test(dsp): consume volumetric onset-vector scenarios`

- **Файлы:** `tests/contract/onset-vectors/` (копия `scenarios.csv` + README с pin commit volumetric), `tests/test_contract_vectors.cpp`, `tests/CMakeLists.txt`, коротко `docs/detector-design-recommendations.md` (ссылка на векторы).
- **Зависимости:** нет.
- **Суть:** генератор синтетики по формуле volumetric README; прогон `OnsetAnalysis` с параметрами equalizer; сверка формата кадров. Ожидаемые `events-equalizer.csv` записываются этим PR. Не менять hop/полосу. Не подключать cargo.

#### PR 0.2 — `docs: map OnsetEvent to beat::doc::Event`

- **Файлы:** `docs/decisions/onset-event-mapping.md` (новый ADR), ссылка из `detector-design-recommendations.md` и `AGENTS.md` только если инвариант не меняется (скорее не меняется).
- **Зависимости:** логически после 0.1, можно вместе, если объём мал; предпочтительно отдельно (git-workflow: docs vs test).
- **Суть:** таблица полей, provenance, ширина `EventId` vs `u64`, `SamplePos` vs `i64`, reject id 0, запрет ABI-`static_assert`.

#### PR 0.3 — `feat(doc): adapt OnsetEvent into Event`

- **Файлы:** `src/doc/OnsetEventAdapter.{h,cpp}`, `tests/test_onset_event_adapter.cpp`, возможно дублирование POD `OnsetEvent` в `src/doc/` **или** header-only копия layout из volumetric `src/dsp/Event.h` с комментарием pin. Не линковать volumetric.
- **Зависимости:** 0.2.
- **Суть:** односторонняя функция; reject id 0; ошибка если id не влезает в `int`; `timeSamples = (double)onset_sample`; `confidence`, `origin`; `kind = unknown`; observations пустые. Тест на enum 0..3 и на переполнение id.

---

### Track A — volumetric дорезает Rust (репозиторий beat-volumetric)

Equalizer не начинает production-зависимость от `beat-leveler-core` до A.2+ и не линкует volumetric `staticlib` никогда.

#### PR A.0 — слуховой gate (не код)

- Прослушать 0.16.0 / текущий `main` с `RUST=ON` в Reaper и Logic: PDC 56 мс, блок 32, автоматизация, старые сессии, CPU. Запись в `docs/status.md` volumetric.
- **Зависимости:** шаги 1–5 уже в `main`.
- **Блокер для A.1.**

#### PR A.1 — `chore: default BEAT_LEVELER_RUST=ON` (`feat/rust-default`)

- **Файлы:** `CMakeLists.txt` option default, `Makefile` docs, `README.md`, `docs/plan.md`, `docs/status.md`, `AGENTS.md`.
- **Зависимости:** A.0.
- **Суть:** шаг 6 ADR 0002. Поведение звука не менять.

#### PR A.2 — `chore: remove C++ DSP copies` (`chore/remove-cpp-dsp`)

- **Файлы:** удаление перенесённых `src/dsp/*` копий, оракул, `-ffp-contract=off`, адаптеры, которые больше не нужны; `tests/` упростить.
- **Зависимости:** A.1 + период, где default ON не принёс регрессий.
- **Суть:** шаг 7. После этого equalizer берёт `beat-leveler-core` как единственную реализацию закона (rlib), не C++-копию volumetric.

#### PR A.3 — `feat: gain law without StreamingLeveler::process` (блокер Track C)

- **Файлы:** `rust/beat-leveler-core` (новый модуль), тесты. **Не** менять поведение `StreamingLeveler::process`. Volumetric ffi может экспортировать это для своего стенда; equalizer всё равно возьмёт rlib.
- **Зависимости:** A.2 предпочтительно (иначе править две копии).
- **Суть:** публичный `ScheduledGain` + `envelope(item, sample, beneath)` (как private в `leveler.rs` / `StreamingLeveler.h:86`). 64 слота = concurrent working set (`LEVELER_SCHEDULES`), overflow = replace oldest + dropped. Документ/C.1 хранит все события; RT `publish` подставляет пересекающее окно. Нет детектора, нет 56 мс, нет `Vec` сэмплов. Без этого C.3 не начинать.

#### PR A.4 — `chore: publish beat-event as a versioned git crate`

- **Файлы:** `rust/beat-event/Cargo.toml` (оставить `publish = false` на crates.io, но тег репо), README «как зависеть по git+rev», возможно `package.version` не `0.0.0`.
- **Зависимости:** можно после шага 4 (крейт уже есть); практично после A.2.
- **Суть:** equalizer Track B / поздний 0.3 не path-depends.

---

### Track B — Rust RT, затем analysis — **deferred / not scheduled**

Решение 2026-11-30: **не начинать.** PRs ниже — архив на случай нового решения. Не ставить в очередь. Не смешивать с Track C. Нарезка `processBlock` для динамики — **C.3pre**, не B.5.

#### PR B.1 — `docs: accept Rust-core decision for equalizer`

- **Файлы:** `docs/decisions/rust-core.md` (этот дизайн, ужатый до ADR), правки `AGENTS.md` (toolchain optional, инварианты те же), `docs/plan.md` или ссылка из `drum-editor-plan.md` «язык ядра — не этап продукта».
- **Зависимости:** нет. Не останавливает 7.2.
- **Суть:** принять split крейтов, флаги, гейты. Без `rust/` кода, либо только пустой workspace — лучше без кода, чтобы ADR не смешивать со сборкой.

#### PR B.2 — `chore(build): add rust workspace and BEAT_EQUALIZER_RUST=OFF`

- **Файлы:** если C.0 **уже** в `main` — только члены `beat-align-rt` / (позже) analysis в существующий `rust/Cargo.toml`; **не** второй workspace, не второй `cmake/Rust.cmake`, не второй option. Иначе: `rust/Cargo.toml`, `rust-toolchain.toml` (1.100.0, как volumetric), `cmake/Rust.cmake`, `CMakeLists.txt` option OFF, `Makefile` `RUST=ON|OFF`, `scripts/rust-header.sh`, `rust/beat-equalizer-ffi` hello-ABI (`abi_version()`), тест `[rust]` skipped/off.
- **Зависимости:** B.1. Toolchain pin согласовать с volumetric. Симметрично C.0 («если B.2 уже есть — только git-deps»).
- **Суть:** шаг-клон volumetric 1, либо инкремент к C.0. `make test` без cargo зелёный. Universal lipo. Не Corrosion. Не линковать volumetric target.

#### PR B.3 — `feat(dsp): port FractionalDelay and LatencyModel to beat-align-rt`

- **Файлы:** `rust/beat-align-rt/`, ffi `beat_align_rt_process` (блок), `src/rust/RustDsp.h`, `tests/test_rust_oracle.cpp` (delay 0/0.25/1/5.5/11.3 @ 48/96 **блоками** 1/64/127), `-ffp-contract=off` на `beat_dsp`, `no_alloc.rs`.
- **Зависимости:** B.2.
- **Суть:** оракул побитово на `process(block)`. `PluginProcessor` ещё на C++ delay. `processSample` в адаптере — только тесты. Поведение не менять (smoothing 5 мс, Lagrange 5, latency 2). `kMaxDelayMs` не менять.

#### PR B.4 — `feat(dsp): port AllpassRotator` (без AnalysisRing)

- **Файлы:** тот же крейт, `set_rotation` + блок `process` уже с rotator, оракул `tests/test_allpass_rotator.cpp` dual блоком.
- **Зависимости:** B.3.
- **Суть:** 24 ch @ 192 кГц, `zeroed_in` для delay+rotator (~0.55 МБ). **Не** портировать `AnalysisRing`. Не на стеке.

#### PR B.5 — `feat(plugin): restructure processBlock into four stages; delay/rotator via Rust behind the flag`

- **Файлы:** `src/plugin/PluginProcessor.cpp` (обязательно), `CMakeLists.txt` link `beat_equalizer_ffi` при ON.
- **Зависимости:** B.4.
- **Суть:** поведение-нейтральная нарезка callback: (1) `analysisRing.write`, (2) delay+rotator **блок**, (3) **passthrough** (точка под apply расписания, без DSP и без latency), (4) mute/solo/monitor/mono-sum/scope. При `RUST=ON` стадия 2 — `beat_align_rt_process`. Нет FFI на сэмпл. GUI не менять. Standalone. `make test RUST=ON|OFF`. Кольцо по-прежнему C++ 8 с. Если C.3pre уже нарезал стадии — этот PR только подключает Rust к стадии 2.

#### PR B.6 — `feat(dsp): port Fft and GccPhat`  **(узкий gate_B)**

- **Файлы:** `rust/beat-align-analysis/`, ffi gcc, оракул `tests/test_gcc_phat.cpp` dual: integer, subsample, polarity unweighted, **ложный период 20 мс при τmax = 12 мс**, 48 и 96 кГц.
- **Зависимости:** B.2; **узкий gate_B** (нет in-flight `feat` на `GccPhat.cpp`/`Fft.cpp`/`OnsetAnalysis.cpp`/`AlignmentEngine.cpp`). Не ждать 7.2–7.4.
- **Суть:** тот же radix-2, bitwise. Поиск только в `[-τmax,+τmax]`, полоса 100–8 kHz, weighting параметр. Инварианты 5 и 6.

#### PR B.7 — `feat(dsp): port AlignmentEngine and Coherence`

- **Файлы:** analysis crate, ABI этого PR (alloc в `*_new`, нет `Document` через FFI), `AnalysisWorker` может звать Rust за флагом, оракул `test_alignment_engine.cpp` / `test_coherence.cpp`.
- **Зависимости:** B.6.
- **Суть:** медиана лага, мажоритарная полярность, `applied ≥ 0`, rotator search. Worker alloc OK. ABI не фиксировать раньше этого PR.

#### PR B.8 — `feat(dsp): port OnsetAnalysis, PeakPicker, Envelope, HitSegment`

- **Файлы:** analysis crate, dual `test_onset_analysis.cpp`. `SpectralFluxDetector` остаётся в `beat_doc`; может читать `OnsetFeatures` из caller-owned буферов Rust. Track 0 CSV должен пройти.
- **Зависимости:** B.6, PR 0.1.
- **Суть:** опора = предыдущий кадр, hop 2.5 мс — **не** подменять на volumetric 50 мс. Детектор doc не переносить в `beat-align-analysis`.

#### PR B.9 — `chore: default BEAT_EQUALIZER_RUST=ON`

- **Файлы:** CMake default, onboarding (`docs/onboarding.md`: rustup), `VERSION` minor, `CHANGELOG.md`.
- **Зависимости:** B.5 слышен; B.7–B.8 если analysis уже за флагом, иначе default ON только для стадии 2 — допустимо. Не ждать doc-порта и не ждать переключения Exporter.
- **Суть:** слух в Reaper/Standalone, PDC без leveler не меняется. Export/glide всё ещё C++ delay.

#### PR B.10 — `chore: remove C++ copies unreferenced after every caller switched`

- **Файлы:** только `.cpp`, на которые больше нет ссылок. Оракул, `-ffp-contract=off` снимать по блоку.
- **Зависимости:** B.9 + выдержка. **Не** зависит от «порт для processBlock закончен».
- **Суть:** `FractionalDelay.cpp` / `AllpassRotator.cpp` **оставить**, пока `GlideRenderer`, `CrossfadeRenderer`, `Exporter` и `exportRotator` в `PluginProcessor.cpp` их конструируют. Не удалять `AnalysisRing.h`, `GlideRenderer`, `CrossfadeRenderer`, `src/doc/`. Переключение рендереров на C ABI delay — **поздний PR** (после продуктовой стабилизации 7.2/glide), затем уже можно дочистить B.10bis.

**Нет PR «rewrite the plugin in Rust».**

`beat_doc` на Rust — не в этом треке. Если понадобится: отдельный Track D после sidecar 7.7, иначе схема sidecar и Rust-doc разъедутся.

---

### Track C — volumetric как модуль продукта equalizer

Track B не стартует: delay остаётся C++. Нужны: gate_A, A.3, **C.0**, и **C.3pre** до C.3. Не линковать volumetric `beat_leveler_ffi`. Не смешивать split `processBlock` с первой динамикой.

#### PR C.0 — `chore(build): beat-equalizer-ffi wrapping beat-leveler-core as rlib`

- **Файлы:** `rust/` workspace (B.2 не в очереди — создавать здесь), `cmake/Rust.cmake`, option `BEAT_EQUALIZER_RUST`, `Cargo.toml` git+rev на `beat-event` и `beat-leveler-core`, один pin. Не `INTERFACE_COMPILE_DEFINITIONS BEAT_LEVELER_RUST`. Если когда-нибудь откроют Track B, B.2 только добавит members.
- **Зависимости:** A.2, A.3, A.4 (или pin commit с A.3).
- **Суть:** единственный staticlib. CI credentials. `make test` OFF без cargo.

#### PR C.1 — `feat(doc): per-event gain plan in the editor` (этап 3, начало)

- **Файлы:** `src/doc/` (gain field на событие или отдельная таблица), тесты синтетики, **без** UI кнопки «Level», без RT.
- **Зависимости:** этап 2 модель событий стабильна (после 7.1 точно; лучше после 7.4 decision model). A.3 batch API; C.0. Не копировать закон в C++.
- **Суть:** закон Hold/Release/Amount на уже найденных ударах. Инвариант 17: не модулировать защищённую атаку.

#### PR C.2 — `feat(plugin): Export dynamics...` / превью в standalone

- **Файлы:** `Exporter.cpp`, `PluginProcessor` export path, статус, GUI-smoke. Не заменяет `Export static/glide/crossfade`.
- **Зависимости:** C.1.
- **Суть:** офлайн, 0 extra PDC в хосте (это стенд).

#### PR C.3pre — `feat(plugin): split processBlock into four stages, stage 3 passthrough`

- **Файлы:** только `PluginProcessor.cpp`. Ни новых параметров, ни gain, ни Rust, если B.5 ещё нет как замены.
- **Зависимости:** нет. B.5 **не в очереди**; этот PR — единственный split callback для Track C.
- **Суть:** поведение-нейтрально. Стадия 2 остаётся C++ delay/rotator. Стадия 3 = no-op до C.3. Не смешивать с первой динамикой.

#### PR C.3 — `feat(plugin): opt-in per-stem gain apply after alignment`

- **Файлы:** `PluginProcessor.cpp` (стадия 3: `beat_align_gain_apply`), `Parameters.cpp` (`global.levelerMode`, `global.levelerStrength`/`Length`, `chNN.levelerEnabled` через `channelParamId`), линк только `beat_equalizer_ffi`. Нет `BeatAlignLookahead`. Нет `global.levelerSidechain`.
- **Зависимости:** A.3 (schedule+envelope); C.0; **C.3pre** (обязательно; B.5 не в очереди). C.1 желателен как слуховой референс. TDOA остаётся C++ `FractionalDelay`.
- **Суть:** default `off`. Пустой working set и `off` — identity, PDC = align+интерполятор. Worker по playhead публикует пересекающее окно из документа (не первые 64 Event Detect). `start_sample` — сэмплы сессии; `gain_reset` на stop/seek. Apply посэмплово внутри блока. Не `StreamingLeveler::process`, не 24 инстанса, не FFT, не +56 мс. Тест: Hold на `protectedUntil`, Release в decay, hats 20 с не теряют удары после 64-го (working set скользит), latency как у dry. Инварианты 1, 2, 3, 7, 15, 17.

#### PR C.4 — `feat(plugin): kit-bus linked gain mode`

- **Файлы:** worker, который заполняет слоты `g_bus` из observations канала `global.reference`; `global.levelerMode`.
- **Зависимости:** C.3 (стадия 3 apply уже есть).
- **Суть:** не вторая шина. Опора = `global.reference`. Worker публикует bus-плоскость (`channel = -1`) отдельно от stem-плоскостей. RT: `g_bus(t) * g_stem[ch](t)`. Нет суммы для детекции в callback. Монитор-микс не меняет export.

#### PR C.5 — `feat(plugin): Basic/Advanced UI for leveling`

- **Файлы:** `PluginEditor.cpp`, `ChannelRow.cpp`, не DSP.
- **Зависимости:** C.3; C.4 если mode уже есть.
- **Суть:** как volumetric Amount/Length; Advanced — per-channel enable. Не смешивать с DSP-PR.

Порядок C.1→C.2 перед C.3 сознательный: сначала динамика там, где уже есть события и нет PDC-цены.

---

### Что не класть в план

- Rewrite `src/plugin` на Rust.
- Порт `FilePlayer` / GUI Catch2.
- Ставить Track B (порт delay/GCC) в ближайшую очередь.
- Порт `AnalysisRing`; урезание Analyze до 1 с.
- `StreamingLeveler::process` в `processBlock`; 24 чёрных ящика.
- 56 мс integer delay / `BeatAlignLookahead` в Track C; `gain_per_channel` на блок как «закон».
- `Vec` audio-rate gain из worker (ломает `no_std` без alloc).
- `publish` первых 64 `Event` Detect как «весь документ»; один массив слотов на bus+stems.
- C.3, который сам режет `processBlock` вместе с первой динамикой.
- Второй `rust/` workspace, если C.0 или B.2 уже есть.
- Включение A/B leveler по умолчанию в этапе 1.
- Слияние `Bteq`/`Algn` с `Bvlt`/`Lvld`.
- `path = "../beat-volumetric"`; линк volumetric `beat_leveler_ffi`; два staticlib.
- Удаление `FractionalDelay.cpp`, пока его зовут Glide/Crossfade/Exporter.
- Порт `GccPhat` параллельно in-flight `feat` на том же файле.
- `no_std` для `beat_doc`.

### Рекомендуемая ближайшая очередь (человеку, не «всё сразу»)

1. Equalizer этап 2 шаг 7.2 — продуктовый канон, этот документ его не отменяет.
2. PR 0.1–0.2 — замок контракта онсетов (`contract/onset-vectors/`).
3. Volumetric A.0–A.3 — услышать Rust в DAW, default ON, удалить C++, отдать `ScheduledGain` + `envelope`.
4. Track C: C.0 → C.1 → C.2 (слуховой gate) → C.3pre → C.3 → C.4…
   PDC как у этапа 1. `g_bus` с `global.reference`.
5. Track B — **не в очереди.** Только отдельным будущим решением.

Feasible ≠ should start this sprint. `start_track_B = false`.
