#pragma once

#include "doc/Document.h"
#include "doc/EditDecisionPlan.h"

#include <juce_core/juce_core.h>

namespace beat::doc
{

// Текущая версия схемы, которую понимает этот код.
constexpr int kCurrentSidecarSchemaVersion = 1;

// Сериализация sidecar: Document <-> JSON v1+.
//
// Формат описан в docs/sidecar-v1.md и schema/sidecar-v1.schema.json.
// Сохранение атомарно: пишем во временный файл, затем rename.
// Загрузка валидирует схему и связи, не запускает Detect.
// Частота проекта берется из файла (нативная частота источников).
// Поддерживает миграции от старых версий к текущей.
class SidecarSerializer
{
public:
    // Сохраняет Document как sidecar текущей версии. Возвращает пустую строку при успехе,
    // иначе текст ошибки.
    static juce::String save(const juce::File& sidecarFile, const Document& doc);

    // Загружает sidecar любой поддерживаемой версии в Document.
    // Автоматически мигрирует старые версии к текущей.
    // Возвращает пустую строку при успехе.
    // Ошибки формата, ссылок или fingerprint не меняют doc.
    static juce::String load(const juce::File& sidecarFile, Document& doc);

    // Проверяет sidecar без изменения doc. Возвращает пустую строку, если валидно.
    static juce::String validate(const juce::File& sidecarFile);

    // Определяет версию схемы файла без полной загрузки.
    // Возвращает 0, если формат не распознан или версия неизвестна.
    static int detectSchemaVersion(const juce::File& sidecarFile);

    // Мигрирует Document из указанной версии в текущую.
    // Возвращает пустую строку при успехе.
    static juce::String migrate(Document& doc, int fromVersion);

    // Ищет исходники рядом с sidecar по fingerprint и имени.
    // Возвращает карту sourceId -> новый абсолютный путь (пусто, если не найдено).
    static juce::Array<juce::File> findSources(const juce::File& sidecarDir,
                                               const Document& doc);

    // Обновляет пути и fingerprint'ы в doc после relink. Возвращает пустую строку.
    static juce::String relink(Document& doc,
                               const juce::Array<juce::File>& newPaths);

private:
    SidecarSerializer() = delete;
};

} // namespace beat::doc