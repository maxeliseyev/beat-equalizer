# 2026-12-02 — Save/Open sidecar v1 в Standalone

## Context

Схема sidecar v1 зафиксирована в 8.1 (PR #60). Следующий шаг — Save/Open в приложении.

## What

Добавлена сериализация `Document` → sidecar v1 JSON и обратно:

- `SidecarSerializer` в `src/doc` (зависит только от `juce_core` для JSON, логика без UI).
- Кнопки **Save project...** и **Open project...** в Standalone toolbar.
- Сохранение: текущий `Document` из `DetectWorker` → файл.
- Загрузка: парсинг JSON → `Document` → поиск аудиофайлов рядом с sidecar → загрузка в `FilePlayer` → публикация результата в `DetectWorker` → UI обновляется.

Round-trip: Open → Save → Open даёт тот же Document (проверяется тестом схемы).

## Why

Sidecar v1 — это формат проекта, не кэш плагина. Сохраняем:
- источники с fingerprint (SHA-256 байтов файла),
- события с сырым TDOA и отдельными arrival/perceptual attack,
- признаки (кэш, не пересчитывается при смене детектора),
- журнал правок с sequence counter (не переиспользуются ID),
- render recipe.

Загрузка не запускает Detect — пользователь решает, когда пересчитывать.

## Status

Release, Debug, unit-тесты, тест схемы прошли. Ветка `feat/sidecar-schema`.

## Next

8.3 — Relink: рекурсивный поиск файлов по fingerprint, диалог выбора при неоднозначности, обновление путей в документе. Требует UI для диалога.