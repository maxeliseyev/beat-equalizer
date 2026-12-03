#include "PluginEditor.h"

#include "doc/SidecarSerializer.h"
#include "dsp/Constants.h"
#include "dsp/Correlation.h"

#include <algorithm>

// Настройки устройства (частота, размер буфера) живут в обёртке Standalone.
// Заголовок header-only и требует juce_audio_utils; в других форматах
// StandalonePluginHolder::getInstance() просто отдаёт nullptr.
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>

namespace
{
// Вертикальная раскладка задаётся один раз: resized() и chromeHeight() обязаны
// считать одинаково, иначе окно не сойдётся с числом строк.
constexpr int kMargin = 16;
constexpr int kTitleHeight = 28;
constexpr int kHintHeight = 22;
constexpr int kControlsHeight = 28;
constexpr int kAnalysisHeight = 28;
constexpr int kSourceHeight = 22;
constexpr int kBenchHeight = 28;
constexpr int kBenchMinWidth = 900;
constexpr int kBenchTransportHeight = OverviewStrip::kHeight;
constexpr int kScopeControlsHeight = 28;
constexpr int kTableHeaderHeight = 20;
constexpr int kGapS = 8;
constexpr int kGapM = 10;
constexpr int kGapL = 12;
} // namespace

BeatEqualizerAudioProcessorEditor::BeatEqualizerAudioProcessorEditor(BeatEqualizerAudioProcessor& p)
    : AudioProcessorEditor(&p),
      audioProcessor(p)
{
    title.setText("Beat Equalizer  " + juce::String(JucePlugin_VersionString),
                 juce::dontSendNotification);
    title.setFont(juce::FontOptions(22.0f, juce::Font::bold));
    title.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(title);

    layoutLabel.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(layoutLabel);

    latencyLabel.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(latencyLabel);

    for (auto* button : { &basicModeButton, &advancedModeButton })
    {
        button->setClickingTogglesState(false);
        button->setColour(juce::TextButton::buttonColourId, juce::Colour(0xff20242c));
        button->setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff5ec8ff));
        button->setColour(juce::TextButton::textColourOnId, juce::Colour(0xff101318));
        addAndMakeVisible(*button);
    }
    basicModeButton.onClick = [this] { setUiMode(UiMode::basic); };
    advancedModeButton.onClick = [this] { setUiMode(UiMode::advanced); };

    hint.setText("Route every mic into this insert (track channels = N). Play a few bars, "
                 "then Analyze: delays and polarity are estimated against the Reference channel.",
                 juce::dontSendNotification);
    hint.setFont(juce::FontOptions(13.0f));
    hint.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(hint);

    // Стенд с файлами — только в Standalone: в хосте материал приходит с дорожки.
    standalone = audioProcessor.wrapperType == juce::AudioProcessor::wrapperType_Standalone;

    loadButton.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser>("Load kit stems",
                                                      juce::File {},
                                                      "*.wav;*.aif;*.aiff;*.flac");
        const auto flags = juce::FileBrowserComponent::openMode
                           | juce::FileBrowserComponent::canSelectFiles
                           | juce::FileBrowserComponent::canSelectMultipleItems;

        chooser->launchAsync(flags,
                             [this](const juce::FileChooser& browser)
                             {
                                 const auto files = browser.getResults();
                                 if (files.isEmpty())
                                     return;

                                 auto& player = audioProcessor.getFilePlayer();
                                 const auto error =
                                     player.load(files, audioProcessor.getCurrentSampleRate());
                                 const auto text = error.isEmpty() ? player.getDescription()
                                                                   : error;
                                 benchLabel.setText(benchStatusForMode(text),
                                                    juce::dontSendNotification);
                                 updateBench();
                             });
    };

    playButton.onClick = [this]
    {
        // Пауза, а не стоп: позиция остаётся, повторное нажатие продолжает
        // с того же места. С начала — кнопкой отмотки.
        auto& player = audioProcessor.getFilePlayer();
        player.setPlaying(!player.isPlaying());
        updateBench();
    };

    rewindButton.onClick = [this]
    {
        audioProcessor.getFilePlayer().rewind();
        updateTransportRow();
    };

    overview.onSeek = [this](double normalised)
    {
        auto& player = audioProcessor.getFilePlayer();
        const int total = player.numSamples();
        if (total <= 0)
            return;

        player.setPosition(juce::roundToInt(normalised * static_cast<double>(total - 1)));
        updateTransportRow();
    };
    addChildComponent(overview);
    overview.setVisible(standalone);

    positionLabel.setJustificationType(juce::Justification::centredRight);
    positionLabel.setFont(juce::FontOptions(12.0f));
    addChildComponent(positionLabel);
    positionLabel.setVisible(standalone);

    deviceLabel.setJustificationType(juce::Justification::centredRight);
    deviceLabel.setFont(juce::FontOptions(12.0f));
    addChildComponent(deviceLabel);
    deviceLabel.setVisible(standalone);

    exportButton.onClick = [this]
    {
        const auto suggested = juce::File::getSpecialLocation(juce::File::userMusicDirectory)
                                   .getChildFile("aligned.wav");
        chooser = std::make_unique<juce::FileChooser>("Export static aligned WAV",
                                                      suggested,
                                                      "*.wav");
        const auto flags = juce::FileBrowserComponent::saveMode
                           | juce::FileBrowserComponent::canSelectFiles
                           | juce::FileBrowserComponent::warnAboutOverwriting;

        chooser->launchAsync(flags,
                             [this](const juce::FileChooser& browser)
                             {
                                 const auto file = browser.getResult();
                                 if (file == juce::File {})
                                     return;

                                 const auto error = audioProcessor.exportAligned(file);
                                 benchLabel.setText(error.isEmpty()
                                                        ? "Exported " + file.getFileName()
                                                        : error,
                                                    juce::dontSendNotification);
                             });
    };

    glideExportButton.onClick = [this]
    {
        const auto suggested = juce::File::getSpecialLocation(juce::File::userMusicDirectory)
                                   .getChildFile("glide.wav");
        chooser = std::make_unique<juce::FileChooser>("Export per-hit glide WAV",
                                                      suggested,
                                                      "*.wav");
        const auto flags = juce::FileBrowserComponent::saveMode
                           | juce::FileBrowserComponent::canSelectFiles
                           | juce::FileBrowserComponent::warnAboutOverwriting;

        chooser->launchAsync(flags,
                             [this](const juce::FileChooser& browser)
                             {
                                 const auto file = browser.getResult();
                                 if (file == juce::File {})
                                     return;

                                 const auto error = audioProcessor.exportGlide(file);
                                 const auto text = error.isEmpty()
                                                       ? audioProcessor.getGlideStatus()
                                                       : error;
                                 benchLabel.setText(benchStatusForMode(text),
                                                    juce::dontSendNotification);
                             });
    };

    crossfadeExportButton.onClick = [this]
    {
        const auto suggested = juce::File::getSpecialLocation(juce::File::userMusicDirectory)
                                   .getChildFile("crossfade.wav");
        chooser = std::make_unique<juce::FileChooser>("Export per-hit crossfade WAV",
                                                      suggested,
                                                      "*.wav");
        const auto flags = juce::FileBrowserComponent::saveMode
                           | juce::FileBrowserComponent::canSelectFiles
                           | juce::FileBrowserComponent::warnAboutOverwriting;
        chooser->launchAsync(flags,
                             [this](const juce::FileChooser& browser)
                             {
                                 const auto file = browser.getResult();
                                 if (file != juce::File {})
                                 {
                                     audioProcessor.exportCrossfade(file);
                                     updateBench();
                                 }
                             });
    };

    saveProjectButton.onClick = [this]
    {
        const auto suggested = juce::File::getSpecialLocation(juce::File::userMusicDirectory)
                                   .getChildFile("project.beat-equalizer.json");
        chooser = std::make_unique<juce::FileChooser>("Save Beat Equalizer project",
                                                      suggested,
                                                      "*.beat-equalizer.json");
        const auto flags = juce::FileBrowserComponent::saveMode
                           | juce::FileBrowserComponent::canSelectFiles
                           | juce::FileBrowserComponent::warnAboutOverwriting;

        chooser->launchAsync(flags,
                             [this](const juce::FileChooser& browser)
                             {
                                 const auto file = browser.getResult();
                                 if (file == juce::File {})
                                     return;

                                 auto& doc = audioProcessor.getDetectWorker().result().document;
                                 const auto error = beat::doc::SidecarSerializer::save(file, doc);
                                 benchLabel.setText(error.isEmpty()
                                                        ? "Project saved: " + file.getFileName()
                                                        : "Save failed: " + error,
                                                    juce::dontSendNotification);
                             });
    };

    openProjectButton.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser>("Open Beat Equalizer project",
                                                      juce::File {},
                                                      "*.beat-equalizer.json");
        const auto flags = juce::FileBrowserComponent::openMode
                           | juce::FileBrowserComponent::canSelectFiles;

        chooser->launchAsync(flags,
                             [this](const juce::FileChooser& browser)
                             {
                                 const auto file = browser.getResult();
                                 if (file == juce::File {})
                                     return;

                                 beat::doc::Document doc;
                                 const auto error = beat::doc::SidecarSerializer::load(file, doc);
                                 if (!error.isEmpty())
                                 {
                                     benchLabel.setText("Open failed: " + error,
                                                        juce::dontSendNotification);
                                     return;
                                 }

                                 // Apply the loaded document to the processor
                                 const auto applyError = audioProcessor.applyLoadedDocument(doc, file.getParentDirectory());
                                 if (!applyError.isEmpty())
                                 {
                                     benchLabel.setText("Open failed: " + applyError,
                                                        juce::dontSendNotification);
                                     return;
                                 }
                                 updateBench();
                                 benchLabel.setText("Project loaded: " + file.getFileName(),
                                                    juce::dontSendNotification);
                             });
    };

    audioButton.onClick = []
    {
        if (auto* holder = juce::StandalonePluginHolder::getInstance())
            holder->showAudioSettingsDialog();
    };

    detectButton.onClick = [this] { audioProcessor.requestDetect(); };

    relinkProjectButton.onClick = [this]
    {
        if (!standalone)
            return;
        relinkProject();
    };

    for (auto* button : { &loadButton, &rewindButton, &playButton, &detectButton,
                          &exportButton, &glideExportButton, &crossfadeExportButton,
                          &saveProjectButton, &openProjectButton, &relinkProjectButton,
                          &audioButton })
    {
        addChildComponent(*button);
        button->setVisible(standalone);
    }

    detectStatus.setJustificationType(juce::Justification::centredRight);
    detectStatus.setFont(juce::FontOptions(13.0f));
    detectStatus.setColour(juce::Label::textColourId, juce::Colour(0xffc5cad3));
    addChildComponent(detectStatus);
    detectStatus.setVisible(standalone);

    sourceStatus.setJustificationType(juce::Justification::centredLeft);
    sourceStatus.setFont(juce::FontOptions(13.0f));
    sourceStatus.setColour(juce::Label::textColourId, juce::Colour(0xffc5cad3));
    sourceStatus.setText("Source: -", juce::dontSendNotification);
    addChildComponent(sourceStatus);
    sourceStatus.setVisible(standalone);

    editDecisionStatus.setJustificationType(juce::Justification::centredLeft);
    editDecisionStatus.setFont(juce::FontOptions(13.0f));
    editDecisionStatus.setColour(juce::Label::textColourId, juce::Colour(0xffc5cad3));
    addChildComponent(editDecisionStatus);

    addChildComponent(sourceDiagnostics);
    sourceDiagnostics.setVisible(standalone);

    glideStrengthLabel.setText("Glide", juce::dontSendNotification);
    glideStrengthLabel.setFont(juce::FontOptions(13.0f));
    addChildComponent(glideStrengthLabel);
    glideStrengthLabel.setVisible(standalone);

    glideStrengthSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    glideStrengthSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 58, 22);
    glideStrengthSlider.onValueChange = [this]
    {
        if (standalone && audioProcessor.canExportGlide()
            && !glideStrengthSlider.isMouseButtonDown())
            audioProcessor.refreshGlidePreview();
    };
    glideStrengthSlider.onDragEnd = [this]
    {
        if (standalone && audioProcessor.canExportGlide())
            audioProcessor.refreshGlidePreview();
    };
    addChildComponent(glideStrengthSlider);
    glideStrengthSlider.setVisible(standalone);

    benchLabel.setJustificationType(juce::Justification::centredLeft);
    benchLabel.setFont(juce::FontOptions(13.0f));
    benchLabel.setText("No files loaded", juce::dontSendNotification);
    addChildComponent(benchLabel);
    benchLabel.setVisible(standalone);

    crossfadeStatus.setJustificationType(juce::Justification::centredLeft);
    crossfadeStatus.setFont(juce::FontOptions(13.0f));
    addChildComponent(crossfadeStatus);
    crossfadeStatus.setVisible(standalone);

    analyzeButton.onClick = [this] { audioProcessor.requestAnalyze(); };
    addAndMakeVisible(analyzeButton);
    addAndMakeVisible(freezeButton);

    analysisStatus.setJustificationType(juce::Justification::centredLeft);
    analysisStatus.setFont(juce::FontOptions(13.0f));
    addAndMakeVisible(analysisStatus);

    coherenceLabel.setJustificationType(juce::Justification::centredRight);
    coherenceLabel.setFont(juce::FontOptions(13.0f, juce::Font::bold));
    addAndMakeVisible(coherenceLabel);

    addAndMakeVisible(abButton);
    addAndMakeVisible(monoSumButton);

    referenceLabel.setText("Reference", juce::dontSendNotification);
    addAndMakeVisible(referenceLabel);
    for (int i = 1; i <= beat::kMaxChannels; ++i)
        referenceBox.addItem("Ch " + juce::String(i), i);
    addAndMakeVisible(referenceBox);

    distanceLabel.setText("Max distance (m)", juce::dontSendNotification);
    addAndMakeVisible(distanceLabel);
    distanceSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    distanceSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 64, 22);
    addAndMakeVisible(distanceSlider);

    const auto headerColour = juce::Colour(0xff8b919c);
    auto setupHeader = [headerColour](juce::Label& label, const juce::String& text)
    {
        label.setText(text, juce::dontSendNotification);
        label.setColour(juce::Label::textColourId, headerColour);
        label.setFont(juce::FontOptions(12.0f, juce::Font::bold));
    };
    setupHeader(headerOn, "On");
    setupHeader(headerSolo, "S");
    setupHeader(headerMute, "M");
    setupHeader(headerName, "Ch / file");
    setupHeader(headerRole, "Role");
    setupHeader(headerLevel, "Level");
    setupHeader(headerPan, "Pan");
    setupHeader(headerDelay, "Delay ms");
    setupHeader(headerRotator, "Rot");
    setupHeader(headerPolarity, "Pol");
    setupHeader(headerCorr, "Corr");
    setupHeader(headerPhase, "Phase");
    setupHeader(headerPerHit, "d/hit ms");
    headerCorr.setJustificationType(juce::Justification::centredRight);
    headerPhase.setJustificationType(juce::Justification::centredRight);
    headerPerHit.setJustificationType(juce::Justification::centredRight);

    // Подписи узких колонок стоят над своими полями, а не левее их.
    for (auto* header : { &headerOn, &headerSolo, &headerMute, &headerRole, &headerLevel,
                          &headerPan, &headerDelay, &headerRotator, &headerPolarity })
        header->setJustificationType(juce::Justification::centred);
    for (auto* header : { &headerOn, &headerSolo, &headerMute, &headerName, &headerRole,
                          &headerDelay, &headerRotator, &headerPolarity, &headerCorr,
                          &headerPhase, &headerPerHit })
        addAndMakeVisible(*header);

    // Level и Pan прячутся вместе со своими колонками: без материала стенда
    // монитор-микса нет, а в хосте его нет вовсе.
    addChildComponent(headerLevel);
    addChildComponent(headerPan);

    addAndMakeVisible(correlometer);

    scopeHeader.setText("Output  -  one trace per channel, shared time",
                        juce::dontSendNotification);
    scopeHeader.setFont(juce::FontOptions(12.0f, juce::Font::bold));
    addAndMakeVisible(scopeHeader);

    tempoLabel.setText("Tempo", juce::dontSendNotification);
    addAndMakeVisible(tempoLabel);
    tempoBox.addItem("Host", 1);
    tempoBox.addItem("Manual", 2);
    addAndMakeVisible(tempoBox);

    tempoSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    tempoSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 76, 22);
    addAndMakeVisible(tempoSlider);

    gridLabel.setText("Grid", juce::dontSendNotification);
    addAndMakeVisible(gridLabel);
    for (const auto* name : { "Off", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" })
        gridBox.addItem(name, gridBox.getNumItems() + 1);
    addAndMakeVisible(gridBox);

    timeLabel.setText("Time", juce::dontSendNotification);
    addAndMakeVisible(timeLabel);
    timeSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    timeSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 72, 22);
    timeSlider.setTextValueSuffix(" ms");
    timeSlider.setNumDecimalPlacesToDisplay(1);
    addAndMakeVisible(timeSlider);

    scopeTimeLeft.setText("0 ms", juce::dontSendNotification);
    scopeTimeLeft.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(scopeTimeLeft);
    scopeTimeRight.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(scopeTimeRight);

    scopeScratch.resize(static_cast<size_t>(audioProcessor.getScope().length()));

    auto& state = audioProcessor.getParameters();
    for (int i = 0; i < beat::kMaxChannels; ++i)
    {
        enabledParams[static_cast<size_t>(i)] =
            state.getRawParameterValue(beat::channelParamId(i, "enabled"));
        delayParams[static_cast<size_t>(i)] =
            state.getRawParameterValue(beat::channelParamId(i, "delayMs"));
        polarityParams[static_cast<size_t>(i)] =
            state.getRawParameterValue(beat::channelParamId(i, "polarity"));
        roleParams[static_cast<size_t>(i)] =
            state.getRawParameterValue(beat::channelParamId(i, "role"));
        muteParams[static_cast<size_t>(i)] =
            state.getRawParameterValue(beat::channelParamId(i, "mute"));
        soloParams[static_cast<size_t>(i)] =
            state.getRawParameterValue(beat::channelParamId(i, "solo"));
    }
    bypassParam = state.getRawParameterValue("global.abBypass");

    rows.reserve(static_cast<size_t>(beat::kMaxChannels));
    for (int i = 0; i < beat::kMaxChannels; ++i)
    {
        auto row = std::make_unique<ChannelRow>(state, i);
        tableList.addAndMakeVisible(*row);
        rows.push_back(std::move(row));
    }

    // Полоса прокрутки — только страховка на случай, когда окно руками сжали
    // ниже своей высоты: по умолчанию все строки помещаются целиком.
    tableViewport.setViewedComponent(&tableList, false);
    tableViewport.setScrollBarsShown(true, false);
    addAndMakeVisible(tableViewport);

    abAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        state, "global.abBypass", abButton);
    freezeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        state, "global.freeze", freezeButton);
    monoSumAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        state, "global.monoSum", monoSumButton);
    referenceAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        state, "global.reference", referenceBox);
    distanceAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        state, "global.maxDistanceM", distanceSlider);
    timeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        state, "global.scopeTimeMs", timeSlider);
    tempoSourceAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        state, "global.tempoSource", tempoBox);
    tempoAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        state, "global.tempoBpm", tempoSlider);
    gridAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        state, "global.gridDivision", gridBox);
    glideStrengthAttachment =
        std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            state,
            "global.glideStrength",
            glideStrengthSlider);
    scopeTimeParam = state.getRawParameterValue("global.scopeTimeMs");
    uiModeParam = state.getRawParameterValue("global.uiMode");

    audioProcessor.addChangeListener(this);
    updateUiModeVisibility();
    updateLayoutInfo();
    updateRowVisibility();
    updateAnalysisStatus();
    updateBench();

    // Окно растёт вниз линейно: одна строка = канал плюс его осциллограмма.
    // Ширина не зависит от числа каналов, поэтому вбок оно не разъезжается.
    const int minWidth = minimumWidth();
    lastActiveChannels = juce::jmax(1, activeChannelCount());
    setResizable(true, true);
    setResizeLimits(minWidth,
                    chromeHeight() + ChannelRow::kHeight,
                    2400,
                    chromeHeight() + beat::kMaxChannels * ChannelRow::kHeight);
    setSize(juce::jmax(minWidth, 1180), chromeHeight() + lastActiveChannels * ChannelRow::kHeight);
    startTimerHz(25);
}

