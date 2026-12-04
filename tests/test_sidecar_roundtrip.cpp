#include "doc/Document.h"
#include "doc/SidecarSerializer.h"
#include "doc/EditDecisionPlan.h"
#include "doc/EditRegionPlan.h"
#include "doc/ProtectedZone.h"
#include "doc/SourceDiagnostic.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>

using namespace beat;
using namespace beat::doc;

namespace
{

// ---------- Test helpers ----------

Source makeSource(SourceId id, const char* path, const char* name,
                  double sampleRate = 48000.0, int chans = 1, int64_t samples = 48000)
{
    Source s;
    s.id = id;
    s.path = path;
    s.name = name;
    s.sampleRate = sampleRate;
    s.numChannels = chans;
    s.numSamples = samples;
    s.sessionOffsetSamples = 0;
    s.fingerprint = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    s.fingerprintSize = 144044;
    return s;
}

Channel makeChannel(int index, SourceId src, int srcCh, const char* name, ChannelRole role)
{
    Channel c;
    c.index = index;
    c.source = src;
    c.sourceChannel = srcCh;
    c.name = name;
    c.role = role;
    return c;
}

Event makeEvent(EventId id, SamplePos time, int refCh, HitKind kind,
                float confidence = 1.0f, Origin origin = Origin::detector)
{
    Event e;
    e.id = id;
    e.timeSamples = time;
    e.referenceChannel = refCh;
    e.kind = kind;
    e.confidence = confidence;
    e.origin = origin;
    return e;
}

void addObservation(Event& e, int ch, SamplePos arrival, SamplePos percAtk,
                    SamplePos atkEnd, SamplePos usefulEnd, float decayDb,
                    float conf = 1.0f, Origin orig = Origin::detector)
{
    e.channels[static_cast<size_t>(ch)].present = true;
    e.channels[static_cast<size_t>(ch)].arrivalSamples = arrival;
    e.channels[static_cast<size_t>(ch)].perceptualAttackSamples = percAtk;
    e.channels[static_cast<size_t>(ch)].attackEndSamples = atkEnd;
    e.channels[static_cast<size_t>(ch)].usefulEndSamples = usefulEnd;
    e.channels[static_cast<size_t>(ch)].decayDbPerSecond = decayDb;
    e.channels[static_cast<size_t>(ch)].confidence = conf;
    e.channels[static_cast<size_t>(ch)].origin = orig;
}

EditEntry makeEditEntry(int64_t seq, EventId ev, EditAction act, EditVerdict verd,
                        SamplePos propTime = 0, SamplePos userTime = 0,
                        float propConf = 0, HitKind propKind = HitKind::unknown,
                        HitKind userKind = HitKind::unknown,
                        const char* detector = "test")
{
    EditEntry entry;
    entry.sequence = seq;
    entry.event = ev;
    entry.channel = -1;
    entry.action = act;
    entry.verdict = verd;
    entry.proposedTimeSamples = propTime;
    entry.userTimeSamples = userTime;
    entry.proposedConfidence = propConf;
    entry.proposedKind = propKind;
    entry.userKind = userKind;
    entry.detector = detector;
    return entry;
}

void assertSourcesEqual(const std::vector<Source>& a, const std::vector<Source>& b)
{
    REQUIRE(a.size() == b.size());
    for (size_t i = 0; i < a.size(); ++i)
    {
        CHECK(a[i].id == b[i].id);
        CHECK(a[i].path == b[i].path);
        CHECK(a[i].name == b[i].name);
        CHECK(a[i].sampleRate == b[i].sampleRate);
        CHECK(a[i].numChannels == b[i].numChannels);
        CHECK(a[i].numSamples == b[i].numSamples);
        CHECK(a[i].sessionOffsetSamples == b[i].sessionOffsetSamples);
        CHECK(a[i].fingerprint == b[i].fingerprint);
        CHECK(a[i].fingerprintSize == b[i].fingerprintSize);
    }
}

void assertChannelsEqual(const std::vector<Channel>& a, const std::vector<Channel>& b)
{
    REQUIRE(a.size() == b.size());
    for (size_t i = 0; i < a.size(); ++i)
    {
        CHECK(a[i].index == b[i].index);
        CHECK(a[i].source == b[i].source);
        CHECK(a[i].sourceChannel == b[i].sourceChannel);
        CHECK(a[i].name == b[i].name);
        CHECK(a[i].role == b[i].role);
    }
}

void assertEventsEqual(const std::vector<Event>& a, const std::vector<Event>& b, int numChannels)
{
    REQUIRE(a.size() == b.size());
    for (size_t i = 0; i < a.size(); ++i)
    {
        CHECK(a[i].id == b[i].id);
        CHECK(a[i].timeSamples == b[i].timeSamples);
        CHECK(a[i].referenceChannel == b[i].referenceChannel);
        CHECK(a[i].kind == b[i].kind);
        CHECK(a[i].confidence == b[i].confidence);
        CHECK(a[i].origin == b[i].origin);

        for (int ch = 0; ch < numChannels; ++ch)
        {
            const auto& oa = a[i].channels[static_cast<size_t>(ch)];
            const auto& ob = b[i].channels[static_cast<size_t>(ch)];
            CHECK(oa.present == ob.present);
            if (oa.present)
            {
                CHECK(oa.arrivalSamples == ob.arrivalSamples);
                CHECK(oa.perceptualAttackSamples == ob.perceptualAttackSamples);
                CHECK(oa.attackEndSamples == ob.attackEndSamples);
                CHECK(oa.usefulEndSamples == ob.usefulEndSamples);
                CHECK(oa.decayDbPerSecond == ob.decayDbPerSecond);
                CHECK(oa.confidence == ob.confidence);
                CHECK(oa.origin == ob.origin);
            }
        }

        for (int ch = 0; ch < numChannels; ++ch)
            CHECK(a[i].energy[static_cast<size_t>(ch)] == b[i].energy[static_cast<size_t>(ch)]);
    }
}

void assertDelaysEqual(const DelayField& a, const DelayField& b, int numChannels)
{
    const auto& rowsA = a.rowsForSerialization();
    const auto& rowsB = b.rowsForSerialization();
    REQUIRE(rowsA.size() == rowsB.size());

    for (const auto& [eid, rowA] : rowsA)
    {
        auto itB = rowsB.find(eid);
        REQUIRE(itB != rowsB.end());
        const auto& rowB = itB->second;

        for (int ch = 0; ch < numChannels; ++ch)
        {
            CHECK(rowA.valid[static_cast<size_t>(ch)] == rowB.valid[static_cast<size_t>(ch)]);
            if (rowA.valid[static_cast<size_t>(ch)])
                CHECK(rowA.tdoa[static_cast<size_t>(ch)] == rowB.tdoa[static_cast<size_t>(ch)]);
        }
    }

    for (int ch = 0; ch < numChannels; ++ch)
        CHECK(a.returnFactor(ch) == b.returnFactor(ch));
}

void assertEditLogEqual(const EditLog& a, const EditLog& b)
{
    REQUIRE(a.size() == b.size());
    for (size_t i = 0; i < a.size(); ++i)
    {
        const auto& ea = a.entries()[i];
        const auto& eb = b.entries()[i];
        CHECK(ea.sequence == eb.sequence);
        CHECK(ea.event == eb.event);
        CHECK(ea.channel == eb.channel);
        CHECK(ea.action == eb.action);
        CHECK(ea.verdict == eb.verdict);
        CHECK(ea.proposedTimeSamples == eb.proposedTimeSamples);
        CHECK(ea.userTimeSamples == eb.userTimeSamples);
        CHECK(ea.proposedConfidence == eb.proposedConfidence);
        CHECK(ea.proposedKind == eb.proposedKind);
        CHECK(ea.userKind == eb.userKind);
        CHECK(ea.detector == eb.detector);
    }
    CHECK(a.nextSequence() == b.nextSequence());
}

void assertDocumentsEqual(const Document& a, const Document& b)
{
    assertSourcesEqual(a.sources(), b.sources());
    assertChannelsEqual(a.channels(), b.channels());
    assertEventsEqual(a.events(), b.events(), a.channelCount());
    assertDelaysEqual(a.delays(), b.delays(), a.channelCount());
    assertEditLogEqual(a.log(), b.log());

    CHECK(a.detectorStamp().name == b.detectorStamp().name);
    CHECK(a.detectorStamp().version == b.detectorStamp().version);
    CHECK(a.detectorStamp().parameters == b.detectorStamp().parameters);
    CHECK(a.nextSourceId() == b.nextSourceId());
    CHECK(a.nextEventId() == b.nextEventId());
}

// ---------- Round-trip test ----------

TEST_CASE("sidecar v1 save/load round-trip preserves Document")
{
    // Create a temporary directory for the test
    std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "beat-sidecar-test";
    std::filesystem::create_directories(tempDir);
    juce::File sidecarFile(tempDir.string() + "/project.beat-equalizer.json");

    // Build a comprehensive Document
    Document doc;

    // Sources
    const SourceId src0 = doc.addSource(makeSource(0, "stems/kick.wav", "Kick", 48000.0, 1, 48000));
    const SourceId src1 = doc.addSource(makeSource(1, "stems/snare.wav", "Snare", 48000.0, 1, 48000));
    const SourceId src2 = doc.addSource(makeSource(2, "stems/oh.wav", "Overhead", 48000.0, 2, 48000));

    // Channels
    doc.addChannel(makeChannel(0, src0, 0, "Kick", ChannelRole::close));
    doc.addChannel(makeChannel(1, src1, 0, "Snare", ChannelRole::close));
    doc.addChannel(makeChannel(2, src2, 0, "OH L", ChannelRole::overhead));
    doc.addChannel(makeChannel(3, src2, 1, "OH R", ChannelRole::overhead));

    const int numChannels = 4;

    // Events with observations and delays
    Event kick = makeEvent(0, 1000.0, 0, HitKind::kick, 0.95f);
    addObservation(kick, 0, 1000.0, 1005.0, 1020.0, 1100.0, -80.0f);
    addObservation(kick, 1, 1000.0, 1005.0, 1020.0, 1100.0, -80.0f); // bleed
    addObservation(kick, 2, 1002.5, 1010.0, 1030.0, 1200.0, -60.0f);
    addObservation(kick, 3, 1002.5, 1010.0, 1030.0, 1200.0, -60.0f);
    kick.energy = {1.0f, 0.1f, 0.05f, 0.05f};
    doc.addEvent(kick);

    Event snare = makeEvent(1, 5000.0, 1, HitKind::snare, 0.98f);
    addObservation(snare, 0, 5000.0, 5003.0, 5020.0, 5100.0, -85.0f); // bleed
    addObservation(snare, 1, 5000.0, 5003.0, 5020.0, 5100.0, -85.0f);
    addObservation(snare, 2, 5001.25, 5008.0, 5030.0, 5200.0, -55.0f);
    addObservation(snare, 3, 5001.25, 5008.0, 5030.0, 5200.0, -55.0f);
    snare.energy = {0.2f, 1.0f, 0.3f, 0.3f};
    doc.addEvent(snare);

    Event tom = makeEvent(2, 12000.0, 2, HitKind::tom, 0.9f);
    addObservation(tom, 2, 12000.0, 12010.0, 12050.0, 13000.0, -40.0f);
    addObservation(tom, 3, 12000.0, 12010.0, 12050.0, 13000.0, -40.0f);
    tom.energy = {0.0f, 0.0f, 0.8f, 0.8f};
    doc.addEvent(tom);

    // Delays (raw TDOA per event per channel)
    doc.delays().setReturn(0, 0.0f);  // kick reference
    doc.delays().setReturn(1, 0.0f);
    doc.delays().setReturn(2, 1.0f);  // OH returns full room delay
    doc.delays().setReturn(3, 1.0f);

    doc.delays().setRaw(0, 0, 0.0);    // kick on kick mic = reference
    doc.delays().setRaw(0, 1, 0.0);    // bleed
    doc.delays().setRaw(0, 2, 2.5);    // OH delay
    doc.delays().setRaw(0, 3, 2.5);

    doc.delays().setRaw(1, 0, 0.0);    // bleed
    doc.delays().setRaw(1, 1, 0.0);    // snare reference
    doc.delays().setRaw(1, 2, 1.25);   // OH delay
    doc.delays().setRaw(1, 3, 1.25);

    doc.delays().setRaw(2, 2, 0.0);    // tom on OH L reference
    doc.delays().setRaw(2, 3, 0.0);    // OH R simultaneous

    // Detector stamp
    doc.setDetectorStamp({"spectral-flux", "1.0", "threshold=0.3;bands=8"});

    // Edit log
    doc.log().appendWithSequence(makeEditEntry(1, 0, EditAction::accepted, EditVerdict::none));
    doc.log().appendWithSequence(makeEditEntry(2, 1, EditAction::movedEvent, EditVerdict::artistic,
                                               5000.0, 5010.0, 0.98f, HitKind::snare, HitKind::snare));
    doc.log().appendWithSequence(makeEditEntry(3, 2, EditAction::accepted, EditVerdict::none));

    // Verify document state before save
    REQUIRE(doc.sources().size() == 3);
    REQUIRE(doc.channelCount() == 4);
    REQUIRE(doc.events().size() == 3);
    REQUIRE(doc.log().size() == 3);

    // Save
    juce::String saveErr = SidecarSerializer::save(sidecarFile, doc);
    REQUIRE(saveErr.isEmpty());
    REQUIRE(sidecarFile.existsAsFile());

    // Load into new document
    Document loaded;
    juce::String loadErr = SidecarSerializer::load(sidecarFile, loaded);
    REQUIRE(loadErr.isEmpty());

    // Compare
    assertDocumentsEqual(doc, loaded);

    // Cleanup
    std::filesystem::remove_all(tempDir);
}

TEST_CASE("sidecar v1 load validates schema version")
{
    std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "beat-sidecar-test-ver";
    std::filesystem::create_directories(tempDir);
    juce::File sidecarFile(tempDir.string() + "/project.beat-equalizer.json");

    // Write a sidecar with unsupported schema version
    juce::DynamicObject::Ptr session = new juce::DynamicObject();
    session->setProperty("sampleRateHz", 48000);
    session->setProperty("lengthSamples", 48000);
    session->setProperty("nextSourceId", 1);
    session->setProperty("nextEventId", 0);
    session->setProperty("nextEditSequence", 1);

    juce::DynamicObject::Ptr delays = new juce::DynamicObject();
    delays->setProperty("returnFactors", juce::var(juce::Array<juce::var>()));
    delays->setProperty("rows", juce::var(juce::Array<juce::var>()));

    juce::DynamicObject::Ptr render = new juce::DynamicObject();
    render->setProperty("recipeVersion", 1);
    render->setProperty("mode", "static");
    render->setProperty("glideStrength", 1.0);
    render->setProperty("channels", juce::var(juce::Array<juce::var>()));

    juce::DynamicObject::Ptr root = new juce::DynamicObject();
    root->setProperty("format", "beat-equalizer-project");
    root->setProperty("schemaVersion", 999);
    root->setProperty("session", session.get());
    root->setProperty("sources", juce::var(juce::Array<juce::var>()));
    root->setProperty("channels", juce::var(juce::Array<juce::var>()));
    root->setProperty("analysis", juce::var());
    root->setProperty("events", juce::var(juce::Array<juce::var>()));
    root->setProperty("features", juce::var(juce::Array<juce::var>()));
    root->setProperty("delays", delays.get());
    root->setProperty("editRegions", juce::var(juce::Array<juce::var>()));
    root->setProperty("editDecisions", juce::var(juce::Array<juce::var>()));
    root->setProperty("editLog", juce::var(juce::Array<juce::var>()));
    root->setProperty("render", render.get());

    juce::MemoryOutputStream mem;
    juce::JSON::writeToStream(mem, juce::var(root), true);
    sidecarFile.replaceWithData(mem.getData(), mem.getDataSize());

    Document doc;
    juce::String err = SidecarSerializer::load(sidecarFile, doc);
    REQUIRE(!err.isEmpty());
    REQUIRE(err.contains("Unsupported"));

    std::filesystem::remove_all(tempDir);
}

TEST_CASE("sidecar v1 validate rejects invalid format")
{
    std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "beat-sidecar-test-val";
    std::filesystem::create_directories(tempDir);
    juce::File sidecarFile(tempDir.string() + "/project.beat-equalizer.json");

    // Write invalid JSON (not our format)
    juce::DynamicObject::Ptr root = new juce::DynamicObject();
    root->setProperty("format", "other-format");
    root->setProperty("schemaVersion", 1);

    juce::MemoryOutputStream mem;
    juce::JSON::writeToStream(mem, juce::var(root), true);
    sidecarFile.replaceWithData(mem.getData(), mem.getDataSize());

    juce::String err = SidecarSerializer::validate(sidecarFile);
    REQUIRE(!err.isEmpty());
    REQUIRE(err.contains("beat-equalizer-project"));

    std::filesystem::remove_all(tempDir);
}

} // namespace