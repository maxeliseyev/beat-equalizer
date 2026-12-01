#include "doc/EditDecisionPlan.h"

#include "doc/Document.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>

namespace beat::doc
{

namespace
{
std::optional<double>
appliedDelay(const DelayField& field, EventId event, int channel, double maxDelay)
{
    if (!field.has(event, channel))
        return std::nullopt;

    const double delay = field.applied(event, channel);
    if (!std::isfinite(field.raw(event, channel)) || !std::isfinite(delay))
        return std::nullopt;

    return std::clamp(delay, 0.0, maxDelay);
}

std::span<const float> samplesIn(const EditDecisionAudio& audio, int channel, Interval range)
{
    if (audio.channels[channel] == nullptr || range.empty())
        return {};

    const double first = std::floor(range.start - audio.firstSample);
    const double last = std::ceil(range.end - audio.firstSample);
    if (!std::isfinite(first) || !std::isfinite(last) || first < 0.0 || last > audio.numSamples)
        return {};

    return {audio.channels[channel] + static_cast<int>(first), static_cast<size_t>(last - first)};
}

EditJoinActivity joinActivity(
    const EditDecisionAudio& audio,
    const EditRegion& region,
    int channels,
    const std::array<double, kMaxChannels>& lookback
)
{
    if (audio.channels == nullptr || audio.numChannels != channels || audio.numSamples <= 0)
        return EditJoinActivity::unmeasured;

    auto activity = EditJoinActivity::quiet;
    for (int ch = 0; ch < channels; ++ch)
    {
        // Both delay taps read back in time; include the interpolation stencil, too.
        constexpr int interpolationGuard = kInterpolatorLatencySamples + (kLagrangeOrder + 1) / 2;
        auto inputJoin = region.join;
        inputJoin.start -= lookback[static_cast<size_t>(ch)] + interpolationGuard;
        const auto channel = measureEditJoin(
            samplesIn(audio, ch, inputJoin),
            samplesIn(audio, ch, region.previousProtected),
            samplesIn(audio, ch, region.nextProtected)
        );
        if (channel == EditJoinActivity::active)
            return channel;
        if (channel == EditJoinActivity::unmeasured)
            activity = channel;
    }
    return activity;
}

EditDecision decide(
    const EditRegion& region,
    const DelayField& field,
    const EditDecisionAudio& audio,
    int channels,
    double maxDelay
)
{
    EditDecision result{region};
    if (region.status == EditRegionStatus::missingProtectedZone ||
        !std::isfinite(region.warpBudgetSamples))
        return result;

    if (region.status == EditRegionStatus::protectedZonesOverlap)
    {
        result.method = EditMethod::blocked;
        return result;
    }

    std::array<double, kMaxChannels> lookback;
    lookback.fill(maxDelay);
    for (int ch = 0; ch < channels; ++ch)
    {
        const auto from = appliedDelay(field, region.previousEvent, ch, maxDelay);
        const auto to = appliedDelay(field, region.nextEvent, ch, maxDelay);
        if (!from || !to)
            continue;

        ++result.comparedChannels;
        result.maxDelayChangeSamples =
            std::max(result.maxDelayChangeSamples, std::abs(*to - *from));
        lookback[static_cast<size_t>(ch)] = std::max(*from, *to);
    }
    if (result.comparedChannels < kMinChannels)
        return result;

    result.requiredSlew = result.maxDelayChangeSamples / region.warpBudgetSamples;
    if (result.requiredSlew <= kGlideMaxSlew)
        result.method = EditMethod::glide;
    else if (region.status != EditRegionStatus::ready || !region.canCrossfade())
        result.method = EditMethod::blocked;
    else
    {
        result.joinActivity = joinActivity(audio, region, channels, lookback);
        if (result.joinActivity == EditJoinActivity::quiet)
            result.method = EditMethod::crossfade;
        else if (result.joinActivity == EditJoinActivity::active)
            result.method = region.canWarpDecay() ? EditMethod::wsolaNeeded : EditMethod::blocked;
    }
    return result;
}
} // namespace

std::vector<EditDecision>
buildEditDecisions(const Document& document, const EditDecisionAudio& audio)
{
    const double rate = document.sampleRate();
    if (!std::isfinite(rate) || rate <= 0.0)
        return {};

    const auto regions = buildEditRegionPlan(document);
    std::vector<EditDecision> decisions;
    decisions.reserve(regions.size());
    for (const auto& region : regions)
        decisions.push_back(decide(
            region, document.delays(), audio, document.channelCount(), 0.001 * rate * kMaxDelayMs
        ));
    return decisions;
}

} // namespace beat::doc