struct RelinkMatchInfo
{
    size_t sourceIndex = 0;
    juce::File originalPath;
    juce::File foundPath;
    juce::Array<juce::File> candidates;
    bool ambiguous = false;
    bool missing = false;
};

void BeatEqualizerAudioProcessorEditor::relinkProject()
{
    auto& detectWorker = audioProcessor.getDetectWorker();
    // Get non-const document reference for relink
    auto& doc = const_cast<beat::doc::Document&>(detectWorker.result().document);
    
    if (doc.sources().empty())
    {
        benchLabel.setText("No project loaded to relink", juce::dontSendNotification);
        return;
    }

    // Need a sidecar file to know the project directory
    // For now, prompt user to select the sidecar file
    auto* fc = new juce::FileChooser("Select project file to relink",
                                     juce::File{},
                                     "*.beat-equalizer.json");
    fc->launchAsync(juce::FileBrowserComponent::openMode
                    | juce::FileBrowserComponent::canSelectFiles,
                    [this, fc, &doc](const juce::FileChooser& browser)
                    {
                        const auto sidecarFile = browser.getResult();
                        delete fc;
                        if (sidecarFile == juce::File{})
                            return;

                        const auto sidecarDir = sidecarFile.getParentDirectory();
                        auto found = beat::doc::SidecarSerializer::findSources(sidecarDir, doc);

                        // Check for ambiguous or missing matches
                        std::vector<RelinkMatchInfo> matches;
                        bool hasIssues = false;

                        for (size_t i = 0; i < doc.sources().size(); ++i)
                        {
                            RelinkMatchInfo mi;
                            mi.sourceIndex = i;
                            mi.originalPath = sidecarDir.getChildFile(doc.sources()[i].path);
                            mi.foundPath = found[i];

                            if (!mi.foundPath.existsAsFile())
                            {
                                // Try to find candidates by name
                                const auto& src = doc.sources()[i];
                                juce::Array<juce::File> allFiles;
                                sidecarDir.findChildFiles(allFiles, juce::File::findFiles, true, "*");
                                for (const auto& f : allFiles)
                                {
                                    if (f.getFileName() == juce::String(src.name))
                                        mi.candidates.add(f);
                                }
                                if (mi.candidates.size() > 1)
                                {
                                    mi.ambiguous = true;
                                    hasIssues = true;
                                }
                                else if (mi.candidates.size() == 1)
                                {
                                    mi.foundPath = mi.candidates[0];
                                }
                                else
                                {
                                    mi.missing = true;
                                    hasIssues = true;
                                }
                            }
                            matches.push_back(mi);
                        }

                        if (!hasIssues)
                        {
                            // All matched uniquely, apply relink
                            juce::Array<juce::File> newPaths;
                            for (const auto& mi : matches)
                                newPaths.add(mi.foundPath);

                            const auto error = beat::doc::SidecarSerializer::relink(doc, newPaths);
                            if (error.isEmpty())
                            {
                                // Re-save the sidecar with updated paths
                                const auto saveError = beat::doc::SidecarSerializer::save(sidecarFile, doc);
                                if (saveError.isEmpty())
                                {
                                    benchLabel.setText("Relinked " + juce::String(matches.size()) + " sources", juce::dontSendNotification);
                                }
                                else
                                {
                                    benchLabel.setText("Relink saved but project save failed: " + saveError, juce::dontSendNotification);
                                }
                            }
                            else
                            {
                                benchLabel.setText("Relink failed: " + error, juce::dontSendNotification);
                            }
                            return;
                        }

                        // Show dialog for ambiguous/missing files
                        showRelinkDialog(sidecarFile, doc, matches);
                    });
}

