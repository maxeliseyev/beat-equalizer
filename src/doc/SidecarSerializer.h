#pragma once

#include "doc/Document.h"
#include "doc/EditDecisionPlan.h"

#include <juce_core/juce_core.h>

namespace beat::doc
{

// Сериализация sidecar v1: Document -> JSON и обратно.
//
// Формат описан в docs/sidecar-v1.md и schema/sidecar-v1.schema.json.
// Сохранение атомарно: пишем во временный файл, затем rename.
// Загрузка валидирует схему и связи, не запускает Detect.
// Частота проекта берется из файла (нативная частота источников).
class SidecarSerializer
{
public:
    // Сохраняет Document как sidecar v1. Возвращает пустую строку при успехе,
    // иначе текст ошибки.
    static juce::String save(const juce::File& sidecarFile, const Document& doc);

    // Загружает sidecar v1 в Document. Возвращает пустую строку при успехе.
    // Ошибки формата, ссылок или fingerprint не меняют doc.
    static juce::String load(const juce::File& sidecarFile, Document& doc);

    // Проверяет sidecar без изменения doc. Возвращает пустую строку, если валидно.
    static juce::String validate(const juce::File& sidecarFile);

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