#include "doc/FileHash.h"

#include <juce_core/juce_core.h>
#include <juce_cryptography/juce_cryptography.h>

#include <array>
#include <sstream>
#include <iomanip>

namespace beat::doc
{

std::string computeFileSHA256(const juce::File& file)
{
    if (!file.existsAsFile())
        return {};

    // JUCE SHA256 can hash a file directly
    juce::SHA256 hasher(file);
    return hasher.toHexString().toStdString();
}

juce::Array<ScannedFile> scanAudioFiles(const juce::File& rootDir)
{
    juce::Array<ScannedFile> results;
    if (!rootDir.exists() || !rootDir.isDirectory())
        return results;

    juce::Array<juce::File> files;
    rootDir.findChildFiles(files, juce::File::findFiles, true, "*");

    for (const auto& file : files)
    {
        const juce::String ext = file.getFileExtension().toLowerCase();
        if (ext != "wav" && ext != "aif" && ext != "aiff" && ext != "flac" &&
            ext != "wave" && ext != "aiffc")
            continue;

        ScannedFile sf;
        sf.file = file;
        sf.sizeBytes = file.getSize();
        sf.sha256 = computeFileSHA256(file);
        if (!sf.sha256.empty())
            results.add(sf);
    }

    return results;
}

} // namespace beat::doc