void BeatEqualizerAudioProcessorEditor::showRelinkDialog(
    const juce::File& sidecarFile,
    beat::doc::Document& doc,
    const std::vector<RelinkMatchInfo>& matches)
{
    juce::String message = "Some files could not be matched automatically:\n\n";
    for (const auto& mi : matches)
    {
        if (mi.ambiguous)
            message += "• " + juce::String(doc.sources()[mi.sourceIndex].name) + ": multiple matches found\n";
        else if (mi.missing)
            message += "• " + juce::String(doc.sources()[mi.sourceIndex].name) + ": no match found\n";
    }
    message += "\nOpen file browser to select manually?";

    const bool ok = juce::NativeMessageBox::showOkCancelBox(juce::AlertWindow::WarningIcon,
                                                              "Relink Project",
                                                              message,
                                                              nullptr,
                                                              nullptr);
    if (!ok)
        return;

    // Handle one ambiguous/missing source at a time
    relinkNextSource(sidecarFile, doc, matches, 0, {});
}

void BeatEqualizerAudioProcessorEditor::relinkNextSource(
    const juce::File& sidecarFile,
    beat::doc::Document& doc,
    const std::vector<RelinkMatchInfo>& matches,
    size_t index,
    juce::Array<juce::File> currentPaths)
{
    if (index >= matches.size())
    {
        // All done, apply relink
        const auto error = beat::doc::SidecarSerializer::relink(doc, currentPaths);
        if (error.isEmpty())
        {
            const auto saveError = beat::doc::SidecarSerializer::save(sidecarFile, doc);
            if (saveError.isEmpty())
                benchLabel.setText("Relinked " + juce::String(doc.sources().size()) + " sources", juce::dontSendNotification);
            else
                benchLabel.setText("Relink saved but project save failed: " + saveError, juce::dontSendNotification);
        }
        else
        {
            benchLabel.setText("Relink failed: " + error, juce::dontSendNotification);
        }
        return;
    }

    const auto& mi = matches[index];
    const size_t sourceIdx = mi.sourceIndex;
    const juce::File originalDir = mi.originalPath.getParentDirectory();
    const juce::File fallbackPath = mi.foundPath;
    const juce::String sourceName = doc.sources()[sourceIdx].name;
    
    if (!mi.ambiguous && !mi.missing)
    {
        // This source is already matched, continue to next
        currentPaths.add(mi.foundPath);
        relinkNextSource(sidecarFile, doc, matches, index + 1, currentPaths);
        return;
    }

    // Open file chooser for this source
    auto* fc = new juce::FileChooser("Select file for " + sourceName,
                                     originalDir,
                                     "*.wav;*.aif;*.aiff;*.flac");
    fc->launchAsync(juce::FileBrowserComponent::openMode
                    | juce::FileBrowserComponent::canSelectFiles,
                    [this, fc, &doc, &matches, sidecarFile, index, currentPaths, fallbackPath](const juce::FileChooser& browser) mutable
                    {
                        const auto selected = browser.getResult();
                        delete fc;
                        if (selected != juce::File{})
                            currentPaths.add(selected);
                        else
                            currentPaths.add(fallbackPath);
                        
                        relinkNextSource(sidecarFile, doc, matches, index + 1, currentPaths);
                    });
}

