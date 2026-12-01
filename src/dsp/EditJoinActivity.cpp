#include "EditJoinActivity.h"

#include "Constants.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace beat
{

namespace
{
std::optional<float> peakOf(std::span<const float> samples)
{
    if (samples.empty())
        return std::nullopt;

    float peak = 0.0f;
    for (const float sample : samples)
    {
        if (!std::isfinite(sample))
            return std::nullopt;
        peak = std::max(peak, std::abs(sample));
    }
    return peak;
}
} // namespace

EditJoinActivity measureEditJoin(
    std::span<const float> join,
    std::span<const float> previousAttack,
    std::span<const float> nextAttack
)
{
    const auto peak = peakOf(join);
    const auto previous = peakOf(previousAttack);
    const auto next = peakOf(nextAttack);
    if (!peak || !previous || !next)
        return EditJoinActivity::unmeasured;

    const float relativeLimit = std::pow(10.0f, -kEditQuietJoinMarginDb / 20.0f);
    return *peak <= relativeLimit * std::min(*previous, *next) ? EditJoinActivity::quiet
                                                               : EditJoinActivity::active;
}

} // namespace beat
