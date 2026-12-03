#pragma once

#include <juce_core/juce_core.h>

#include <string>

namespace beat::doc
{

// SHA-256 хэш файла (hex lowercase). Возвращает пустую строку при ошибке.
std::string computeFileSHA256(const juce::File& file);

// Рекурсивно сканирует директорию и возвращает все аудиофайлы с их хэшами.
struct ScannedFile
{
    juce::File file;
    std::string sha256;
    std::int64_t sizeBytes = 0;
};

juce::Array<ScannedFile> scanAudioFiles(const juce::File& rootDir);

} // namespace beat::doc