BeatEqualizerAudioProcessorEditor::~BeatEqualizerAudioProcessorEditor()
{
    stopTimer();
    audioProcessor.removeChangeListener(this);
}

void BeatEqualizerAudioProcessorEditor::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff16181d));
    title.setColour(juce::Label::textColourId, juce::Colours::white);
    layoutLabel.setColour(juce::Label::textColourId, juce::Colour(0xffc5cad3));
    latencyLabel.setColour(juce::Label::textColourId, juce::Colour(0xffe8c547));
    hint.setColour(juce::Label::textColourId, juce::Colour(0xff8b919c));
    basicModeButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffc5cad3));
    advancedModeButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffc5cad3));
    monoSumButton.setColour(juce::ToggleButton::textColourId, juce::Colours::white);
    analysisStatus.setColour(juce::Label::textColourId, juce::Colour(0xffc5cad3));
    benchLabel.setColour(juce::Label::textColourId, juce::Colour(0xff8b919c));
    positionLabel.setColour(juce::Label::textColourId, juce::Colour(0xffc5cad3));
    deviceLabel.setColour(juce::Label::textColourId, juce::Colour(0xff8b919c));
    sourceStatus.setColour(juce::Label::textColourId, juce::Colour(0xffc5cad3));
    glideStrengthLabel.setColour(juce::Label::textColourId, juce::Colours::white);
    coherenceLabel.setColour(juce::Label::textColourId, juce::Colour(0xff7ddc9a));
    referenceLabel.setColour(juce::Label::textColourId, juce::Colours::white);
    distanceLabel.setColour(juce::Label::textColourId, juce::Colours::white);
    scopeHeader.setColour(juce::Label::textColourId, juce::Colour(0xffc5cad3));
    tempoLabel.setColour(juce::Label::textColourId, juce::Colours::white);
    gridLabel.setColour(juce::Label::textColourId, juce::Colours::white);
    timeLabel.setColour(juce::Label::textColourId, juce::Colours::white);
    scopeTimeLeft.setColour(juce::Label::textColourId, juce::Colour(0xff8b919c));
    scopeTimeRight.setColour(juce::Label::textColourId, juce::Colour(0xff8b919c));
}

int BeatEqualizerAudioProcessorEditor::chromeHeight() const
{
    const bool advanced = isAdvancedMode();
    int height = 2 * kMargin + kTitleHeight + kGapM + kControlsHeight + kGapS
                 + kAnalysisHeight;

    if (advanced)
        height += kGapS + kHintHeight;

    if (standalone)
    {
        if (advanced)
            height += 2 * (kGapS + kSourceHeight) + kGapS + sourceDiagnosticsHeight();

        height += 2 * (kGapS + kBenchHeight) + kGapS + kBenchTransportHeight;
    }

    height += kGapL;
    if (advanced)
        height += Correlometer::kHeight + kGapL + kScopeControlsHeight + kGapS;

    return height + kTableHeaderHeight;
}

void BeatEqualizerAudioProcessorEditor::resized()
{
    const bool advanced = isAdvancedMode();
    auto area = getLocalBounds().reduced(kMargin);

    auto titleRow = area.removeFromTop(kTitleHeight);
    title.setBounds(titleRow.removeFromLeft(320));
    auto mode = titleRow.removeFromRight(164);
    basicModeButton.setBounds(mode.removeFromLeft(78));
    mode.removeFromLeft(8);
    advancedModeButton.setBounds(mode);
    latencyLabel.setBounds(titleRow.removeFromRight(220));
    layoutLabel.setBounds(titleRow);

    if (advanced)
    {
        area.removeFromTop(kGapS);
        hint.setBounds(area.removeFromTop(kHintHeight));
    }
    area.removeFromTop(kGapM);

    auto controls = area.removeFromTop(kControlsHeight);
    abButton.setBounds(controls.removeFromLeft(100));
    monoSumButton.setBounds(controls.removeFromLeft(110));
    controls.removeFromLeft(12);
    referenceLabel.setBounds(controls.removeFromLeft(76));
    referenceBox.setBounds(controls.removeFromLeft(90));
    controls.removeFromLeft(12);
    if (advanced)
    {
        distanceLabel.setBounds(controls.removeFromLeft(120));
        distanceSlider.setBounds(controls);
    }

    area.removeFromTop(kGapS);
    auto analysisRow = area.removeFromTop(kAnalysisHeight);
    analyzeButton.setBounds(analysisRow.removeFromLeft(120));
    analysisRow.removeFromLeft(12);
    if (advanced)
    {
        freezeButton.setBounds(analysisRow.removeFromLeft(90));
        analysisRow.removeFromLeft(12);
        if (standalone)
        {
            glideStrengthLabel.setBounds(analysisRow.removeFromLeft(42));
            glideStrengthSlider.setBounds(analysisRow.removeFromLeft(150));
            analysisRow.removeFromLeft(12);
        }
    }
    if (advanced)
        coherenceLabel.setBounds(analysisRow.removeFromRight(240));
    if (standalone && advanced)
        detectStatus.setBounds(analysisRow.removeFromRight(300));
    analysisStatus.setBounds(analysisRow);

    if (standalone)
    {
        if (advanced)
        {
            area.removeFromTop(kGapS);
            sourceStatus.setBounds(area.removeFromTop(kSourceHeight));
            area.removeFromTop(kGapS);
            sourceDiagnostics.setBounds(area.removeFromTop(sourceDiagnosticsHeight()));
            area.removeFromTop(kGapS);
            editDecisionStatus.setBounds(area.removeFromTop(kSourceHeight));
        }

        area.removeFromTop(kGapS);
        auto bench = area.removeFromTop(kBenchHeight);
        loadButton.setBounds(bench.removeFromLeft(130));
        bench.removeFromLeft(8);
        rewindButton.setBounds(bench.removeFromLeft(44));
        bench.removeFromLeft(4);
        playButton.setBounds(bench.removeFromLeft(80));
        bench.removeFromLeft(8);
        detectButton.setBounds(bench.removeFromLeft(80));
        bench.removeFromLeft(8);
        audioButton.setBounds(bench.removeFromLeft(100));
        bench.removeFromLeft(12);
        deviceLabel.setBounds(bench.removeFromRight(190));
        benchLabel.setBounds(bench);

        area.removeFromTop(kGapS);
        auto exports = area.removeFromTop(kBenchHeight);
        exportButton.setBounds(exports.removeFromLeft(140));
        exports.removeFromLeft(kGapS);
        glideExportButton.setBounds(exports.removeFromLeft(140));
        exports.removeFromLeft(kGapS);
        crossfadeExportButton.setBounds(exports.removeFromLeft(156));
        exports.removeFromLeft(kGapL);
        crossfadeStatus.setBounds(exports);

        area.removeFromTop(kGapS);
        auto transport = area.removeFromTop(kBenchTransportHeight);
        positionLabel.setBounds(transport.removeFromRight(190));
        transport.removeFromRight(12);
        overview.setBounds(transport);
    }

    area.removeFromTop(kGapL);
    if (advanced)
    {
        correlometer.setBounds(area.removeFromTop(Correlometer::kHeight));
        area.removeFromTop(kGapL);

        auto scopeControls = area.removeFromTop(kScopeControlsHeight);
        scopeHeader.setBounds(scopeControls.removeFromLeft(300));
        tempoLabel.setBounds(scopeControls.removeFromLeft(52));
        tempoBox.setBounds(scopeControls.removeFromLeft(84));
        scopeControls.removeFromLeft(6);
        tempoSlider.setBounds(scopeControls.removeFromLeft(180));
        scopeControls.removeFromLeft(10);
        gridLabel.setBounds(scopeControls.removeFromLeft(36));
        gridBox.setBounds(scopeControls.removeFromLeft(84));
        scopeControls.removeFromLeft(10);
        timeLabel.setBounds(scopeControls.removeFromLeft(40));
        timeSlider.setBounds(scopeControls);
        area.removeFromTop(kGapS);
    }

    const int active = juce::jmax(1, activeChannelCount());
    const auto headerColumns = ChannelColumns::from(area.removeFromTop(kTableHeaderHeight),
                                                    monitorColumns,
                                                    currentChannelTableMode());
    headerOn.setBounds(headerColumns.enable);
    headerSolo.setBounds(headerColumns.solo);
    headerMute.setBounds(headerColumns.mute);
    headerName.setBounds(headerColumns.name);
    headerRole.setBounds(headerColumns.role);
    headerLevel.setBounds(headerColumns.level);
    headerPan.setBounds(headerColumns.pan);
    headerDelay.setBounds(headerColumns.delay);
    headerRotator.setBounds(headerColumns.rotator);
    headerPolarity.setBounds(headerColumns.polarity);
    headerCorr.setBounds(headerColumns.corr);
    headerPhase.setBounds(headerColumns.phase);
    headerPerHit.setBounds(headerColumns.perHit);

    // Шкала времени стоит над колонкой осциллограмм, а не под всей таблицей:
    // так подписи остаются напротив того, что они размечают.
    auto axis = headerColumns.scope;
    scopeTimeLeft.setBounds(axis.removeFromLeft(90));
    scopeTimeRight.setBounds(axis.removeFromRight(90));

    tableViewport.setBounds(area);
    tableList.setSize(tableViewport.getMaximumVisibleWidth(), active * ChannelRow::kHeight);

    int y = 0;
    for (int i = 0; i < active && i < (int) rows.size(); ++i)
    {
        rows[static_cast<size_t>(i)]->setBounds(0, y, tableList.getWidth(), ChannelRow::kHeight);
        y += ChannelRow::kHeight;
    }
}

