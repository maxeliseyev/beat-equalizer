#include "dsp/OnsetAnalysis.h"
#include "dsp/PeakPicker.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <numbers>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
const std::filesystem::path fixtureDir(BEAT_ONSET_VECTOR_DIR);
constexpr char scenariosHeader[] =
    "scenario,sample_rate,seconds,seed,hit_seconds,level,kind,tone_hz,decay_seconds,click";
constexpr char framesHeader[] = "scenario,frame_count,hop_samples,window_samples";
constexpr char eventsHeader[] = "scenario,peak_frame,frame_center_sample";
constexpr char fluxHeader[] = "scenario,frame,frame_center_sample,flux";

struct Hit
{
    double seconds;
    double level;
    bool noise;
    double toneHz;
    double decaySeconds;
    double click;
};

struct Scenario
{
    std::string name;
    double rate;
    double seconds;
    std::uint32_t seed;
    std::vector<Hit> hits;
};

using CsvRow = std::vector<std::string>;

std::vector<CsvRow> readCsv(std::string_view name, std::string_view header, size_t columns)
{
    CAPTURE(name);
    std::ifstream file(fixtureDir / name);
    REQUIRE(file.is_open());
    std::vector<CsvRow> rows;
    std::string line;
    REQUIRE(static_cast<bool>(std::getline(file, line)));
    CHECK(line == header);
    while (std::getline(file, line))
    {
        CAPTURE(line);
        std::istringstream stream(line);
        auto& row = rows.emplace_back();
        for (std::string field; std::getline(stream, field, ',');)
            row.push_back(field);
        REQUIRE(row.size() == columns);
    }
    return rows;
}

std::vector<Scenario> loadScenarios()
{
    std::vector<Scenario> scenarios;
    for (const auto& row : readCsv("scenarios.csv", scenariosHeader, 10))
    {
        const auto rate = std::stod(row[1]);
        const auto duration = std::stod(row[2]);
        const auto seed = static_cast<std::uint32_t>(std::stoul(row[3]));
        if (scenarios.empty() || scenarios.back().name != row[0])
            scenarios.push_back({row[0], rate, duration, seed, {}});

        auto& scenario = scenarios.back();
        REQUIRE(scenario.rate == rate);
        REQUIRE(scenario.seconds == duration);
        REQUIRE(scenario.seed == seed);
        REQUIRE((row[6] == "noise" || row[6] == "tone"));
        const auto time = std::stod(row[4]);
        REQUIRE(time >= 0.0);
        REQUIRE(time < duration);
        REQUIRE((scenario.hits.empty() || time > scenario.hits.back().seconds));
        scenario.hits.push_back(
            {time,
             std::stod(row[5]),
             row[6] == "noise",
             std::stod(row[7]),
             std::stod(row[8]),
             std::stod(row[9])}
        );
    }
    return scenarios;
}

std::vector<float> render(const Scenario& scenario)
{
    const auto length = static_cast<size_t>(std::llround(scenario.seconds * scenario.rate));
    const auto maxHitLength = static_cast<size_t>(std::llround(1.5 * scenario.rate));
    std::vector<float> signal(length, 0.0f);
    auto state = scenario.seed;
    for (const auto& hit : scenario.hits)
    {
        const auto start = static_cast<size_t>(std::llround(hit.seconds * scenario.rate));
        const auto end = std::min(length, start + maxHitLength);
        for (size_t index = start; index < end; ++index)
        {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            const float noise = static_cast<float>(state >> 8) * 0x1p-23f - 1.0f;
            const double t = static_cast<double>(index - start) / scenario.rate;
            const double twoPi = 2.0 * std::numbers::pi;
            const double decay = std::exp(-t / hit.decaySeconds);
            const double value = hit.noise
                                     ? (0.7 * noise + 0.3 * std::sin(twoPi * 200.0 * t)) * decay
                                     : std::sin(twoPi * hit.toneHz * t) * decay +
                                           hit.click * noise * std::exp(-t / 0.003);
            signal[index] += static_cast<float>(hit.level * value);
        }
    }
    return signal;
}

struct Observed
{
    beat::OnsetFeatures features;
    std::vector<beat::FluxPeak> peaks;
};

Observed observe(const Scenario& scenario)
{
    const auto signal = render(scenario);
    beat::OnsetAnalysisConfig config;
    config.sampleRate = scenario.rate;
    beat::OnsetAnalysis analysis(config);
    auto features = analysis.run(signal.data(), static_cast<int>(signal.size()));
    beat::PeakPickConfig picking;
    picking.sampleRate = scenario.rate;
    picking.hopSamples = features.hopSamples;
    auto peaks = beat::pickPeaks(features.flux, picking);
    return {std::move(features), std::move(peaks)};
}

size_t countMatches(const Scenario& scenario, const Observed& observed)
{
    const double tolerance = 0.020 * scenario.rate;
    auto peak = observed.peaks.begin();
    size_t matches = 0;
    for (const auto& hit : scenario.hits)
    {
        const double target = static_cast<double>(std::llround(hit.seconds * scenario.rate));
        while (peak != observed.peaks.end() &&
               observed.features.timeOfFrame(peak->frame) < target - tolerance)
            ++peak;
        if (peak != observed.peaks.end() &&
            observed.features.timeOfFrame(peak->frame) <= target + tolerance)
        {
            ++matches;
            ++peak;
        }
    }
    return matches;
}

