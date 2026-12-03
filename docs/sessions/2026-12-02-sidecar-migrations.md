# 2026-12-02 — Sidecar schema migrations (8.4)

## Context

Sidecar v1 готов (8.1–8.3). Нужен фреймворк для миграций будущих версий схемы.

## What

Добавлена инфраструктура версионирования и миграций в `SidecarSerializer`:

- `kCurrentSidecarSchemaVersion = 1` — текущая версия, которую понимает код
- `detectSchemaVersion(File)` — определяет версию схемы без полной загрузки
- `migrate(Document&, int fromVersion)` — мигрирует документ от старой версии к текущей
- `load()` теперь: detect version → deserialize → migrate (если нужно)
- `validate()` тоже проверяет версию

Пока v1 — единственная версия, поэтому `migrate` — no-op. Когда появится v2:
1. Увеличить `kCurrentSidecarSchemaVersion`
2. Добавить `migrateV1toV2(Document&)` в `migrate()`
3. Написать тест round-trip v1 → v2 → v1

## Why

- Нельзя ломать существующие проекты пользователей при изменении схемы
- Миграция должна быть явной и тестируемой
- Загрузчик должен чётко сообщать, если версия не поддерживается

## Status

Release, Debug, unit-тесты, тест схемы прошли. Ветка `feat/sidecar-migrations`.

## Next

Ждём v2 схемы. Тогда добавим реальную миграцию.