void BeatEqualizerAudioProcessorEditor::changeListenerCallback(juce::ChangeBroadcaster*)
{
    updateUiModeVisibility();
    updateLayoutInfo();
    updateRowVisibility();
    updateAnalysisStatus();
    syncChannelCount();
    resized();
}

void BeatEqualizerAudioProcessorEditor::timerCallback()
{
    updateUiModeControls();
    updateLayoutInfo();
    updateAnalysisStatus();
    updateBench();
    updateTransportRow();
    updateTransportInfo();
    updateWaveforms();
    updateDetection();
}

void BeatEqualizerAudioProcessorEditor::updateDetection()
{
    if (!standalone)
        return;

    auto& player = audioProcessor.getFilePlayer();
    detectButton.setEnabled(player.hasMaterial() && !audioProcessor.isDetectBusy());
    detectStatus.setText(audioProcessor.getDetectStatus(), juce::dontSendNotification);

    const auto& detection = audioProcessor.getDetection();
    const double rate = detection.sampleRate;

    // Материал сменили после Detect: числа относятся к другому клипу.
    const bool fresh = detection.valid && detection.generation == player.getGeneration();
    sourceStatus.setText(fresh ? audioProcessor.getSourceDiagnosticStatus() : "Source: -",
                         juce::dontSendNotification);
    editDecisionStatus.setText(fresh && !audioProcessor.isDetectBusy()
                                   ? audioProcessor.getEditDecisionStatus()
                                   : "Transitions: -",
                               juce::dontSendNotification);
    updateSourceDiagnostics();
    const auto& source = audioProcessor.getSourceDiagnostic();

    for (int ch = 0; ch < static_cast<int>(rows.size()); ++ch)
    {
        auto& row = *rows[static_cast<size_t>(ch)];

        if (!fresh || rate <= 0.0)
        {
            row.setPerHitDelay(0.0, 0.0, 0);
            row.getScope().setMarkers(nullptr, 0);
            continue;
        }

        if (source.valid && ch < beat::kMaxChannels)
        {
            const auto& sourceRow = source.channels[static_cast<size_t>(ch)];
            row.setPerHitDelay(1000.0 * sourceRow.rawMedianSamples / rate,
                               1000.0 * sourceRow.rawSpreadSamples / rate,
                               sourceRow.observations);
        }
        else
        {
            const auto spread = audioProcessor.getDelaySpread(ch);
            row.setPerHitDelay(1000.0 * spread.medianSamples / rate,
                               1000.0 * spread.spreadSamples / rate,
                               spread.observations);
        }

        // Окно строки кончается на позиции воспроизведения и сдвинуто назад на
        // задержку канала — ровно так же, как читается сама волна. Маркер
        // поэтому кладётся по приходу удара именно в этом канале.
        const int points = getScopeDisplayPoints();
        const int span = getScopeWindowSamples();
        if (points <= 1 || span <= 1)
            continue;

        const int shift = displayShift[static_cast<size_t>(ch)];
        const long long begin = static_cast<long long>(player.displayOrigin(span)) - span - shift;

        std::array<ScopeMarker, ScopeStrip::kMaxMarkers> markers {};
        int count = 0;

        for (const auto& event : detection.document.events())
        {
            if (count >= ScopeStrip::kMaxMarkers)
                break;

            const auto& observation = event.channels[static_cast<size_t>(ch)];
            if (!observation.present)
                continue;

            const double position = (observation.arrivalSamples - static_cast<double>(begin))
                                    / static_cast<double>(span);
            if (position < 0.0 || position > 1.0)
                continue;

            auto& marker = markers[static_cast<size_t>(count++)];
            marker.position = static_cast<float>(position);
            marker.owned = event.referenceChannel == ch;
            marker.confidence = observation.confidence;
        }

        row.getScope().setMarkers(markers.data(), count);
    }

    // Полоса обзора: удары на всей партии, чтобы было видно, какой кусок
    // посчитан.
    const int total = player.numSamples();
    if (!fresh || total <= 0)
    {
        overview.setMarkers(nullptr, 0);
        return;
    }

    std::vector<float> positions;
    positions.reserve(detection.document.events().size());
    for (const auto& event : detection.document.events())
        positions.push_back(static_cast<float>(event.timeSamples / static_cast<double>(total)));

    overview.setMarkers(positions.data(), static_cast<int>(positions.size()));
}

void BeatEqualizerAudioProcessorEditor::updateBench()
{
    if (!standalone)
        return;

    auto& player = audioProcessor.getFilePlayer();
    const bool loaded = player.hasMaterial();

    playButton.setEnabled(loaded);
    rewindButton.setEnabled(loaded);
    exportButton.setEnabled(loaded);
    glideExportButton.setEnabled(audioProcessor.canExportGlide());
    crossfadeExportButton.setEnabled(audioProcessor.canExportCrossfade());
    crossfadeStatus.setText(audioProcessor.getCrossfadeStatus(), juce::dontSendNotification);
    overview.setEnabled(loaded);
    playButton.setButtonText(player.isPlaying() ? "Pause" : "Play");

    // Строку перерисовываем только на смене состояния: иначе таймер затрёт
    // сообщение об экспорте через сорок миллисекунд.
    if (loaded != benchLoaded)
    {
        benchLoaded = loaded;
        benchLabel.setText(benchStatusForMode(loaded ? player.getDescription() : "No files loaded"),
                           juce::dontSendNotification);
        lastGlideStatus = audioProcessor.getGlideStatus();
        updateChannelNames();
        setMonitorColumns(loaded);

        // Полоса обзора и время не ждут следующего тика таймера: после Load
        // они должны показывать материал сразу.
        updateTransportRow();
    }

    if (loaded)
    {
        const auto status = audioProcessor.getGlideStatus();
        if (status.isNotEmpty() && status != lastGlideStatus)
        {
            lastGlideStatus = status;
            benchLabel.setText(benchStatusForMode(status), juce::dontSendNotification);
        }
    }

    syncChannelCount();
}

