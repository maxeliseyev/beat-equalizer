#include "doc/SidecarSerializer.h"
#include "doc/DelayField.h"
#include "doc/EditDecisionPlan.h"
#include "doc/EditRegionPlan.h"
#include "doc/Event.h"
#include "doc/FeatureCache.h"
#include "doc/FileHash.h"
#include "doc/Ids.h"
#include "doc/Source.h"
#include "dsp/Constants.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace beat::doc
{

namespace
{

// ---------- Константы схемы ----------

constexpr const char* kFormat = "beat-equalizer-project";
constexpr int kSchemaVersion = 1;
constexpr int kRecipeVersion = 1;

constexpr std::size_t kMaxChannelsV1 = static_cast<std::size_t>(kMaxChannels);
constexpr std::int64_t kMaxSafeInt = 9007199254740991LL; // 2^53 - 1

// ---------- Вспомогательные функции ----------

inline bool isFiniteNumber(double v)
{
    return std::isfinite(v) && v <= static_cast<double>(kMaxSafeInt) &&
           v >= -static_cast<double>(kMaxSafeInt);
}

inline bool isFiniteNumber(float v)
{
    return std::isfinite(v);
}

inline bool validId(int64_t id)
{
    return id >= 0 && id <= std::numeric_limits<int32_t>::max() - 1;
}

inline bool validNextId(int64_t id)
{
    return id >= 0 && id <= std::numeric_limits<int32_t>::max();
}

inline bool validChannelIndex(int ch)
{
    return ch >= 0 && ch < kMaxChannels;
}

inline bool validSampleRate(double sr)
{
    return sr > 0.0 && std::isfinite(sr);
}

inline bool validPositiveInt(int64_t v)
{
    return v >= 1 && v <= std::numeric_limits<int32_t>::max();
}

inline bool validSafeInt(int64_t v)
{
    return v >= 0 && v <= kMaxSafeInt;
}

inline juce::String readString(const juce::var& v, const char* field, std::string& out)
{
    if (!v.isString())
        return juce::String(field) + ": expected string";
    out = v.toString().toStdString();
    return {};
}

inline juce::String readInt(const juce::var& v, const char* field, int64_t& out,
                            int64_t min, int64_t max)
{
    if (!v.isInt() && !v.isInt64())
        return juce::String(field) + ": expected integer";
    int64_t val = static_cast<int64_t>(v);
    if (val < min || val > max)
        return juce::String(field) + ": out of range [" + juce::String(min) + ", " + juce::String(max) + "]";
    out = val;
    return {};
}

inline juce::String readDouble(const juce::var& v, const char* field, double& out,
                               double min = -std::numeric_limits<double>::infinity(),
                               double max = std::numeric_limits<double>::infinity())
{
    if (!v.isDouble() && !v.isInt() && !v.isInt64())
        return juce::String(field) + ": expected number";
    double val = static_cast<double>(v);
    if (!std::isfinite(val) || val < min || val > max)
        return juce::String(field) + ": out of range";
    out = val;
    return {};
}

inline juce::String readBool(const juce::var& v, const char* field, bool& out)
{
    if (!v.isBool())
        return juce::String(field) + ": expected boolean";
    out = static_cast<bool>(v);
    return {};
}

inline juce::String readEnum(const juce::var& v, const char* field,
                             const std::vector<std::string>& allowed,
                             std::string& out)
{
    auto err = readString(v, field, out);
    if (!err.isEmpty())
        return err;
    if (std::find(allowed.begin(), allowed.end(), out) == allowed.end())
        return juce::String(field) + ": invalid enum value '" + juce::String(out) + "'";
    return {};
}

juce::String validateFingerprint(const juce::var& obj)
{
    if (!obj.isObject())
        return "fingerprint: expected object";
    auto alg = obj.getProperty("algorithm", juce::var());
    auto digest = obj.getProperty("digest", juce::var());
    auto size = obj.getProperty("sizeBytes", juce::var());
    std::string algStr;
    if (auto e = readEnum(alg, "algorithm", {"sha256"}, algStr); !e.isEmpty()) return e;
    std::string d;
    if (auto e = readString(digest, "digest", d); !e.isEmpty()) return e;
    if (d.size() != 64 || d.find_first_not_of("0123456789abcdef") != std::string::npos)
        return "fingerprint.digest: invalid sha256 hex";
    int64_t sz;
    if (auto e = readInt(size, "sizeBytes", sz, 1, std::numeric_limits<int64_t>::max()); !e.isEmpty()) return e;
    return {};
}

juce::String validateRelativePath(const juce::var& v, std::string& outPath)
{
    if (auto e = readString(v, "path", outPath); !e.isEmpty()) return e;
    if (outPath.empty())
        return "path: empty";
    // No leading / or \, no drive letter, no control chars, no ..
    if (outPath[0] == '/' || outPath[0] == '\\')
        return "path: absolute paths not allowed";
    if (outPath.size() >= 2 && outPath[1] == ':')
        return "path: drive letters not allowed";
    if (outPath.find('\0') != std::string::npos)
        return "path: null bytes not allowed";
    for (char c : outPath)
    {
        if (static_cast<unsigned char>(c) < 0x20)
            return "path: control characters not allowed";
    }
    if (outPath.find("..") != std::string::npos)
    {
        // Allow only leading ../ segments
        size_t pos = 0;
        while (pos < outPath.size() && outPath.substr(pos, 3) == "../")
            pos += 3;
        if (pos != outPath.size() && pos != outPath.size() - 1)
            return "path: internal '..' not allowed";
    }
    return {};
}

juce::String writeObjectToFile(const juce::var& obj, const juce::File& file)
{
    juce::MemoryOutputStream mem;
    juce::JSON::writeToStream(mem, obj, true); // pretty print
    // Atomic write via temp file
    juce::File temp = file.getNonexistentSibling(true);
    temp = temp.getSiblingFile(temp.getFileName() + ".tmp");
    if (!temp.replaceWithData(mem.getData(), mem.getDataSize()))
        return "write temp file failed: " + temp.getFullPathName();
    if (!temp.moveFileTo(file))
        return "rename failed: " + temp.getFullPathName() + " -> " + file.getFullPathName();
    return {};
}

juce::String readObjectFromFile(juce::var& obj, const juce::File& file)
{
    if (!file.existsAsFile())
        return "sidecar file not found: " + file.getFullPathName();
    juce::String content = file.loadFileAsString();
    if (content.isEmpty())
        return "sidecar file is empty";
    obj = juce::JSON::parse(content);
    if (!obj.isObject())
        return "JSON root is not an object";
    return {};
}

// ---------- Сериализация (Document -> JSON) ----------

juce::var channelRoleToVar(ChannelRole role)
{
    switch (role)
    {
        case ChannelRole::close: return "close";
        case ChannelRole::overhead: return "overhead";
        case ChannelRole::room: return "room";
        case ChannelRole::hats: return "hats";
        default: return "unknown";
    }
}

juce::var polarityModeToVar(int role) // role хранит 0/1/2 как PolarityMode
{
    switch (role)
    {
        case 0: return "automatic";
        case 1: return "positive";
        case 2: return "invert";
        default: return "automatic";
    }
}

juce::var originToVar(Origin o)
{
    switch (o)
    {
        case Origin::detector: return "detector";
        case Origin::templateMatch: return "templateMatch";
        case Origin::model: return "model";
        case Origin::user: return "user";
        default: return "detector";
    }
}

juce::var hitKindToVar(HitKind k)
{
    switch (k)
    {
        case HitKind::kick: return "kick";
        case HitKind::snare: return "snare";
        case HitKind::tom: return "tom";
        case HitKind::hat: return "hat";
        case HitKind::ride: return "ride";
        case HitKind::crash: return "crash";
        default: return "unknown";
    }
}

juce::var editActionToVar(EditAction a)
{
    switch (a)
    {
        case EditAction::accepted: return "accepted";
        case EditAction::addedEvent: return "addedEvent";
        case EditAction::removedEvent: return "removedEvent";
        case EditAction::movedEvent: return "movedEvent";
        case EditAction::retyped: return "retyped";
        default: return "accepted";
    }
}

juce::var editVerdictToVar(EditVerdict v)
{
    switch (v)
    {
        case EditVerdict::none: return "none";
        case EditVerdict::detectorWasWrong: return "detectorWasWrong";
        case EditVerdict::leaveAlone: return "leaveAlone";
        case EditVerdict::artistic: return "artistic";
        default: return "none";
    }
}

juce::var editDecisionCandidateToVar(EditMethod m)
{
    switch (m)
    {
        case EditMethod::glide: return "glide";
        case EditMethod::crossfade: return "crossfade";
        case EditMethod::wsolaNeeded: return "wsolaNeeded";
        case EditMethod::blocked: return "blocked";
        case EditMethod::unmeasured: return "unmeasured";
        default: return "unmeasured";
    }
}

juce::var editRegionStatusToVar(EditRegionStatus s)
{
    switch (s)
    {
        case EditRegionStatus::ready: return "ready";
        case EditRegionStatus::crossfadeClamped: return "crossfadeClamped";
        case EditRegionStatus::protectedZonesOverlap: return "protectedZonesOverlap";
        case EditRegionStatus::missingProtectedZone: return "missingProtectedZone";
        default: return "ready";
    }
}

juce::var renderModeToVar(int mode) // 0=static, 1=glide, 2=crossfade
{
    switch (mode)
    {
        case 0: return "static";
        case 1: return "glide";
        case 2: return "crossfade";
        default: return "static";
    }
}

juce::String serialize(const Document& doc, juce::var& outRoot)
{
    juce::DynamicObject::Ptr root = new juce::DynamicObject();
    root->setProperty("format", kFormat);
    root->setProperty("schemaVersion", kSchemaVersion);

    // session
    {
        juce::DynamicObject::Ptr s = new juce::DynamicObject();
        s->setProperty("sampleRateHz", doc.sampleRate());
        int64_t sessionLength = 0;
        for (const auto& src : doc.sources())
            if (src.numSamples > sessionLength)
                sessionLength = src.numSamples;
        if (sessionLength <= 0)
            sessionLength = 1;
        s->setProperty("lengthSamples", sessionLength);
        s->setProperty("nextSourceId", static_cast<int64_t>(doc.nextSourceId()));
        s->setProperty("nextEventId", static_cast<int64_t>(doc.nextEventId()));
        s->setProperty("nextEditSequence", doc.log().nextSequence());
        root->setProperty("session", s.get());
    }

    // sources
    {
        juce::var arr = juce::var(juce::Array<juce::var>());
        for (const auto& src : doc.sources())
        {
            juce::DynamicObject::Ptr o = new juce::DynamicObject();
            o->setProperty("id", static_cast<int64_t>(src.id));
            o->setProperty("path", juce::String(src.path));
            o->setProperty("name", juce::String(src.name));
            o->setProperty("sampleRateHz", src.sampleRate);
            o->setProperty("channelCount", src.numChannels);
            o->setProperty("lengthSamples", src.numSamples);
            o->setProperty("sessionOffsetSamples", 0); // v1 requires 0
            juce::DynamicObject::Ptr fp = new juce::DynamicObject();
            fp->setProperty("algorithm", "sha256");
            fp->setProperty("digest", juce::String(src.fingerprint.empty() ? "0" : src.fingerprint));
            fp->setProperty("sizeBytes", src.fingerprintSize);
            o->setProperty("fingerprint", fp.get());
            arr.append(o.get());
        }
        root->setProperty("sources", arr);
    }

    // channels
    {
        juce::var arr = juce::var(juce::Array<juce::var>());
        for (int i = 0; i < doc.channelCount(); ++i)
        {
            if (auto* ch = doc.channel(i))
            {
                juce::DynamicObject::Ptr o = new juce::DynamicObject();
                o->setProperty("index", ch->index);
                o->setProperty("sourceId", static_cast<int64_t>(ch->source));
                o->setProperty("sourceChannel", ch->sourceChannel);
                o->setProperty("name", juce::String(ch->name));
                o->setProperty("role", channelRoleToVar(ch->role));
                arr.append(o.get());
            }
        }
        root->setProperty("channels", arr);
    }

    // analysis
    {
        if (doc.detectorStamp().name.empty())
        {
            root->setProperty("analysis", juce::var());
        }
        else
        {
            juce::DynamicObject::Ptr a = new juce::DynamicObject();
            juce::DynamicObject::Ptr d = new juce::DynamicObject();
            d->setProperty("name", juce::String(doc.detectorStamp().name));
            d->setProperty("version", juce::String(doc.detectorStamp().version));
            d->setProperty("parameters", juce::String(doc.detectorStamp().parameters));
            a->setProperty("detector", d.get());
            a->setProperty("referenceChannel", 0);
            a->setProperty("fromSample", 0);
            a->setProperty("lengthSamples", 0);
            root->setProperty("analysis", a.get());
        }
    }

    // events
    {
        juce::var arr = juce::var(juce::Array<juce::var>());
        for (const auto& ev : doc.events())
        {
            juce::DynamicObject::Ptr o = new juce::DynamicObject();
            o->setProperty("id", static_cast<int64_t>(ev.id));
            o->setProperty("timeSamples", ev.timeSamples);
            o->setProperty("referenceChannel", ev.referenceChannel);
            o->setProperty("kind", hitKindToVar(ev.kind));
            o->setProperty("confidence", ev.confidence);
            o->setProperty("origin", originToVar(ev.origin));

            juce::var obsArr = juce::var(juce::Array<juce::var>());
            for (int ch = 0; ch < doc.channelCount(); ++ch)
            {
                const auto& obs = ev.channels[static_cast<size_t>(ch)];
                if (!obs.present)
                    continue;
                juce::DynamicObject::Ptr ob = new juce::DynamicObject();
                ob->setProperty("channel", ch);
                ob->setProperty("arrivalSamples", obs.arrivalSamples);
                ob->setProperty("perceptualAttackSamples", obs.perceptualAttackSamples);
                ob->setProperty("attackEndSamples", obs.attackEndSamples);
                ob->setProperty("usefulEndSamples", obs.usefulEndSamples);
                ob->setProperty("decayDbPerSecond", obs.decayDbPerSecond);
                ob->setProperty("confidence", obs.confidence);
                ob->setProperty("origin", originToVar(obs.origin));
                obsArr.append(ob.get());
            }
            o->setProperty("observations", obsArr);

            juce::var energyArr = juce::var(juce::Array<juce::var>());
            for (int ch = 0; ch < doc.channelCount(); ++ch)
                energyArr.append(ev.energy[static_cast<size_t>(ch)]);
            o->setProperty("energy", energyArr);

            arr.append(o.get());
        }
        root->setProperty("events", arr);
    }

    // features
    {
        juce::var arr = juce::var(juce::Array<juce::var>());
        for (const auto& entry : doc.features().entriesForSerialization())
        {
            const auto& key = entry.first;
            const auto& feat = entry.second;
            SourceId sid = std::get<0>(key);
            int ch = std::get<1>(key);
            FeatureKind kind = std::get<2>(key);
            int variant = std::get<3>(key);

            juce::DynamicObject::Ptr o = new juce::DynamicObject();
            o->setProperty("sourceId", static_cast<int64_t>(sid));
            o->setProperty("sourceChannel", ch);
            std::string kindStr;
            switch (kind)
            {
                case FeatureKind::envelope: kindStr = "envelope"; break;
                case FeatureKind::bandEnvelope: kindStr = "bandEnvelope"; break;
                case FeatureKind::spectralFlux: kindStr = "spectralFlux"; break;
                case FeatureKind::noiseFloor: kindStr = "noiseFloor"; break;
            }
            o->setProperty("kind", juce::String(kindStr));
            o->setProperty("variant", variant);
            o->setProperty("firstSampleOffset", feat.firstSampleOffset);
            o->setProperty("hopSamples", feat.hopSamples);
            juce::var vals = juce::var(juce::Array<juce::var>());
            for (float v : feat.data)
                vals.append(v);
            o->setProperty("values", vals);
            arr.append(o.get());
        }
        root->setProperty("features", arr);
    }

    // delays
    {
        juce::DynamicObject::Ptr d = new juce::DynamicObject();
        juce::var returns = juce::var(juce::Array<juce::var>());
        for (int ch = 0; ch < doc.channelCount(); ++ch)
            returns.append(doc.delays().returnFactor(ch));
        d->setProperty("returnFactors", returns);

        juce::var rows = juce::var(juce::Array<juce::var>());
        for (const auto& [eid, row] : doc.delays().rowsForSerialization())
        {
            juce::DynamicObject::Ptr r = new juce::DynamicObject();
            r->setProperty("eventId", static_cast<int64_t>(eid));
            juce::var tdoa = juce::var(juce::Array<juce::var>());
            for (int ch = 0; ch < doc.channelCount(); ++ch)
            {
                if (row.valid[static_cast<size_t>(ch)])
                    tdoa.append(row.tdoa[static_cast<size_t>(ch)]);
                else
                    tdoa.append(juce::var());
            }
            r->setProperty("rawTdoaSamples", tdoa);
            rows.append(r.get());
        }
        d->setProperty("rows", rows);
        root->setProperty("delays", d.get());
    }

    // editRegions
    {
        juce::var arr = juce::var(juce::Array<juce::var>());
        auto regions = buildEditRegionPlan(doc);
        for (const auto& region : regions)
        {
            juce::DynamicObject::Ptr r = new juce::DynamicObject();
            r->setProperty("previousEventId", static_cast<int64_t>(region.previousEvent));
            r->setProperty("nextEventId", static_cast<int64_t>(region.nextEvent));
            auto writeInterval = [](const Interval& iv) -> juce::var {
                if (iv.empty())
                    return juce::var();
                juce::DynamicObject::Ptr o = new juce::DynamicObject();
                o->setProperty("startSample", iv.start);
                o->setProperty("endSample", iv.end);
                return o.get();
            };
            r->setProperty("previousProtected", writeInterval(region.previousProtected));
            r->setProperty("nextProtected", writeInterval(region.nextProtected));
            r->setProperty("body", writeInterval(region.body));
            r->setProperty("join", writeInterval(region.join));
            r->setProperty("warpBudgetSamples", region.warpBudgetSamples);
            r->setProperty("requestedCrossfadeSamples", region.requestedCrossfadeSamples);
            r->setProperty("status", editRegionStatusToVar(region.status));
            arr.append(r.get());
        }
        root->setProperty("editRegions", arr);
    }

    // editDecisions
    {
        juce::var arr = juce::var(juce::Array<juce::var>());
        auto decisions = buildEditDecisions(doc);
        for (const auto& dec : decisions)
        {
            juce::DynamicObject::Ptr d = new juce::DynamicObject();
            d->setProperty("previousEventId", static_cast<int64_t>(dec.region.previousEvent));
            d->setProperty("nextEventId", static_cast<int64_t>(dec.region.nextEvent));
            d->setProperty("candidate", editDecisionCandidateToVar(dec.method));
            d->setProperty("comparedChannels", dec.comparedChannels);
            d->setProperty("maxDelayChangeSamples", dec.maxDelayChangeSamples);
            d->setProperty("requiredSlew", dec.requiredSlew);
            std::string jaStr;
            switch (dec.joinActivity)
            {
                case EditJoinActivity::quiet: jaStr = "quiet"; break;
                case EditJoinActivity::active: jaStr = "active"; break;
                case EditJoinActivity::unmeasured: jaStr = "unmeasured"; break;
            }
            d->setProperty("joinActivity", juce::String(jaStr));
            arr.append(d.get());
        }
        root->setProperty("editDecisions", arr);
    }

    // editLog
    {
        juce::var arr = juce::var(juce::Array<juce::var>());
        for (const auto& entry : doc.log().entries())
        {
            juce::DynamicObject::Ptr o = new juce::DynamicObject();
            o->setProperty("sequence", entry.sequence);
            o->setProperty("eventId", entry.event == kInvalidId ? -1 : static_cast<int64_t>(entry.event));
            if (entry.channel < 0)
                o->setProperty("channel", juce::var());
            else
                o->setProperty("channel", entry.channel);
            o->setProperty("action", editActionToVar(entry.action));
            o->setProperty("verdict", editVerdictToVar(entry.verdict));
            o->setProperty("proposedTimeSamples", entry.proposedTimeSamples);
            o->setProperty("userTimeSamples", entry.userTimeSamples == 0.0 ? juce::var() : juce::var(entry.userTimeSamples));
            o->setProperty("proposedConfidence", entry.proposedConfidence == 0.0f ? juce::var() : juce::var(entry.proposedConfidence));
            o->setProperty("proposedKind", entry.proposedKind == HitKind::unknown ? juce::var() : hitKindToVar(entry.proposedKind));
            o->setProperty("userKind", entry.userKind == HitKind::unknown ? juce::var() : hitKindToVar(entry.userKind));
            o->setProperty("detector", juce::String(entry.detector));
            arr.append(o.get());
        }
        root->setProperty("editLog", arr);
    }

    // render
    {
        juce::DynamicObject::Ptr r = new juce::DynamicObject();
        r->setProperty("recipeVersion", kRecipeVersion);
        int mode = 0; // static
        r->setProperty("mode", renderModeToVar(mode));
        r->setProperty("glideStrength", 1.0);

        juce::var chans = juce::var(juce::Array<juce::var>());
        for (int ch = 0; ch < doc.channelCount(); ++ch)
        {
            juce::DynamicObject::Ptr c = new juce::DynamicObject();
            c->setProperty("enabled", true);
            c->setProperty("delayMs", 0.0);
            c->setProperty("polarity", "automatic");
            c->setProperty("rotatorHz", kDefaultRotatorHz);
            c->setProperty("rotatorAmount", 0.0);
            chans.append(c.get());
        }
        r->setProperty("channels", chans);
        root->setProperty("render", r.get());
    }

    outRoot = root.get();
    return {};
}

// ---------- Десериализация (JSON -> Document) ----------

ChannelRole varToChannelRole(const std::string& s)
{
    if (s == "close") return ChannelRole::close;
    if (s == "overhead") return ChannelRole::overhead;
    if (s == "room") return ChannelRole::room;
    if (s == "hats") return ChannelRole::hats;
    return ChannelRole::unknown;
}

Origin varToOrigin(const std::string& s)
{
    if (s == "detector") return Origin::detector;
    if (s == "templateMatch") return Origin::templateMatch;
    if (s == "model") return Origin::model;
    if (s == "user") return Origin::user;
    return Origin::detector;
}

HitKind varToHitKind(const std::string& s)
{
    if (s == "kick") return HitKind::kick;
    if (s == "snare") return HitKind::snare;
    if (s == "tom") return HitKind::tom;
    if (s == "hat") return HitKind::hat;
    if (s == "ride") return HitKind::ride;
    if (s == "crash") return HitKind::crash;
    return HitKind::unknown;
}

EditAction varToEditAction(const std::string& s)
{
    if (s == "accepted") return EditAction::accepted;
    if (s == "addedEvent") return EditAction::addedEvent;
    if (s == "removedEvent") return EditAction::removedEvent;
    if (s == "movedEvent") return EditAction::movedEvent;
    if (s == "retyped") return EditAction::retyped;
    return EditAction::accepted;
}

EditVerdict varToEditVerdict(const std::string& s)
{
    if (s == "none") return EditVerdict::none;
    if (s == "detectorWasWrong") return EditVerdict::detectorWasWrong;
    if (s == "leaveAlone") return EditVerdict::leaveAlone;
    if (s == "artistic") return EditVerdict::artistic;
    return EditVerdict::none;
}

EditMethod varToEditMethod(const std::string& s)
{
    if (s == "glide") return EditMethod::glide;
    if (s == "crossfade") return EditMethod::crossfade;
    if (s == "wsolaNeeded") return EditMethod::wsolaNeeded;
    if (s == "blocked") return EditMethod::blocked;
    if (s == "unmeasured") return EditMethod::unmeasured;
    return EditMethod::unmeasured;
}

EditRegionStatus varToRegionStatus(const std::string& s)
{
    if (s == "ready") return EditRegionStatus::ready;
    if (s == "crossfadeClamped") return EditRegionStatus::crossfadeClamped;
    if (s == "protectedZonesOverlap") return EditRegionStatus::protectedZonesOverlap;
    if (s == "missingProtectedZone") return EditRegionStatus::missingProtectedZone;
    return EditRegionStatus::ready;
}

int varToPolarityMode(const std::string& s)
{
    if (s == "automatic") return 0;
    if (s == "positive") return 1;
    if (s == "invert") return 2;
    return 0;
}

int varToRenderMode(const std::string& s)
{
    if (s == "static") return 0;
    if (s == "glide") return 1;
    if (s == "crossfade") return 2;
    return 0;
}

juce::String deserialize(const juce::var& root, Document& doc)
{
    if (!root.isObject())
        return "root is not an object";

    // format
    auto fmt = root.getProperty("format", juce::var());
    if (!fmt.isString() || fmt.toString() != kFormat)
        return "format must be 'beat-equalizer-project'";

    // schemaVersion
    int64_t ver;
    if (auto e = readInt(root.getProperty("schemaVersion", juce::var()), "schemaVersion", ver, 1, 1); !e.isEmpty())
        return e;

    // session
    auto session = root.getProperty("session", juce::var());
    if (!session.isObject())
        return "session: expected object";
    double sampleRate;
    if (auto e = readDouble(session.getProperty("sampleRateHz", juce::var()), "sampleRateHz", sampleRate, 1.0, 1000000.0); !e.isEmpty()) return e;
    int64_t lengthSamples;
    if (auto e = readInt(session.getProperty("lengthSamples", juce::var()), "lengthSamples", lengthSamples, 1, std::numeric_limits<int32_t>::max()); !e.isEmpty()) return e;
    int64_t nextSourceId, nextEventId, nextEditSequence;
    if (auto e = readInt(session.getProperty("nextSourceId", juce::var()), "nextSourceId", nextSourceId, 0, std::numeric_limits<int32_t>::max()); !e.isEmpty()) return e;
    if (auto e = readInt(session.getProperty("nextEventId", juce::var()), "nextEventId", nextEventId, 0, std::numeric_limits<int32_t>::max()); !e.isEmpty()) return e;
    if (auto e = readInt(session.getProperty("nextEditSequence", juce::var()), "nextEditSequence", nextEditSequence, 1, std::numeric_limits<int32_t>::max()); !e.isEmpty()) return e;

    // sources
    auto sources = root.getProperty("sources", juce::var());
    if (!sources.isArray())
        return "sources: expected array";
    if (sources.size() < 1 || sources.size() > kMaxChannelsV1)
        return "sources: count out of range 1..24";

    std::map<SourceId, int> sourceIndexById;
    for (size_t i = 0; i < sources.size(); ++i)
    {
        auto src = sources[i];
        if (!src.isObject())
            return "sources[" + juce::String(i) + "]: expected object";
        int64_t id;
        if (auto e = readInt(src.getProperty("id", juce::var()), "id", id, 0, std::numeric_limits<int32_t>::max() - 1); !e.isEmpty()) return e;
        if (!validId(id))
            return "source id out of range";
        if (sourceIndexById.count(static_cast<SourceId>(id)))
            return "duplicate source id: " + juce::String(id);

        std::string path;
        if (auto e = validateRelativePath(src.getProperty("path", juce::var()), path); !e.isEmpty())
            return "sources[" + juce::String(i) + "]." + e;

        std::string name;
        if (auto e = readString(src.getProperty("name", juce::var()), "name", name); !e.isEmpty()) return e;

        double srcRate;
        if (auto e = readDouble(src.getProperty("sampleRateHz", juce::var()), "sampleRateHz", srcRate); !e.isEmpty()) return e;
        if (!validSampleRate(srcRate))
            return "invalid source sample rate";
        if (std::abs(srcRate - sampleRate) > 1e-6)
            return "source sample rate differs from session";

        int64_t chCount, lenSamples, offsetSamples;
        if (auto e = readInt(src.getProperty("channelCount", juce::var()), "channelCount", chCount, 1, 24); !e.isEmpty()) return e;
        if (auto e = readInt(src.getProperty("lengthSamples", juce::var()), "lengthSamples", lenSamples, 1, std::numeric_limits<int32_t>::max()); !e.isEmpty()) return e;
        if (auto e = readInt(src.getProperty("sessionOffsetSamples", juce::var()), "sessionOffsetSamples", offsetSamples, 0, 0); !e.isEmpty()) return e;

        if (auto e = validateFingerprint(src.getProperty("fingerprint", juce::var())); !e.isEmpty())
            return "sources[" + juce::String(i) + "]." + e;

        // Read fingerprint
        std::string fpDigest = "0";
        int64_t fpSize = 0;
        auto fp = src.getProperty("fingerprint", juce::var());
        if (fp.isObject())
        {
            std::string d;
            if (auto e = readString(fp.getProperty("digest", juce::var()), "digest", d); !e.isEmpty()) return e;
            fpDigest = d;
            int64_t sz;
            if (auto e = readInt(fp.getProperty("sizeBytes", juce::var()), "sizeBytes", sz, 1, std::numeric_limits<int64_t>::max()); !e.isEmpty()) return e;
            fpSize = sz;
        }

        Source s;
        s.id = static_cast<SourceId>(id);
        s.path = path;
        s.name = name;
        s.sampleRate = srcRate;
        s.numChannels = static_cast<int>(chCount);
        s.numSamples = lenSamples;
        s.sessionOffsetSamples = offsetSamples;
        s.fingerprint = fpDigest;
        s.fingerprintSize = fpSize;
        doc.addSource(std::move(s));
        sourceIndexById[static_cast<SourceId>(id)] = static_cast<int>(i);
    }

    // channels
    auto channels = root.getProperty("channels", juce::var());
    if (!channels.isArray())
        return "channels: expected array";
    if (channels.size() < 2 || channels.size() > kMaxChannelsV1)
        return "channels: count out of range 2..24";

    for (size_t i = 0; i < channels.size(); ++i)
    {
        auto ch = channels[i];
        if (!ch.isObject())
            return "channels[" + juce::String(i) + "]: expected object";
        int64_t index;
        if (auto e = readInt(ch.getProperty("index", juce::var()), "index", index, 0, 23); !e.isEmpty()) return e;
        if (index != static_cast<int64_t>(i))
            return "channels[" + juce::String(i) + "]: index must be dense from 0";

        int64_t sourceId;
        if (auto e = readInt(ch.getProperty("sourceId", juce::var()), "sourceId", sourceId, 0, std::numeric_limits<int32_t>::max() - 1); !e.isEmpty()) return e;
        if (!sourceIndexById.count(static_cast<SourceId>(sourceId)))
            return "channel references unknown source: " + juce::String(sourceId);

        int64_t sourceChannel;
        if (auto e = readInt(ch.getProperty("sourceChannel", juce::var()), "sourceChannel", sourceChannel, 0, 23); !e.isEmpty()) return e;
        if (sourceChannel >= doc.source(static_cast<SourceId>(sourceId))->numChannels)
            return "sourceChannel out of range";

        std::string name;
        if (auto e = readString(ch.getProperty("name", juce::var()), "name", name); !e.isEmpty()) return e;

        std::string roleStr;
        if (auto e = readEnum(ch.getProperty("role", juce::var()), "role",
                              {"unknown", "close", "overhead", "room", "hats"}, roleStr); !e.isEmpty()) return e;

        Channel c;
        c.index = static_cast<int>(index);
        c.source = static_cast<SourceId>(sourceId);
        c.sourceChannel = static_cast<int>(sourceChannel);
        c.name = name;
        c.role = varToChannelRole(roleStr);
        doc.addChannel(c);
    }

    // Check all sources are used
    for (const auto& [sid, idx] : sourceIndexById)
    {
        bool used = false;
        for (int ch = 0; ch < doc.channelCount(); ++ch)
            if (doc.channel(ch) && doc.channel(ch)->source == sid)
                used = true;
        if (!used)
            return "source not connected to any channel: " + juce::String(static_cast<int>(sid));
    }

    // analysis
    auto analysis = root.getProperty("analysis", juce::var());
    if (!analysis.isVoid() && analysis.isObject())
    {
        auto det = analysis.getProperty("detector", juce::var());
        if (det.isObject())
        {
            std::string name, version, params;
            if (auto e = readString(det.getProperty("name", juce::var()), "name", name); !e.isEmpty()) return e;
            if (auto e = readString(det.getProperty("version", juce::var()), "version", version); !e.isEmpty()) return e;
            if (auto e = readString(det.getProperty("parameters", juce::var()), "parameters", params); !e.isEmpty()) return e;
            doc.setDetectorStamp({name, version, params});
        }
    }
    else
    {
        doc.setDetectorStamp({"", "", ""});
    }

    // Set next counters before adding events
    doc.setNextSourceId(static_cast<SourceId>(nextSourceId));
    doc.setNextEventId(static_cast<EventId>(nextEventId));
    doc.log().setNextSequence(nextEditSequence);

    // events
    auto events = root.getProperty("events", juce::var());
    if (!events.isArray())
        return "events: expected array";

    double lastTime = -1.0;
    for (size_t i = 0; i < events.size(); ++i)
    {
        auto ev = events[i];
        if (!ev.isObject())
            return "events[" + juce::String(i) + "]: expected object";

        int64_t id;
        if (auto e = readInt(ev.getProperty("id", juce::var()), "id", id, 0, std::numeric_limits<int32_t>::max() - 1); !e.isEmpty()) return e;
        if (!validId(id))
            return "event id out of range";

        double time;
        if (auto e = readDouble(ev.getProperty("timeSamples", juce::var()), "timeSamples", time, 0.0, lengthSamples); !e.isEmpty()) return e;
        if (time < lastTime - 1e-9)
            return "events not chronological at index " + juce::String(i);
        lastTime = time;

        int64_t refCh;
        if (auto e = readInt(ev.getProperty("referenceChannel", juce::var()), "referenceChannel", refCh, 0, 23); !e.isEmpty()) return e;
        if (!validChannelIndex(static_cast<int>(refCh)))
            return "referenceChannel out of range";

        std::string kindStr, originStr;
        if (auto e = readEnum(ev.getProperty("kind", juce::var()), "kind",
                              {"unknown", "kick", "snare", "tom", "hat", "ride", "crash"}, kindStr); !e.isEmpty()) return e;
        if (auto e = readEnum(ev.getProperty("origin", juce::var()), "origin",
                              {"detector", "templateMatch", "model", "user"}, originStr); !e.isEmpty()) return e;

        double conf;
        if (auto e = readDouble(ev.getProperty("confidence", juce::var()), "confidence", conf, 0.0, 1.0); !e.isEmpty()) return e;

        Event e;
        e.id = static_cast<EventId>(id);
        e.timeSamples = time;
        e.referenceChannel = static_cast<int>(refCh);
        e.kind = varToHitKind(kindStr);
        e.confidence = static_cast<float>(conf);
        e.origin = varToOrigin(originStr);

        // observations
        auto obs = ev.getProperty("observations", juce::var());
        if (obs.isArray())
        {
            for (size_t j = 0; j < obs.size(); ++j)
            {
                auto ob = obs[j];
                if (!ob.isObject())
                    return "observations[" + juce::String(j) + "]: expected object";
                int64_t chIdx;
                if (auto er = readInt(ob.getProperty("channel", juce::var()), "channel", chIdx, 0, 23); !er.isEmpty()) return er;
                if (!validChannelIndex(static_cast<int>(chIdx)))
                    return "observation channel out of range";

                double arr, perc, atkEnd, useEnd, decay;
                if (auto er = readDouble(ob.getProperty("arrivalSamples", juce::var()), "arrivalSamples", arr, -kMaxSafeInt, kMaxSafeInt); !er.isEmpty()) return er;
                if (auto er = readDouble(ob.getProperty("perceptualAttackSamples", juce::var()), "perceptualAttackSamples", perc, -kMaxSafeInt, kMaxSafeInt); !er.isEmpty()) return er;
                if (auto er = readDouble(ob.getProperty("attackEndSamples", juce::var()), "attackEndSamples", atkEnd, -kMaxSafeInt, kMaxSafeInt); !er.isEmpty()) return er;
                if (auto er = readDouble(ob.getProperty("usefulEndSamples", juce::var()), "usefulEndSamples", useEnd, -kMaxSafeInt, kMaxSafeInt); !er.isEmpty()) return er;
                if (auto er = readDouble(ob.getProperty("decayDbPerSecond", juce::var()), "decayDbPerSecond", decay, -1e6, 1e6); !er.isEmpty()) return er;

                double obsConf;
                if (auto er = readDouble(ob.getProperty("confidence", juce::var()), "confidence", obsConf, 0.0, 1.0); !er.isEmpty()) return er;

                std::string obsOrigin;
                if (auto er = readEnum(ob.getProperty("origin", juce::var()), "origin",
                                       {"detector", "templateMatch", "model", "user"}, obsOrigin); !er.isEmpty()) return er;

                e.channels[static_cast<size_t>(chIdx)].present = true;
                e.channels[static_cast<size_t>(chIdx)].arrivalSamples = arr;
                e.channels[static_cast<size_t>(chIdx)].perceptualAttackSamples = perc;
                e.channels[static_cast<size_t>(chIdx)].attackEndSamples = atkEnd;
                e.channels[static_cast<size_t>(chIdx)].usefulEndSamples = useEnd;
                e.channels[static_cast<size_t>(chIdx)].decayDbPerSecond = static_cast<float>(decay);
                e.channels[static_cast<size_t>(chIdx)].confidence = static_cast<float>(obsConf);
                e.channels[static_cast<size_t>(chIdx)].origin = varToOrigin(obsOrigin);
            }
        }

        // energy
        auto energy = ev.getProperty("energy", juce::var());
        if (energy.isArray())
        {
            if (energy.size() != static_cast<size_t>(doc.channelCount()))
                return "energy width mismatch at event " + juce::String(id);
            for (size_t ch = 0; ch < energy.size(); ++ch)
            {
                double val;
                if (auto er = readDouble(energy[ch], "energy", val, 0.0, 1.0); !er.isEmpty()) return er;
                e.energy[ch] = static_cast<float>(val);
            }
        }

        doc.addEventWithId(e);
    }

    // features
    auto features = root.getProperty("features", juce::var());
    if (features.isArray())
    {
        for (size_t i = 0; i < features.size(); ++i)
        {
            auto feat = features[i];
            if (!feat.isObject())
                return "features[" + juce::String(i) + "]: expected object";

            int64_t sourceId, sourceChannel, variant;
            if (auto e = readInt(feat.getProperty("sourceId", juce::var()), "sourceId", sourceId, 0, std::numeric_limits<int32_t>::max() - 1); !e.isEmpty()) return e;
            if (auto e = readInt(feat.getProperty("sourceChannel", juce::var()), "sourceChannel", sourceChannel, 0, 23); !e.isEmpty()) return e;
            if (auto e = readInt(feat.getProperty("variant", juce::var()), "variant", variant, 0, std::numeric_limits<int32_t>::max() - 1); !e.isEmpty()) return e;

            if (!sourceIndexById.count(static_cast<SourceId>(sourceId)))
                return "feature references unknown source: " + juce::String(sourceId);
            if (sourceChannel >= doc.source(static_cast<SourceId>(sourceId))->numChannels)
                return "feature sourceChannel out of range";

            std::string kindStr;
            if (auto e = readEnum(feat.getProperty("kind", juce::var()), "kind",
                                  {"envelope", "bandEnvelope", "spectralFlux", "noiseFloor"}, kindStr); !e.isEmpty()) return e;

            FeatureKind kind;
            if (kindStr == "envelope") kind = FeatureKind::envelope;
            else if (kindStr == "bandEnvelope") kind = FeatureKind::bandEnvelope;
            else if (kindStr == "spectralFlux") kind = FeatureKind::spectralFlux;
            else if (kindStr == "noiseFloor") kind = FeatureKind::noiseFloor;
            else return "invalid feature kind";

            double hop, firstOffset;
            if (auto e = readDouble(feat.getProperty("hopSamples", juce::var()), "hopSamples", hop, 1e-9, 1e9); !e.isEmpty()) return e;
            if (auto e = readDouble(feat.getProperty("firstSampleOffset", juce::var()), "firstSampleOffset", firstOffset, -kMaxSafeInt, kMaxSafeInt); !e.isEmpty()) return e;

            auto vals = feat.getProperty("values", juce::var());
            if (!vals.isArray() || vals.size() == 0)
                return "features[" + juce::String(i) + "].values: expected non-empty array";

            Feature f;
            f.hopSamples = hop;
            f.firstSampleOffset = firstOffset;
            f.data.reserve(vals.size());
            for (size_t v = 0; v < vals.size(); ++v)
            {
                double dv;
                if (auto e = readDouble(vals[v], "values", dv, 0.0, 1e9); !e.isEmpty()) return e;
                f.data.push_back(static_cast<float>(dv));
            }

            if (kind == FeatureKind::noiseFloor && f.data.size() != 1)
                return "noiseFloor must have exactly 1 value";

            if (kind != FeatureKind::bandEnvelope && variant != 0)
                return "variant must be 0 for non-bandEnvelope features";

            doc.features().put(static_cast<SourceId>(sourceId), static_cast<int>(sourceChannel), kind, static_cast<int>(variant), std::move(f));
        }
    }

    // delays
    auto delays = root.getProperty("delays", juce::var());
    if (delays.isObject())
    {
        auto returns = delays.getProperty("returnFactors", juce::var());
        if (returns.isArray() && returns.size() == static_cast<size_t>(doc.channelCount()))
        {
            for (size_t ch = 0; ch < returns.size(); ++ch)
            {
                double val;
                if (auto e = readDouble(returns[ch], "returnFactors", val, 0.0, 1.0); !e.isEmpty()) return e;
                doc.delays().setReturn(static_cast<int>(ch), static_cast<float>(val));
            }
        }

        auto rows = delays.getProperty("rows", juce::var());
        if (rows.isArray())
        {
            for (size_t i = 0; i < rows.size(); ++i)
            {
                auto row = rows[i];
                if (!row.isObject())
                    return "delays.rows[" + juce::String(i) + "]: expected object";

                int64_t eventId;
                if (auto e = readInt(row.getProperty("eventId", juce::var()), "eventId", eventId, 0, std::numeric_limits<int32_t>::max() - 1); !e.isEmpty()) return e;
                EventId eid = static_cast<EventId>(eventId);

                if (!doc.event(eid))
                    return "delay row references missing event: " + juce::String(eventId);

                auto tdoa = row.getProperty("rawTdoaSamples", juce::var());
                if (tdoa.isArray() && tdoa.size() == static_cast<size_t>(doc.channelCount()))
                {
                    for (size_t ch = 0; ch < tdoa.size(); ++ch)
                    {
                        auto val = tdoa[ch];
                        if (val.isVoid())
                            continue;
                        double v;
                        if (auto e = readDouble(val, "rawTdoaSamples", v, -kMaxSafeInt, kMaxSafeInt); !e.isEmpty()) return e;
                        doc.delays().setRaw(eid, static_cast<int>(ch), v);
                    }
                }
            }
        }
    }

    // editLog
    auto editLog = root.getProperty("editLog", juce::var());
    if (editLog.isArray())
    {
        for (size_t i = 0; i < editLog.size(); ++i)
        {
            auto entry = editLog[i];
            if (!entry.isObject())
                return "editLog[" + juce::String(i) + "]: expected object";

            std::int64_t seq;
            if (auto e = readInt(entry.getProperty("sequence", juce::var()), "sequence", seq, 1, std::numeric_limits<int32_t>::max()); !e.isEmpty()) return e;

            int64_t eventId;
            if (auto e = readInt(entry.getProperty("eventId", juce::var()), "eventId", eventId, -1, std::numeric_limits<int32_t>::max() - 1); !e.isEmpty()) return e;

            auto ch = entry.getProperty("channel", juce::var());
            int channel = -1;
            if (!ch.isVoid())
            {
                int64_t ch64 = 0;
                if (auto e = readInt(ch, "channel", ch64, 0, 23); !e.isEmpty()) return e;
                channel = static_cast<int>(ch64);
            }

            std::string actionStr, verdictStr;
            if (auto e = readEnum(entry.getProperty("action", juce::var()), "action",
                                  {"accepted", "addedEvent", "removedEvent", "movedEvent", "retyped"}, actionStr); !e.isEmpty()) return e;
            if (auto e = readEnum(entry.getProperty("verdict", juce::var()), "verdict",
                                  {"none", "detectorWasWrong", "leaveAlone", "artistic"}, verdictStr); !e.isEmpty()) return e;

            double proposedTime = 0.0, userTime = 0.0;
            if (auto e = readDouble(entry.getProperty("proposedTimeSamples", juce::var()), "proposedTimeSamples", proposedTime, -kMaxSafeInt, kMaxSafeInt); !e.isEmpty()) return e;
            auto userTimeVar = entry.getProperty("userTimeSamples", juce::var());
            if (!userTimeVar.isVoid())
            {
                if (auto e = readDouble(userTimeVar, "userTimeSamples", userTime, -kMaxSafeInt, kMaxSafeInt); !e.isEmpty()) return e;
            }

            float propConf = 0.0f;
            auto propConfVar = entry.getProperty("proposedConfidence", juce::var());
            if (!propConfVar.isVoid())
            {
                double pc;
                if (auto e = readDouble(propConfVar, "proposedConfidence", pc, 0.0, 1.0); !e.isEmpty()) return e;
                propConf = static_cast<float>(pc);
            }

            HitKind propKind = HitKind::unknown, userKind = HitKind::unknown;
            auto propKindVar = entry.getProperty("proposedKind", juce::var());
            if (!propKindVar.isVoid())
            {
                std::string ks;
                if (auto e = readEnum(propKindVar, "proposedKind",
                                      {"unknown", "kick", "snare", "tom", "hat", "ride", "crash"}, ks); !e.isEmpty()) return e;
                propKind = varToHitKind(ks);
            }
            auto userKindVar = entry.getProperty("userKind", juce::var());
            if (!userKindVar.isVoid())
            {
                std::string ks;
                if (auto e = readEnum(userKindVar, "userKind",
                                      {"unknown", "kick", "snare", "tom", "hat", "ride", "crash"}, ks); !e.isEmpty()) return e;
                userKind = varToHitKind(ks);
            }

            std::string detector;
            if (auto e = readString(entry.getProperty("detector", juce::var()), "detector", detector); !e.isEmpty()) return e;

            EditEntry e;
            e.sequence = seq;
            e.event = eventId >= 0 ? static_cast<EventId>(eventId) : kInvalidId;
            e.channel = channel;
            e.action = varToEditAction(actionStr);
            e.verdict = varToEditVerdict(verdictStr);
            e.proposedTimeSamples = proposedTime;
            e.userTimeSamples = userTime;
            e.proposedConfidence = propConf;
            e.proposedKind = propKind;
            e.userKind = userKind;
            e.detector = detector;
            doc.log().appendWithSequence(e);
        }
    }

    // render - we don't restore render params into Document
    // They live in APVTS and will be set from the sidecar by the UI

    return {};
}

} // namespace

// ---------- Public API ----------

juce::String SidecarSerializer::save(const juce::File& sidecarFile, const Document& doc)
{
    juce::var root;
    if (auto err = serialize(doc, root); !err.isEmpty())
        return err;
    return writeObjectToFile(root, sidecarFile);
}

juce::String SidecarSerializer::load(const juce::File& sidecarFile, Document& doc)
{
    // Detect schema version first
    int version = detectSchemaVersion(sidecarFile);
    if (version == 0)
        return "Unsupported or unrecognized sidecar format";

    juce::var root;
    if (auto err = readObjectFromFile(root, sidecarFile); !err.isEmpty())
        return err;

    // Deserialize (handles v1 format)
    if (auto err = deserialize(root, doc); !err.isEmpty())
        return err;

    // Migrate to current version if needed
    if (version != kCurrentSidecarSchemaVersion)
    {
        if (auto err = migrate(doc, version); !err.isEmpty())
            return "Migration from v" + juce::String(version) + " failed: " + err;
    }

    return {};
}

juce::String SidecarSerializer::validate(const juce::File& sidecarFile)
{
    juce::var root;
    if (auto err = readObjectFromFile(root, sidecarFile); !err.isEmpty())
        return err;
    Document temp;
    return deserialize(root, temp);
}

juce::Array<juce::File> SidecarSerializer::findSources(const juce::File& sidecarDir,
                                                       const Document& doc)
{
    juce::Array<juce::File> results;
    
    // First pass: try exact relative paths
    std::vector<const Source*> missing;
    for (const auto& src : doc.sources())
    {
        juce::File candidate = sidecarDir.getChildFile(src.path);
        if (candidate.existsAsFile())
        {
            results.add(candidate);
        }
        else
        {
            results.add(juce::File()); // placeholder
            missing.push_back(&src);
        }
    }

    // If all found, we're done
    if (missing.empty())
        return results;

    // Second pass: scan directory tree for audio files and match by fingerprint
    auto scanned = scanAudioFiles(sidecarDir);
    
    // Build lookup by fingerprint
    std::map<std::string, juce::File> byHash;
    std::multimap<std::string, juce::File> byName;
    for (const auto& sf : scanned)
    {
        if (!sf.sha256.empty())
            byHash.emplace(sf.sha256, sf.file);
        byName.emplace(sf.file.getFileName().toStdString(), sf.file);
    }

    // Try to match missing sources
    for (size_t i = 0; i < doc.sources().size(); ++i)
    {
        if (!results[i].existsAsFile())
        {
            const auto& src = doc.sources()[i];
            juce::File match;
            
            // Try by fingerprint first
            if (!src.fingerprint.empty())
            {
                auto range = byHash.equal_range(src.fingerprint);
                if (range.first != range.second)
                {
                    if (std::next(range.first) == range.second)
                    {
                        match = range.first->second; // unique match
                    }
                    // else: ambiguous, leave for user
                }
            }
            
            // Fallback: try by filename
            if (!match.existsAsFile())
            {
                auto range = byName.equal_range(src.name);
                if (range.first != range.second)
                {
                    if (std::next(range.first) == range.second)
                        match = range.first->second; // unique match
                }
            }
            
            if (match.existsAsFile())
                results.set(i, match);
        }
    }

    return results;
}

juce::String SidecarSerializer::relink(Document& doc,
                                       const juce::Array<juce::File>& newPaths)
{
    if (newPaths.size() != doc.sources().size())
        return "relink: path count mismatch";

    const auto& sources = doc.sources();
    for (size_t i = 0; i < newPaths.size(); ++i)
    {
        const auto& newFile = newPaths[i];
        if (!newFile.existsAsFile())
            continue; // keep old path

        if (i >= sources.size())
            continue;

        SourceId sid = sources[i].id;
        Source* mutableSrc = doc.source(sid);
        if (!mutableSrc)
            continue;

        // Update path (absolute for now; save() makes it relative to sidecar)
        mutableSrc->path = newFile.getFullPathName().toStdString();
        
        // Recompute fingerprint
        std::string newHash = computeFileSHA256(newFile);
        if (!newHash.empty())
        {
            mutableSrc->fingerprint = newHash;
            mutableSrc->fingerprintSize = newFile.getSize();
        }
    }

    return {};
}

int SidecarSerializer::detectSchemaVersion(const juce::File& sidecarFile)
{
    if (!sidecarFile.existsAsFile())
        return 0;

    juce::String content = sidecarFile.loadFileAsString();
    if (content.isEmpty())
        return 0;

    juce::var root = juce::JSON::parse(content);
    if (!root.isObject())
        return 0;

    // Check format field
    auto fmt = root.getProperty("format", juce::var());
    if (!fmt.isString() || fmt.toString() != kFormat)
        return 0;

    // Get schemaVersion
    auto ver = root.getProperty("schemaVersion", juce::var());
    if (ver.isInt() || ver.isInt64())
    {
        int version = static_cast<int>(ver);
        if (version >= 1 && version <= kCurrentSidecarSchemaVersion)
            return version;
    }

    return 0;
}

juce::String SidecarSerializer::migrate(Document& doc, int fromVersion)
{
    if (fromVersion == kCurrentSidecarSchemaVersion)
        return {}; // Already current

    if (fromVersion < 1 || fromVersion > kCurrentSidecarSchemaVersion)
        return "migrate: unsupported version " + juce::String(fromVersion);

    // For now, v1 is the only version, so no migration needed
    // When v2 is added, implement migration steps here:
    // if (fromVersion == 1) { migrateV1toV2(doc); }

    return {};
}

} // namespace beat::doc