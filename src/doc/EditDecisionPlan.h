#pragma once

#include "doc/EditRegionPlan.h"
#include "dsp/EditJoinActivity.h"

namespace beat::doc
{

enum class EditMethod
{
    unmeasured,
    blocked,
    glide,
    crossfade,
    wsolaNeeded
};

struct EditDecision
{
    EditRegion region;
    EditMethod method = EditMethod::unmeasured;
    int comparedChannels = 0;
    double maxDelayChangeSamples = 0.0;
    double requiredSlew = 0.0;
    EditJoinActivity joinActivity = EditJoinActivity::unmeasured;
};

struct EditDecisionAudio
{
    const float* const* channels = nullptr;
    int numChannels = 0;
    int numSamples = 0;
    SamplePos firstSample = 0.0;
};

// Diagnostics for the document's full applied delays. Does not select a renderer.
std::vector<EditDecision>
buildEditDecisions(const Document& document, const EditDecisionAudio& audio = {});

} // namespace beat::doc