void BeatEqualizerAudioProcessorEditor::updateTransportRow()
{
    if (!standalone)
        return;

    auto& player = audioProcessor.getFilePlayer();
    const double rate = audioProcessor.getCurrentSampleRate();
    const int total = player.numSamples();

    const auto format = [](double seconds)
    {
        const int whole = static_cast<int>(seconds);
        return juce::String(whole / 60) + ":"
               + juce::String(whole % 60).paddedLeft('0', 2) + "."
               + juce::String(juce::jlimit(0, 9, static_cast<int>((seconds - whole) * 10.0)));
    };

    if (total <= 0 || rate <= 0.0)
    {
        positionLabel.setText("-", juce::dontSendNotification);
        overview.setOverview(nullptr, 0);
        overview.setTotalSeconds(0.0);
        overview.setPlayhead(0.0);
        overview.setWindow(0.0, 0.0);
    }
    else
    {
        const double position = player.getPosition() / rate;
        const double length = total / rate;

        // Сколько прошло, сколько всего и сколько осталось: по одной строке
        // видно и место в партии, и её длину.
        positionLabel.setText(format(position) + " / " + format(length) + "   -"
                                  + format(juce::jmax(0.0, length - position)),
                              juce::dontSendNotification);

        if (overviewGeneration != player.getGeneration())
        {
            overviewGeneration = player.getGeneration();
            std::vector<float> peaks(FilePlayer::kOverviewBins, 0.0f);
            overview.setOverview(peaks.data(), player.readOverview(peaks.data(), (int) peaks.size()));
        }

        overview.setTotalSeconds(length);
        overview.setPlayhead(static_cast<double>(player.getPosition())
                             / static_cast<double>(juce::jmax(1, total - 1)));

        // Окно строк каналов кончается на позиции воспроизведения: показываем
        // на обзоре, какой кусок партии сейчас на трассах.
        const float timeMs = (scopeTimeParam != nullptr) ? scopeTimeParam->load()
                                                         : beat::kDefaultScopeTimeMs;
        const int span = beat::ScopeRing::windowSamples(timeMs, rate);
        const double end = static_cast<double>(player.displayOrigin(span))
                           / static_cast<double>(total);
        overview.setWindow(end - static_cast<double>(span) / static_cast<double>(total), end);
    }

    // Загрузка устройства и счётчик срывов: по ним видно, кто виноват в
    // рваном звуке — машина или плагин.
    if (auto* holder = juce::StandalonePluginHolder::getInstance())
    {
        juce::String text = "CPU " + juce::String(juce::roundToInt(
                                100.0 * holder->deviceManager.getCpuUsage()))
                            + " %";

        const int xruns = holder->deviceManager.getXRunCount();
        if (xruns >= 0)
            text += "   xruns " + juce::String(xruns);

        if (text != deviceLabel.getText())
            deviceLabel.setText(text, juce::dontSendNotification);
    }
}

void BeatEqualizerAudioProcessorEditor::updateAnalysisStatus()
{
    analyzeButton.setEnabled(!audioProcessor.isAnalysisBusy());
    analysisStatus.setText(isAdvancedMode() ? audioProcessor.getAnalysisStatus()
                                            : basicOutcomeStatus(),
                           juce::dontSendNotification);

    const float after = audioProcessor.getCoherenceAfter();
    if (after <= 0.0f)
    {
        coherenceLabel.setText("Sum coherence  -", juce::dontSendNotification);
        return;
    }

    const auto percent = [](float value)
    { return juce::String(juce::roundToInt(100.0f * value)) + "%"; };

    coherenceLabel.setText("Sum coherence  " + percent(audioProcessor.getCoherenceBefore())
                               + " -> " + percent(after),
                           juce::dontSendNotification);
}

void BeatEqualizerAudioProcessorEditor::refreshWaveforms()
{
    // Маркеры считаются от того же окна, что и волна, поэтому обновляются
    // следом за ней и никогда отдельно.
    updateWaveforms();
    updateDetection();
}

void BeatEqualizerAudioProcessorEditor::refreshStatus()
{
    updateAnalysisStatus();
    updateDetection();
    updateBench();
}

int BeatEqualizerAudioProcessorEditor::getScopeDisplayPoints() const
{
    return (int) scopeWindow.size();
}

int BeatEqualizerAudioProcessorEditor::activeChannelCount() const
{
    // В Standalone число входов задаёт звуковая карта, а кит на стенде обычно
    // шире: строки показываем по загруженному материалу, иначе каналы 3…16
    // анализируются и экспортируются, но их не видно и не поправить руками.
    const int channels = juce::jmax(audioProcessor.getTotalNumInputChannels(),
                                    audioProcessor.getFilePlayer().numChannels());
    return juce::jlimit(1, beat::kMaxChannels, channels);
}

BeatEqualizerAudioProcessorEditor::UiMode BeatEqualizerAudioProcessorEditor::getUiMode() const
{
    return isAdvancedMode() ? UiMode::advanced : UiMode::basic;
}

void BeatEqualizerAudioProcessorEditor::refreshUiMode()
{
    updateUiModeVisibility();
    refreshStatus();
    updateEditorSizeForMode();
    resized();
}

void BeatEqualizerAudioProcessorEditor::setUiMode(UiMode mode)
{
    if (auto* param = audioProcessor.getParameters().getParameter("global.uiMode"))
        param->setValueNotifyingHost(param->convertTo0to1(static_cast<float>(mode)));

    updateUiModeVisibility();
    refreshStatus();
    updateEditorSizeForMode();
    resized();
}

bool BeatEqualizerAudioProcessorEditor::isAdvancedMode() const
{
    return uiModeParam != nullptr && uiModeParam->load() >= 0.5f;
}

void BeatEqualizerAudioProcessorEditor::updateUiModeControls()
{
    const bool advanced = isAdvancedMode();
    basicModeButton.setToggleState(!advanced, juce::dontSendNotification);
    advancedModeButton.setToggleState(advanced, juce::dontSendNotification);
}

void BeatEqualizerAudioProcessorEditor::updateUiModeVisibility()
{
    const bool advanced = isAdvancedMode();
    const auto tableMode = currentChannelTableMode();

    updateUiModeControls();
    hint.setVisible(advanced);
    distanceLabel.setVisible(advanced);
    distanceSlider.setVisible(advanced);
    freezeButton.setVisible(advanced);
    coherenceLabel.setVisible(advanced);
    correlometer.setVisible(advanced);
    scopeHeader.setVisible(advanced);
    tempoLabel.setVisible(advanced);
    tempoBox.setVisible(advanced);
    tempoSlider.setVisible(advanced);
    gridLabel.setVisible(advanced);
    gridBox.setVisible(advanced);
    timeLabel.setVisible(advanced);
    timeSlider.setVisible(advanced);
    scopeTimeLeft.setVisible(advanced);
    scopeTimeRight.setVisible(advanced);

    sourceStatus.setVisible(standalone && advanced);
    sourceDiagnostics.setVisible(standalone && advanced);
    editDecisionStatus.setVisible(standalone && advanced);
    detectStatus.setVisible(standalone && advanced);
    glideStrengthLabel.setVisible(standalone && advanced);
    glideStrengthSlider.setVisible(standalone && advanced);

    headerSolo.setVisible(advanced || monitorColumns);
    headerMute.setVisible(advanced || monitorColumns);
    headerRole.setVisible(advanced);
    headerLevel.setVisible(advanced && monitorColumns);
    headerPan.setVisible(advanced && monitorColumns);
    headerDelay.setVisible(advanced);
    headerRotator.setVisible(advanced);
    headerPolarity.setVisible(advanced);
    headerCorr.setVisible(advanced);
    headerPhase.setVisible(advanced);
    headerPerHit.setVisible(advanced);

    for (auto& row : rows)
        row->setTableMode(tableMode);

    syncBenchStatusForMode();
}

int BeatEqualizerAudioProcessorEditor::minimumWidth() const
{
    const int tableWidth = 2 * kMargin
                           + ChannelRow::controlsWidth(currentChannelTableMode(), monitorColumns)
                           + ChannelRow::kMinScopeWidth;
    return standalone ? juce::jmax(tableWidth, kBenchMinWidth) : tableWidth;
}

