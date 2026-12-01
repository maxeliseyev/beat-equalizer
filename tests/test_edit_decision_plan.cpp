#include "doc/Document.h"
#include "doc/EditDecisionPlan.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <limits>
#include <vector>

using namespace beat;
using namespace beat::doc;

namespace
{
struct Fixture
{
    explicit Fixture(double sampleRate) : windowStart(10000), samplesPerMs(sampleRate / 1000.0)
    {
        Source source;
        source.sampleRate = sampleRate;
        const auto sourceId = doc.addSource(source);
        for (auto& channel : pcm)
        {
            channel.resize(static_cast<size_t>(sample(200)));
            Channel mic;
            mic.source = sourceId;
            doc.addChannel(mic);
            channel[static_cast<size_t>(sample(41))] = 0.5f;
            channel[static_cast<size_t>(sample(151))] = 0.5f;
        }
        first = addHit(40);
        second = addHit(150);
        doc.delays().setRaw(first, 0, 0.0);
        doc.delays().setRaw(second, 0, 0.0);
        doc.delays().setRaw(first, 1, 2.0 * samplesPerMs);
        doc.delays().setRaw(second, 1, 3.0 * samplesPerMs);
    }

    int sample(int ms) const
    {
        return static_cast<int>(ms * samplesPerMs);
    }

    EventId addHit(int ms)
    {
        Event event;
        event.timeSamples = windowStart + sample(ms);
        event.channels[0].present = true;
        event.channels[0].arrivalSamples = event.timeSamples;
        event.channels[0].attackEndSamples = event.timeSamples + sample(5);
        event.channels[1].present = true;
        event.channels[1].arrivalSamples = event.timeSamples + sample(1);
        event.channels[1].attackEndSamples = event.timeSamples + sample(8);
        return doc.addEvent(event);
    }

    EditDecision decision() const
    {
        const float* channels[]{pcm[0].data(), pcm[1].data(), pcm[2].data()};
        const auto plan = buildEditDecisions(doc, {channels, 3, sample(200), windowStart});
        REQUIRE(plan.size() == 1);
        return plan.front();
    }

    const double windowStart;
    const double samplesPerMs;
    Document doc;
    std::array<std::vector<float>, 3> pcm;
    EventId first = kInvalidId;
    EventId second = kInvalidId;
};
} // namespace

TEST_CASE("edit diagnostics use the glide limit and the full safe gap")
{
    auto fixture = Fixture(48000.0);
    fixture.doc.delays().setRaw(fixture.second, 1, 2.2 * fixture.samplesPerMs);
    const auto decision = fixture.decision();
    CHECK(decision.method == EditMethod::glide);
    CHECK(decision.region.previousEvent == fixture.first);
    CHECK(decision.region.nextEvent == fixture.second);
    CHECK(decision.comparedChannels == 2);
    CHECK(decision.requiredSlew == Catch::Approx(0.2 / 96.0));
}

TEST_CASE("crossfade candidate needs a quiet full join at the same time at 48 and 96 kHz")
{
    for (const double rate : {48000.0, 96000.0})
    {
        CAPTURE(rate);
        auto fixture = Fixture(rate);
        const auto decision = fixture.decision();
        CHECK(decision.method == EditMethod::crossfade);
        CHECK(decision.joinActivity == EditJoinActivity::quiet);
        CHECK(decision.requiredSlew == Catch::Approx(1.0 / 96.0));
    }
}

TEST_CASE("loud decay at a join calls for investigating WSOLA, not editing an attack")
{
    auto fixture = Fixture(48000.0);
    SECTION("a delay tap reads a loud sample before the nominal join")
    {
        fixture.pcm[0][static_cast<size_t>(fixture.sample(142))] = -0.5f;
    }
    SECTION("a mic without a delay observation still has to be quiet")
    {
        fixture.pcm[2][static_cast<size_t>(fixture.sample(145))] = -0.5f;
    }
    const auto decision = fixture.decision();
    CHECK(decision.method == EditMethod::wsolaNeeded);
    CHECK(decision.joinActivity == EditJoinActivity::active);
    CHECK(decision.region.canWarpDecay());
}

TEST_CASE("overlapping or too close protected attacks block a fast transition")
{
    auto fixture = Fixture(48000.0);
    auto& late = fixture.doc.event(fixture.first)->channels[1];
    SECTION("overlap comes from the late mic, not the reference")
    {
        late.attackEndSamples = fixture.windowStart + fixture.sample(150);
    }
    SECTION("there is no room for a full join")
    {
        late.attackEndSamples = fixture.windowStart + fixture.sample(142);
    }
    CHECK(fixture.decision().method == EditMethod::blocked);
}

TEST_CASE("missing measurements do not look like safe edits or a need for WSOLA")
{
    auto fixture = Fixture(48000.0);
    SECTION("fewer than two comparable delay rows")
    {
        fixture.doc.delays().eraseEvent(fixture.first);
        fixture.doc.delays().setRaw(fixture.first, 0, 0.0);
    }
    SECTION("an unmeasured join is not silence")
    {
        fixture.pcm[2][static_cast<size_t>(fixture.sample(145))] =
            std::numeric_limits<float>::quiet_NaN();
    }
    SECTION("the next attack has no observations")
    {
        fixture.doc.event(fixture.second)->channels = {};
    }
    CHECK(fixture.decision().method == EditMethod::unmeasured);
}

TEST_CASE("edit diagnostics use applied delays after room return, not raw TDOA")
{
    auto fixture = Fixture(48000.0);
    fixture.doc.delays().setRaw(fixture.first, 1, -2.0 * fixture.samplesPerMs);
    fixture.doc.delays().setRaw(fixture.second, 1, -3.0 * fixture.samplesPerMs);
    CHECK(fixture.decision().method == EditMethod::crossfade);

    fixture.doc.delays().setReturn(1, 1.0f);
    CHECK(fixture.decision().method == EditMethod::glide);
    CHECK(fixture.doc.delays().raw(fixture.second, 1) == Catch::Approx(-144.0));
}