void writeGoldens(const std::vector<Scenario>& scenarios)
{
    std::ofstream frames(fixtureDir / "frames-equalizer.csv");
    std::ofstream events(fixtureDir / "events-equalizer.csv");
    std::ofstream flux(fixtureDir / "flux-equalizer.csv");
    REQUIRE(frames.is_open());
    REQUIRE(events.is_open());
    REQUIRE(flux.is_open());
    frames << framesHeader << '\n';
    events << eventsHeader << '\n';
    flux << fluxHeader << '\n' << std::setprecision(std::numeric_limits<float>::max_digits10);
    events << std::fixed << std::setprecision(1);
    for (const auto& scenario : scenarios)
    {
        const auto observed = observe(scenario);
        const auto& f = observed.features;
        frames << scenario.name << ',' << f.numFrames << ',' << f.hopSamples << ','
               << f.windowSamples << '\n';
        for (const auto& peak : observed.peaks)
            events << scenario.name << ',' << peak.frame << ',' << f.timeOfFrame(peak.frame)
                   << '\n';

        // Check the attack, nearby decay and boundaries without storing the whole feature cache.
        std::vector<int> checkpoints{0, f.numFrames - 1};
        for (const auto& hit : scenario.hits)
        {
            const auto sample = static_cast<double>(std::llround(hit.seconds * scenario.rate));
            const auto center =
                static_cast<int>(std::lround((sample - f.firstSampleOffset) / f.hopSamples));
            for (const int offset : {-2, 0, 2, 5, 15})
                if (const int frame = center + offset; frame >= 0 && frame < f.numFrames)
                    checkpoints.push_back(frame);
        }
        std::sort(checkpoints.begin(), checkpoints.end());
        checkpoints.erase(std::unique(checkpoints.begin(), checkpoints.end()), checkpoints.end());
        for (const int frame : checkpoints)
            flux << scenario.name << ',' << frame << ',' << f.timeOfFrame(frame) << ','
                 << f.flux[static_cast<size_t>(frame)] << '\n';
    }
    frames.close();
    events.close();
    flux.close();
    REQUIRE(frames.good());
    REQUIRE(events.good());
    REQUIRE(flux.good());
}
} // namespace

TEST_CASE("Equalizer reproduces its onset-vector baseline", "[contract]")
{
    const auto scenarios = loadScenarios();
    REQUIRE(scenarios.size() >= 6);
    if (const char* write = std::getenv("BEAT_WRITE_ONSET_VECTORS");
        write != nullptr && std::string_view(write) == "1")
    {
        writeGoldens(scenarios);
        SKIP("Regenerated the Equalizer onset-vector baseline; review the CSV diff");
    }

    const auto frames = readCsv("frames-equalizer.csv", framesHeader, 4);
    const auto events = readCsv("events-equalizer.csv", eventsHeader, 3);
    const auto flux = readCsv("flux-equalizer.csv", fluxHeader, 4);
    REQUIRE(frames.size() == scenarios.size());
    auto expectedPeak = events.begin();
    auto checkpoint = flux.begin();
    for (size_t index = 0; index < scenarios.size(); ++index)
    {
        const auto& scenario = scenarios[index];
        CAPTURE(scenario.name, scenario.rate);
        const auto observed = observe(scenario);
        const auto& f = observed.features;
        const size_t matches = countMatches(scenario, observed);
        INFO(
            "precision: " << matches << '/' << observed.peaks.size() << ", recall: " << matches
                          << '/' << scenario.hits.size()
        );

        REQUIRE(frames[index][0] == scenario.name);
        CHECK(f.numFrames == std::stoi(frames[index][1]));
        CHECK(f.hopSamples == std::stoi(frames[index][2]));
        CHECK(f.windowSamples == std::stoi(frames[index][3]));
        REQUIRE(f.flux.size() == static_cast<size_t>(f.numFrames));

        for (const auto& peak : observed.peaks)
        {
            REQUIRE(expectedPeak != events.end());
            REQUIRE((*expectedPeak)[0] == scenario.name);
            CHECK(peak.frame == std::stoi((*expectedPeak)[1]));
            CHECK(f.timeOfFrame(peak.frame) == std::stod((*expectedPeak)[2]));
            ++expectedPeak;
        }
        if (expectedPeak != events.end())
            CHECK((*expectedPeak)[0] != scenario.name);

        REQUIRE(checkpoint != flux.end());
        REQUIRE((*checkpoint)[0] == scenario.name);
        for (; checkpoint != flux.end() && (*checkpoint)[0] == scenario.name; ++checkpoint)
        {
            const int frame = std::stoi((*checkpoint)[1]);
            CAPTURE(frame);
            REQUIRE(frame >= 0);
            REQUIRE(frame < f.numFrames);
            CHECK(f.timeOfFrame(frame) == std::stod((*checkpoint)[2]));
            const float expected = std::stof((*checkpoint)[3]);
            CHECK(
                f.flux[static_cast<size_t>(frame)] ==
                Catch::Approx(expected).margin(1.0e-4).epsilon(1.0e-5)
            );
        }
    }
    CHECK(expectedPeak == events.end());
    CHECK(checkpoint == flux.end());
}