void BeatEqualizerAudioProcessorEditor::updateEditorSizeForMode()
{
    const int minWidth = minimumWidth();
    const int active = juce::jmax(1, activeChannelCount());
    setResizeLimits(minWidth,
                    chromeHeight() + ChannelRow::kHeight,
                    2400,
                    chromeHeight() + beat::kMaxChannels * ChannelRow::kHeight);
    setSize(juce::jmax(getWidth(), minWidth), chromeHeight() + active * ChannelRow::kHeight);
}

ChannelTableMode BeatEqualizerAudioProcessorEditor::currentChannelTableMode() const
{
    return isAdvancedMode() ? ChannelTableMode::advanced : ChannelTableMode::basic;
}

juce::String BeatEqualizerAudioProcessorEditor::basicOutcomeStatus()
{
    const auto analysis = audioProcessor.getAnalysisStatus();

    if (audioProcessor.isAnalysisBusy())
        return "Analyzing...";

    if (standalone)
    {
        auto& player = audioProcessor.getFilePlayer();
        if (!player.hasMaterial())
            return "Load files to begin";

        if (audioProcessor.isDetectBusy())
            return "Detecting...";

        const auto& detection = audioProcessor.getDetection();
        const bool fresh = detection.valid && detection.generation == player.getGeneration();
        if (fresh && !detection.document.events().empty())
            return "Export ready: "
                   + juce::String(static_cast<int>(detection.document.events().size()))
                   + " hits found";

        if (audioProcessor.getDetectStatus().containsIgnoreCase("nothing"))
            return "Review in Advanced: no hits found";

        if (audioProcessor.getCoherenceAfter() > 0.0f)
            return "Aligned. A/B to compare";

        return "Ready to Detect";
    }

    if (analysis.containsIgnoreCase("Too quiet"))
        return "Play the kit, then Analyze";

    if (analysis.containsIgnoreCase("Not enough"))
        return "Play a few seconds, then Analyze";

    if (analysis.containsIgnoreCase("needs at least two"))
        return "Needs two or more channels";

    if (analysis.containsIgnoreCase("Frozen"))
        return "Advanced freeze is on";

    if (audioProcessor.getCoherenceAfter() > 0.0f)
        return "Aligned. A/B to compare";

    return "Play the kit, then Analyze";
}

juce::String BeatEqualizerAudioProcessorEditor::benchStatusForMode(
    const juce::String& advancedText)
{
    if (isAdvancedMode())
        return advancedText;

    if (advancedText.startsWith("Glide exported "))
    {
        const auto fileName =
            advancedText.fromFirstOccurrenceOf("Glide exported ", false, false)
                .upToFirstOccurrenceOf(" @", false, false);
        return fileName.isNotEmpty() ? "Exported " + fileName : "Export complete";
    }

    if (advancedText.startsWith("Exported ") || advancedText.startsWith("Could not")
        || advancedText.containsIgnoreCase("error"))
        return advancedText;

    auto& player = audioProcessor.getFilePlayer();
    return player.hasMaterial() ? player.getDescription() : "No files loaded";
}

void BeatEqualizerAudioProcessorEditor::syncBenchStatusForMode()
{
    if (!standalone)
        return;

    auto& player = audioProcessor.getFilePlayer();
    if (!player.hasMaterial())
    {
        benchLabel.setText("No files loaded", juce::dontSendNotification);
        return;
    }

    if (isAdvancedMode() && audioProcessor.canExportGlide())
    {
        const auto status = audioProcessor.getGlideStatus();
        if (status.isNotEmpty())
            benchLabel.setText(status, juce::dontSendNotification);
        return;
    }

    if (!isAdvancedMode() && benchLabel.getText().contains("Glide "))
        benchLabel.setText(player.getDescription(), juce::dontSendNotification);
}

void BeatEqualizerAudioProcessorEditor::updateSourceDiagnostics()
{
    if (!standalone)
        return;

    auto& player = audioProcessor.getFilePlayer();
    const auto& detection = audioProcessor.getDetection();
    const bool fresh = detection.valid && detection.generation == player.getGeneration();
    const double rate = fresh && detection.sampleRate > 0.0
                            ? detection.sampleRate
                            : audioProcessor.getCurrentSampleRate();

    sourceDiagnostics.setDiagnostic(fresh ? &audioProcessor.getSourceDiagnostic() : nullptr,
                                    rate,
                                    activeChannelCount(),
                                    channelRoles());
}

int BeatEqualizerAudioProcessorEditor::sourceDiagnosticsHeight() const
{
    return SourceDiagnosticTable::heightForRows(activeChannelCount());
}

std::array<beat::ChannelRole, beat::kMaxChannels>
BeatEqualizerAudioProcessorEditor::channelRoles() const
{
    std::array<beat::ChannelRole, beat::kMaxChannels> roles {};
    for (int ch = 0; ch < beat::kMaxChannels; ++ch)
        roles[static_cast<size_t>(ch)] =
            SourceDiagnosticTable::roleFromParameter(roleParams[static_cast<size_t>(ch)]);

    return roles;
}

bool BeatEqualizerAudioProcessorEditor::isAudible(int channel) const
{
    const auto on = [](std::atomic<float>* param)
    { return param != nullptr && param->load() >= 0.5f; };

    if (on(muteParams[static_cast<size_t>(channel)]))
        return false;

    const int active = activeChannelCount();
    bool anySolo = false;
    for (int ch = 0; ch < active; ++ch)
        anySolo = anySolo || on(soloParams[static_cast<size_t>(ch)]);

    return !anySolo || on(soloParams[static_cast<size_t>(channel)]);
}

void BeatEqualizerAudioProcessorEditor::updateTransportInfo()
{
    const auto transport = audioProcessor.getTransport();

    tempoSlider.setEnabled(!transport.fromHost);

    juce::String text = "Output  -  one trace per channel";
    if (transport.division != beat::grid::Division::off)
    {
        text += "   grid " + gridBox.getText() + " @ " + juce::String(transport.bpm, 1) + " BPM ";
        text += transport.fromHost ? "host" : "manual";
        text += "  " + juce::String(transport.numerator) + "/"
                + juce::String(transport.denominator);
    }

    if (text != scopeHeader.getText())
        scopeHeader.setText(text, juce::dontSendNotification);
}

int BeatEqualizerAudioProcessorEditor::buildGrid(double startQuarters,
                                                 int windowSamples,
                                                 beat::grid::Line* out) const
{
    const auto transport = audioProcessor.getTransport();
    const double step = beat::grid::stepQuarters(transport.division);
    const double sampleRate = audioProcessor.getCurrentSampleRate();

    if (step <= 0.0 || transport.bpm <= 0.0 || sampleRate <= 0.0 || windowSamples <= 0)
        return 0;

    const double windowQuarters = static_cast<double>(windowSamples) / sampleRate
                                  * beat::grid::quartersPerSecond(transport.bpm);

    return beat::grid::linesInWindow(startQuarters,
                                     windowQuarters,
                                     step,
                                     beat::grid::barQuarters(transport.numerator,
                                                             transport.denominator),
                                     out,
                                     beat::grid::kMaxLines);
}

void BeatEqualizerAudioProcessorEditor::updateChannelNames()
{
    auto& player = audioProcessor.getFilePlayer();
    for (int ch = 0; ch < beat::kMaxChannels; ++ch)
        rows[static_cast<size_t>(ch)]->setChannelName(player.getChannelName(ch));
}

void BeatEqualizerAudioProcessorEditor::setMonitorColumns(bool visible)
{
    if (monitorColumns == visible)
        return;

    monitorColumns = visible;

    for (auto& row : rows)
        row->setMonitorVisible(visible);

    updateUiModeVisibility();
    updateEditorSizeForMode();
    resized();
}

void BeatEqualizerAudioProcessorEditor::syncChannelCount()
{
    const int active = activeChannelCount();
    if (active == lastActiveChannels)
        return;

    lastActiveChannels = active;
    updateRowVisibility();
    updateChannelNames();
    updateSourceDiagnostics();
    updateEditorSizeForMode();
    resized();
}

