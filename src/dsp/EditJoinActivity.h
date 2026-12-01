#pragma once

#include <span>

namespace beat
{

enum class EditJoinActivity
{
    unmeasured,
    quiet,
    active
};

// A join is quiet relative to both surrounding attacks on this microphone.
EditJoinActivity measureEditJoin(
    std::span<const float> join,
    std::span<const float> previousAttack,
    std::span<const float> nextAttack
);

} // namespace beat