void BeatEqualizerAudioProcessorEditor::updateWaveforms()
{
    const int active = activeChannelCount();
    const auto& ring = audioProcessor.getScope();
    auto& player = audioProcessor.getFilePlayer();
    const int captured = ring.length();
    const float timeMs = (scopeTimeParam != nullptr)
                             ? scopeTimeParam->load()
                             : beat::kDefaultScopeTimeMs;
    const int asked = beat::ScopeRing::windowSamples(timeMs, audioProcessor.getCurrentSampleRate());

    // Стенд рисуется из файлов: устройство отдаёт два канала, а строк кита
    // бывает шестнадцать, и кольцо выхода их физически не видит.
    const bool fromFiles = player.hasMaterial();
    if (active <= 0 || asked <= 0)
        return;
    if (!fromFiles && captured <= 0)
        return;

    // Кольцо живого входа держит секунду, клип — сколько угодно. В хосте окно
    // упирается в длину кольца, на стенде — нет.
    const int window = fromFiles ? asked : juce::jmin(asked, captured);

    // Длинное окно прореживается: рисовать больше kMaxDisplayPoints точек на
    // полосе в триста пикселей незачем, а память и работа растут линейно.
    const int decimation =
        juce::jmax(1, (window + beat::kMaxDisplayPoints - 1) / beat::kMaxDisplayPoints);
    const int points = juce::jmax(2, window / decimation);
    const int span = points * decimation;
    displaySpan = span;

    if (captured > 0 && (int) scopeScratch.size() != captured)
        scopeScratch.resize(static_cast<size_t>(captured));
    if ((int) scopeWindow.size() != points)
    {
        scopeWindow.resize(static_cast<size_t>(points));
        referenceWindow.resize(static_cast<size_t>(points));
        sumWindow.resize(static_cast<size_t>(points));
    }

    const int ref = juce::jlimit(0, active - 1, audioProcessor.getReferenceChannelIndex());

    // Сдвиг и полярность для файлового окна берём из тех же параметров, что и
    // аудиопоток, включая A/B: иначе картинка врёт про то, что уйдёт в экспорт.
    const float sr = static_cast<float>(audioProcessor.getCurrentSampleRate());
    const bool bypass = bypassParam != nullptr && bypassParam->load() >= 0.5f;
    float applied[beat::kMaxChannels] {};
    bool enabled[beat::kMaxChannels] {};
    float maxApplied = 0.0f;

    if (fromFiles)
    {
        for (int ch = 0; ch < active; ++ch)
        {
            auto* on = enabledParams[static_cast<size_t>(ch)];
            enabled[ch] = on == nullptr || on->load() >= 0.5f;

            auto* ms = delayParams[static_cast<size_t>(ch)];
            applied[ch] = (enabled[ch] && ms != nullptr)
                              ? juce::jmax(0.0f, ms->load() * 0.001f * sr)
                              : 0.0f;
            maxApplied = juce::jmax(maxApplied, applied[ch]);
        }
    }

    int origin = captured - span;
    if (!fromFiles)
    {
        ring.copyLast(ref, scopeScratch.data(), captured);

        constexpr float triggerLevel = 0.12f;
        const int trigger =
            beat::ScopeRing::findRisingTrigger(scopeScratch.data(), captured, triggerLevel);
        if (trigger >= 0)
            origin = juce::jlimit(0, captured - span, trigger - span / 5);
    }

    const auto readChannel = [&](int ch, std::vector<float>& dest)
    {
        if (fromFiles)
        {
            const float shift = (bypass || !enabled[ch]) ? maxApplied : applied[ch];
            displayShift[static_cast<size_t>(ch)] = juce::roundToInt(shift);
            player.readDisplayWindow(ch, dest.data(), points, juce::roundToInt(shift), decimation);

            auto* polarity = polarityParams[static_cast<size_t>(ch)];
            const int mode = (polarity != nullptr) ? juce::roundToInt(polarity->load()) : 0;
            if (!bypass && enabled[ch] && mode == static_cast<int>(beat::PolarityMode::invert))
                for (auto& sample : dest)
                    sample = -sample;

            return;
        }

        ring.copyLast(ch, scopeScratch.data(), captured);

        for (int i = 0; i < points; ++i)
        {
            // Точка — отсчёт с наибольшим модулем в группе, как и у клипа:
            // иначе на длинном окне удар проваливается между точками.
            float peak = 0.0f;
            for (int k = 0; k < decimation; ++k)
            {
                const float sample = scopeScratch[static_cast<size_t>(origin + i * decimation + k)];
                if (std::abs(sample) > std::abs(peak))
                    peak = sample;
            }

            dest[static_cast<size_t>(i)] = peak;
        }
    };

    // Сетка одна на все строки: она размечает окно, а не канал. В стенде
    // отсчёт идёт от начала клипа, в хосте — от позиции на таймлайне.
    const auto transport = audioProcessor.getTransport();
    const double quartersPerSample =
        (sr > 0.0f) ? beat::grid::quartersPerSecond(transport.bpm) / static_cast<double>(sr) : 0.0;

    beat::grid::Line gridLines[beat::grid::kMaxLines] {};
    int gridCount = 0;

    if (fromFiles)
    {
        const double start = static_cast<double>(player.displayOrigin(span) - span);
        gridCount = buildGrid(start * quartersPerSample, span, gridLines);
    }
    else if (transport.hasPosition)
    {
        const double behind = static_cast<double>(captured - origin);
        gridCount = buildGrid(transport.quartersAtWrite - behind * quartersPerSample,
                              span,
                              gridLines);
    }

    const auto& estimates = audioProcessor.getLastResult();

    readChannel(ref, referenceWindow);
    std::fill(sumWindow.begin(), sumWindow.end(), 0.0f);

    // Корреляция считается 25 раз в секунду по всем каналам, поэтому окно
    // прореживается: на глаз разницы нет, а работы в message thread втрое меньше.
    const int stride = juce::jmax(1, points / 2048);
    int summed = 0;

    for (int ch = 0; ch < active; ++ch)
    {
        readChannel(ch, scopeWindow);

        auto& row = *rows[static_cast<size_t>(ch)];
        row.setWaveform(scopeWindow.data(), points);
        row.setGrid(gridLines, gridCount);
        row.setIsReference(ch == ref);

        // Сравнение фаз считает Analyze: колонка показывает когерентность пары
        // «канал + опора» до и после выравнивания.
        const auto& estimate = estimates.channels[static_cast<size_t>(ch)];
        const bool measured = ch != estimates.reference && ch < estimates.numChannels
                              && estimate.valid;
        row.setPhaseMatch(estimate.coherenceBefore, estimate.coherenceAfter, measured);

        if (ch == ref)
            continue;

        row.setCorrelation(
            beat::correlation(referenceWindow.data(), scopeWindow.data(), points, stride));

        auto* on = enabledParams[static_cast<size_t>(ch)];
        if (on != nullptr && on->load() < 0.5f)
            continue;

        // Коррелометр показывает то, что слышно: заглушенный канал в сумму
        // монитора не идёт.
        if (!isAudible(ch))
            continue;

        for (int i = 0; i < points; ++i)
            sumWindow[static_cast<size_t>(i)] += scopeWindow[static_cast<size_t>(i)];
        ++summed;
    }

    if (summed > 0)
    {
        const float gain = 1.0f / static_cast<float>(summed);
        for (auto& sample : sumWindow)
            sample *= gain;

        correlometer.setPair(referenceWindow.data(), sumWindow.data(), points);
    }
    else
    {
        correlometer.setPair(nullptr, nullptr, 0);
    }

    correlometer.repaint();

    const double rate = audioProcessor.getCurrentSampleRate();
    const double windowMs = (rate > 0.0) ? 1000.0 * (double) span / rate : 0.0;
    scopeTimeRight.setText(juce::String(windowMs, 1) + " ms", juce::dontSendNotification);
}

void BeatEqualizerAudioProcessorEditor::updateLayoutInfo()
{
    const int channels = audioProcessor.getTotalNumInputChannels();
    const double rate = audioProcessor.getCurrentSampleRate();
    const int block = audioProcessor.getBlockSize();

    // Размер буфера видно прямо в шапке: на стенде это первое, что крутят,
    // когда звук захлёбывается.
    juce::String layout = juce::String(channels) + " in / "
                          + juce::String(audioProcessor.getTotalNumOutputChannels()) + " out";
    if (rate > 0.0)
        layout += "   " + juce::String(rate / 1000.0, 1) + " kHz";
    if (block > 0)
        layout += " / " + juce::String(block) + " smp buffer";

    layoutLabel.setText(layout, juce::dontSendNotification);

    const int latency = audioProcessor.getLatencySamples();
    const double sr = audioProcessor.getCurrentSampleRate();
    const double ms = (sr > 0.0) ? 1000.0 * (double) latency / sr : 0.0;
    latencyLabel.setText("PDC " + juce::String(latency) + " smp / "
                             + juce::String(ms, 2) + " ms",
                         juce::dontSendNotification);
}

void BeatEqualizerAudioProcessorEditor::updateRowVisibility()
{
    const int active = activeChannelCount();
    for (int i = 0; i < beat::kMaxChannels; ++i)
    {
        rows[static_cast<size_t>(i)]->setActive(i < active);
    }
}
