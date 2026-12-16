#include "brainRigOps/ops.h"

#include "rigExec/api/opPorts.h"
#include "rigExec/api/payloadCodec.h"
#include "rigExecStdTypes/array.h"
#include "rigExecStdTypes/stdTypes.h"

#include <cmath>
#include <iterator>
#include <memory>
#include <new>

namespace brainRigOps {

using rigExec::RigExecOpIo;
using rigExec::RigExecPayloadReader;
using rigExec::RigExecPayloadWriter;
using rigExec::opPorts::In;
using rigExec::opPorts::InOr;
using rigExec::opPorts::Out;
using Doubles = rigExecStd::RigExecArray<double>;

Curve
ClipData::GetCurve(size_t avar) const
{
    Curve c;
    const uint32_t first = curveFirst[avar];
    c.count = curveFirst[avar + 1] - first;
    c.times = times.data() + first;
    c.values = values.data() + first;
    c.interp = interp.data() + first;
    return c;
}

void
ClipData::AddCurve(const std::vector<double> &t, const std::vector<double> &v,
                   const std::vector<uint8_t> &i)
{
    times.insert(times.end(), t.begin(), t.end());
    values.insert(values.end(), v.begin(), v.end());
    if (i.empty())
        interp.insert(interp.end(), t.size(), uint8_t(Interp::Linear));
    else
        interp.insert(interp.end(), i.begin(), i.end());
    curveFirst.push_back(uint32_t(times.size()));
}

bool
ClipData::Validate(std::string *error) const
{
    const auto fail = [error](const char *what) {
        if (error)
            *error = what;
        return false;
    };
    if (!(length > 0) || !std::isfinite(length))
        return fail("a clip's length must be finite and above 0");
    if (curveFirst.empty() || curveFirst.front() != 0 ||
        curveFirst.back() != times.size() || values.size() != times.size() ||
        interp.size() != times.size())
        return fail("a clip's curve offsets do not match its keys");
    for (size_t a = 0; a + 1 < curveFirst.size(); ++a) {
        if (curveFirst[a] > curveFirst[a + 1])
            return fail("a clip's curve offsets do not ascend");
        for (uint32_t k = curveFirst[a]; k < curveFirst[a + 1]; ++k) {
            if (!std::isfinite(times[k]) || !std::isfinite(values[k]))
                return fail("a clip key is not finite");
            if (k > curveFirst[a] && !(times[k] > times[k - 1]))
                return fail("a clip curve's key times do not strictly ascend");
            if (interp[k] > uint8_t(Interp::Cubic))
                return fail("a clip key has an unknown interpolation");
        }
    }
    return true;
}

bool
ClipData::operator==(const ClipData &o) const
{
    return length == o.length && curveFirst == o.curveFirst && times == o.times &&
           values == o.values && interp == o.interp;
}

bool
ClipPlayerPayload::operator==(const ClipPlayerPayload &o) const
{
    return clip == o.clip && loop == o.loop && rootAvars[0] == o.rootAvars[0] &&
           rootAvars[1] == o.rootAvars[1] && rootAvars[2] == o.rootAvars[2];
}

bool
BlendSpacePayload::Validate(std::string *error) const
{
    const auto fail = [error](const char *what) {
        if (error)
            *error = what;
        return false;
    };
    if (dimensions != 1 && dimensions != 2)
        return fail("a blend space has one or two dimensions");
    if (!(length > 0) || !std::isfinite(length))
        return fail("a blend space's length must be finite and above 0");
    if (samples.empty())
        return fail("a blend space needs at least one sample");
    if (points.size() != samples.size() * dimensions)
        return fail("a blend space needs one point per sample");
    for (double p : points)
        if (!std::isfinite(p))
            return fail("a blend space point is not finite");
    if (dimensions == 1) {
        for (size_t i = 1; i < points.size(); ++i)
            if (!(points[i] > points[i - 1]))
                return fail("the points of a 1D blend space must strictly ascend");
        if (!triangles.empty())
            return fail("a 1D blend space has no triangles");
    } else {
        if (triangles.size() % 3 != 0)
            return fail("a blend space's triangles are index triples");
        for (uint32_t index : triangles)
            if (index >= samples.size())
                return fail("a blend space triangle names no sample");
    }
    for (const ClipData &sample : samples) {
        if (!sample.Validate(error))
            return false;
        if (sample.AvarCount() != samples.front().AvarCount())
            return fail("the samples of a blend space key the same avars");
    }
    return true;
}

bool
BlendSpacePayload::operator==(const BlendSpacePayload &o) const
{
    return dimensions == o.dimensions && length == o.length && loop == o.loop &&
           points == o.points && triangles == o.triangles && samples == o.samples;
}

namespace {

// --- payload codecs --------------------------------------------------------

constexpr uint32_t kClipPlayerPayloadVersion = 1;
constexpr uint32_t kBlendSpacePayloadVersion = 1;

void
EncodeClip(RigExecPayloadWriter &w, const ClipData &c)
{
    w.F64(c.length);
    w.List(c.curveFirst, [](RigExecPayloadWriter &x, uint32_t v) { x.U32(v); });
    w.List(c.times, [](RigExecPayloadWriter &x, double v) { x.F64(v); });
    w.List(c.values, [](RigExecPayloadWriter &x, double v) { x.F64(v); });
    w.List(c.interp, [](RigExecPayloadWriter &x, uint8_t v) { x.U8(v); });
}

void
DecodeClip(RigExecPayloadReader &r, ClipData &c)
{
    c.length = r.F64();
    r.List(c.curveFirst, 4, [](RigExecPayloadReader &x, uint32_t &v) { v = x.U32(); });
    r.List(c.times, 8, [](RigExecPayloadReader &x, double &v) { v = x.F64(); });
    r.List(c.values, 8, [](RigExecPayloadReader &x, double &v) { v = x.F64(); });
    r.List(c.interp, 1, [](RigExecPayloadReader &x, uint8_t &v) { v = x.U8(); });
    std::string why;
    if (r.Ok() && !c.Validate(&why))
        r.Fail("the clip is not valid");
}

void
EncodeClipPlayer(RigExecPayloadWriter &w, const ClipPlayerPayload &p)
{
    w.Version(kClipPlayerPayloadVersion);
    EncodeClip(w, p.clip);
    w.Enum(p.loop);
    for (uint32_t avar : p.rootAvars)
        w.U32(avar);
}

void
DecodeClipPlayer(RigExecPayloadReader &r, ClipPlayerPayload &p)
{
    r.Version(kClipPlayerPayloadVersion);
    DecodeClip(r, p.clip);
    p.loop = r.Enum(Loop::PingPong);
    for (uint32_t &avar : p.rootAvars) {
        avar = r.U32();
        if (r.Ok() && avar != kNoAvar && avar >= p.clip.AvarCount())
            r.Fail("a root avar is not one of the clip's");
    }
}

void
EncodeBlendSpace(RigExecPayloadWriter &w, const BlendSpacePayload &p)
{
    w.Version(kBlendSpacePayloadVersion);
    w.U8(p.dimensions);
    w.F64(p.length);
    w.Enum(p.loop);
    w.List(p.points, [](RigExecPayloadWriter &x, double v) { x.F64(v); });
    w.List(p.triangles, [](RigExecPayloadWriter &x, uint32_t v) { x.U32(v); });
    w.List(p.samples,
           [](RigExecPayloadWriter &x, const ClipData &c) { EncodeClip(x, c); });
}

void
DecodeBlendSpace(RigExecPayloadReader &r, BlendSpacePayload &p)
{
    r.Version(kBlendSpacePayloadVersion);
    p.dimensions = r.U8();
    p.length = r.F64();
    p.loop = r.Enum(Loop::PingPong);
    r.List(p.points, 8, [](RigExecPayloadReader &x, double &v) { v = x.F64(); });
    r.List(p.triangles, 4, [](RigExecPayloadReader &x, uint32_t &v) { v = x.U32(); });
    // A clip is at least its length and four list counts.
    r.List(p.samples, 8 + 4 * 8,
           [](RigExecPayloadReader &x, ClipData &c) { DecodeClip(x, c); });
    std::string why;
    if (r.Ok() && !p.Validate(&why))
        r.Fail("the blend space is not valid");
}

template <class T>
rigExec::RigExecOpStateHandling
StateHandlingFor()
{
    rigExec::RigExecOpStateHandling h;
    h.size = sizeof(T);
    h.align = alignof(T);
    h.create = [](void *dst) {
        std::uninitialized_value_construct_n(static_cast<T *>(dst), 1);
    };
    h.copy = [](void *dst, const void *src) {
        std::uninitialized_copy_n(static_cast<const T *>(src), 1,
                                  static_cast<T *>(dst));
    };
    h.reset = [](void *dst) { *static_cast<T *>(dst) = T(); };
    h.destroy = [](void *dst) { static_cast<T *>(dst)->~T(); };
    return h;
}

bool
Refuse(std::string *error, const char *what)
{
    if (error)
        *error = what;
    return false;
}

// --- ClipPlayer ------------------------------------------------------------

RIGEXEC_DEFINE_OP_HANDLE(ClipPlayerHandle)
RIGEXEC_DEFINE_PORT_HANDLE(ClipPlayerTimePort)
RIGEXEC_DEFINE_PORT_HANDLE(ClipPlayerWeightPort)
RIGEXEC_DEFINE_PORT_HANDLE(ClipPlayerValuesPort)
RIGEXEC_DEFINE_PORT_HANDLE(ClipPlayerWeightOutPort)
RIGEXEC_DEFINE_PORT_HANDLE(ClipPlayerRootDeltaPort)

/// The time the node was last run at, for the root delta.
struct ClipPlayerState {
    double lastTime = 0;
    bool ran = false;
};

bool
RunClipPlayer(const void *payload, void *state, const RigExecOpIo &io,
              std::string *error)
{
    const ClipPlayerPayload &p = *static_cast<const ClipPlayerPayload *>(payload);
    ClipPlayerState &s = *static_cast<ClipPlayerState *>(state);
    const double raw = *In<double>(io, ClipPlayerTimePort());
    if (!std::isfinite(raw))
        return Refuse(error, "brain:ClipPlayer: the time is not finite");
    const double time = WrapTime(raw, p.clip.length, p.loop);
    const size_t avars = p.clip.AvarCount();
    Doubles &values = Out<Doubles>(io, ClipPlayerValuesPort());
    values.Assign(avars);
    for (size_t a = 0; a < avars; ++a)
        values[a] = SampleCurve(p.clip.GetCurve(a), time);
    Out<double>(io, ClipPlayerWeightOutPort()) =
        InOr<double>(io, ClipPlayerWeightPort(), 1.0);

    // Root delta since the last run: the difference of the samples, plus
    // one whole pass of the clip per wrap in between.
    Doubles &delta = Out<Doubles>(io, ClipPlayerRootDeltaPort());
    delta.Assign(3);
    if (s.ran) {
        const double from = WrapTime(s.lastTime, p.clip.length, p.loop);
        const int64_t wraps = CountWraps(s.lastTime, raw, p.clip.length, p.loop);
        for (int k = 0; k < 3; ++k) {
            if (p.rootAvars[k] == kNoAvar)
                continue;
            const Curve c = p.clip.GetCurve(p.rootAvars[k]);
            delta[size_t(k)] =
                SampleCurve(c, time) - SampleCurve(c, from) +
                double(wraps) * (SampleCurve(c, p.clip.length) - SampleCurve(c, 0));
        }
    }
    s.lastTime = raw;
    s.ran = true;
    return true;
}

const rigExec::RigExecPortDesc kClipPlayerPorts[] = {
    {&ClipPlayerTimePort(), &rigExecStd::DoubleType(), rigExec::kRigExecPortInput,
     "time"},
    {&ClipPlayerWeightPort(), &rigExecStd::DoubleType(),
     rigExec::kRigExecPortInput | rigExec::kRigExecPortOptional, "weight"},
    {&ClipPlayerValuesPort(), &rigExecStd::DoubleArray(),
     rigExec::kRigExecPortOutput, "values", rigExec::RigExecOutputBound::Host},
    {&ClipPlayerWeightOutPort(), &rigExecStd::DoubleType(),
     rigExec::kRigExecPortOutput, "weightOut"},
    {&ClipPlayerRootDeltaPort(), &rigExecStd::DoubleArray(),
     rigExec::kRigExecPortOutput, "rootDelta", rigExec::RigExecOutputBound::Fixed,
     nullptr, nullptr, rigExec::kRigExecInvalidIndex, 3},
};

const rigExec::RigExecOpDesc kClipPlayerDesc = [] {
    rigExec::RigExecOpDesc d;
    d.nameSpace = "brain";
    d.name = "ClipPlayer";
    d.ports = kClipPlayerPorts;
    d.portCount = std::size(kClipPlayerPorts);
    d.run = &RunClipPlayer;
    // It keeps the time of its last run, so it runs on the evaluating
    // thread and on every evaluation.
    d.threading = rigExec::RigExecOpThreading::OwnerThread;
    d.capabilities = rigExec::kRigExecOpBakeable;
    d.payload = rigExec::RigExecPayloadHandlingFor<ClipPlayerPayload,
                                                   &EncodeClipPlayer,
                                                   &DecodeClipPlayer>();
    d.state = StateHandlingFor<ClipPlayerState>();
    return d;
}();

// --- BlendSpace ------------------------------------------------------------

RIGEXEC_DEFINE_OP_HANDLE(BlendSpaceHandle)
RIGEXEC_DEFINE_PORT_HANDLE(BlendSpaceTimePort)
RIGEXEC_DEFINE_PORT_HANDLE(BlendSpaceWeightPort)
RIGEXEC_DEFINE_PORT_HANDLE(BlendSpaceParamXPort)
RIGEXEC_DEFINE_PORT_HANDLE(BlendSpaceParamYPort)
RIGEXEC_DEFINE_PORT_HANDLE(BlendSpaceValuesPort)
RIGEXEC_DEFINE_PORT_HANDLE(BlendSpaceWeightOutPort)
RIGEXEC_DEFINE_PORT_HANDLE(BlendSpaceSampleWeightsPort)

bool
RunBlendSpace(const void *payload, void *, const RigExecOpIo &io,
              std::string *error)
{
    const BlendSpacePayload &p = *static_cast<const BlendSpacePayload *>(payload);
    const double raw = *In<double>(io, BlendSpaceTimePort());
    const double x = *In<double>(io, BlendSpaceParamXPort());
    const double y = InOr<double>(io, BlendSpaceParamYPort(), 0.0);
    if (!std::isfinite(raw) || !std::isfinite(x) || !std::isfinite(y))
        return Refuse(error, "brain:BlendSpace: the time or parameter is not finite");
    const size_t samples = p.samples.size();
    const size_t avars = samples ? p.samples.front().AvarCount() : 0;
    Doubles &weights = Out<Doubles>(io, BlendSpaceSampleWeightsPort());
    weights.Assign(samples);
    if (p.dimensions == 1)
        BlendWeights1D(p.points.data(), samples, x, weights.Data());
    else
        BlendWeights2D(p.points.data(), samples, p.triangles.data(),
                       p.triangles.size() / 3, x, y, weights.Data());
    // One normalised phase for every sample: each is read at the phase
    // times its own length, so their cycles stay in step.
    const double phase = WrapTime(raw, p.length, p.loop) / p.length;
    Doubles &values = Out<Doubles>(io, BlendSpaceValuesPort());
    values.Assign(avars);
    for (size_t s = 0; s < samples; ++s) {
        const double w = weights[s];
        if (w == 0)
            continue;
        const ClipData &clip = p.samples[s];
        const double time = phase * clip.length;
        for (size_t a = 0; a < avars; ++a)
            values[a] += w * SampleCurve(clip.GetCurve(a), time);
    }
    Out<double>(io, BlendSpaceWeightOutPort()) =
        InOr<double>(io, BlendSpaceWeightPort(), 1.0);
    return true;
}

const rigExec::RigExecPortDesc kBlendSpacePorts[] = {
    {&BlendSpaceTimePort(), &rigExecStd::DoubleType(), rigExec::kRigExecPortInput,
     "time"},
    {&BlendSpaceWeightPort(), &rigExecStd::DoubleType(),
     rigExec::kRigExecPortInput | rigExec::kRigExecPortOptional, "weight"},
    {&BlendSpaceParamXPort(), &rigExecStd::DoubleType(),
     rigExec::kRigExecPortInput, "paramX"},
    {&BlendSpaceParamYPort(), &rigExecStd::DoubleType(),
     rigExec::kRigExecPortInput | rigExec::kRigExecPortOptional, "paramY"},
    {&BlendSpaceValuesPort(), &rigExecStd::DoubleArray(),
     rigExec::kRigExecPortOutput, "values", rigExec::RigExecOutputBound::Host},
    {&BlendSpaceWeightOutPort(), &rigExecStd::DoubleType(),
     rigExec::kRigExecPortOutput, "weightOut"},
    {&BlendSpaceSampleWeightsPort(), &rigExecStd::DoubleArray(),
     rigExec::kRigExecPortOutput, "sampleWeights",
     rigExec::RigExecOutputBound::Host},
};

const rigExec::RigExecOpDesc kBlendSpaceDesc = [] {
    rigExec::RigExecOpDesc d;
    d.nameSpace = "brain";
    d.name = "BlendSpace";
    d.ports = kBlendSpacePorts;
    d.portCount = std::size(kBlendSpacePorts);
    d.run = &RunBlendSpace;
    d.capabilities = rigExec::kRigExecOpBakeable;
    d.payload = rigExec::RigExecPayloadHandlingFor<BlendSpacePayload,
                                                   &EncodeBlendSpace,
                                                   &DecodeBlendSpace>();
    return d;
}();

// --- AvarMask --------------------------------------------------------------

RIGEXEC_DEFINE_OP_HANDLE(AvarMaskHandle)
RIGEXEC_DEFINE_PORT_HANDLE(AvarMaskBasePort)
RIGEXEC_DEFINE_PORT_HANDLE(AvarMaskLayerPort)
RIGEXEC_DEFINE_PORT_HANDLE(AvarMaskMaskPort)
RIGEXEC_DEFINE_PORT_HANDLE(AvarMaskWeightPort)
RIGEXEC_DEFINE_PORT_HANDLE(AvarMaskOutPort)

bool
RunAvarMask(const void *, void *, const RigExecOpIo &io, std::string *error)
{
    const Doubles &base = *In<Doubles>(io, AvarMaskBasePort());
    const Doubles &layer = *In<Doubles>(io, AvarMaskLayerPort());
    const Doubles *mask = In<Doubles>(io, AvarMaskMaskPort());
    const double weight = InOr<double>(io, AvarMaskWeightPort(), 1.0);
    if (layer.Size() != base.Size() || (mask && mask->Size() != base.Size()))
        return Refuse(error, "brain:AvarMask: base, layer and mask differ in size");
    Doubles &out = Out<Doubles>(io, AvarMaskOutPort());
    out.Assign(base.Size());
    ApplyAvarMask(base.Data(), layer.Data(), mask ? mask->Data() : nullptr, weight,
                  base.Size(), out.Data());
    return true;
}

const rigExec::RigExecPortDesc kAvarMaskPorts[] = {
    {&AvarMaskBasePort(), &rigExecStd::DoubleArray(), rigExec::kRigExecPortInput,
     "base"},
    {&AvarMaskLayerPort(), &rigExecStd::DoubleArray(), rigExec::kRigExecPortInput,
     "layer"},
    {&AvarMaskMaskPort(), &rigExecStd::DoubleArray(),
     rigExec::kRigExecPortInput | rigExec::kRigExecPortOptional, "mask"},
    {&AvarMaskWeightPort(), &rigExecStd::DoubleType(),
     rigExec::kRigExecPortInput | rigExec::kRigExecPortOptional, "weight"},
    {&AvarMaskOutPort(), &rigExecStd::DoubleArray(), rigExec::kRigExecPortOutput,
     "out", rigExec::RigExecOutputBound::Input, &AvarMaskBasePort()},
};

const rigExec::RigExecOpDesc kAvarMaskDesc = [] {
    rigExec::RigExecOpDesc d;
    d.nameSpace = "brain";
    d.name = "AvarMask";
    d.ports = kAvarMaskPorts;
    d.portCount = std::size(kAvarMaskPorts);
    d.run = &RunAvarMask;
    d.capabilities = rigExec::kRigExecOpBakeable;
    return d;
}();

// --- Inertialize -----------------------------------------------------------

RIGEXEC_DEFINE_OP_HANDLE(InertializeHandle)
RIGEXEC_DEFINE_PORT_HANDLE(InertializeInPort)
RIGEXEC_DEFINE_PORT_HANDLE(InertializeTriggerPort)
RIGEXEC_DEFINE_PORT_HANDLE(InertializeDurationPort)
RIGEXEC_DEFINE_PORT_HANDLE(InertializeDeltaTimePort)
RIGEXEC_DEFINE_PORT_HANDLE(InertializeOutPort)

/// One InertialState per avar, and the trigger value last seen.
struct InertializeOpState {
    std::vector<InertialState> avars;
    int32_t lastTrigger = 0;
};

bool
RunInertialize(const void *, void *state, const RigExecOpIo &io,
               std::string *error)
{
    InertializeOpState &s = *static_cast<InertializeOpState *>(state);
    const Doubles &in = *In<Doubles>(io, InertializeInPort());
    const int32_t trigger = *In<int32_t>(io, InertializeTriggerPort());
    const double duration = *In<double>(io, InertializeDurationPort());
    const double dt = *In<double>(io, InertializeDeltaTimePort());
    if (!std::isfinite(dt) || !std::isfinite(duration))
        return Refuse(error,
                      "brain:Inertialize: the duration or delta time is not finite");
    const size_t count = in.Size();
    // A change of the avar count starts over: there is no old pose of
    // that shape to blend from. The first run allocates the state.
    if (s.avars.size() != count)
        s.avars.assign(count, InertialState());
    // A pulse: the trigger differs from the last value seen and is not 0.
    // Evaluating twice on one pulse number blends once.
    const bool pulse = trigger != s.lastTrigger && trigger != 0;
    s.lastTrigger = trigger;
    Doubles &out = Out<Doubles>(io, InertializeOutPort());
    out.Assign(count);
    for (size_t a = 0; a < count; ++a) {
        if (!std::isfinite(in[a]))
            return Refuse(error, "brain:Inertialize: an input avar is not finite");
        if (pulse)
            InertialStart(s.avars[a], in[a], duration, dt);
        out[a] = InertialStep(s.avars[a], in[a], dt);
    }
    return true;
}

const rigExec::RigExecPortDesc kInertializePorts[] = {
    {&InertializeInPort(), &rigExecStd::DoubleArray(), rigExec::kRigExecPortInput,
     "in"},
    {&InertializeTriggerPort(), &rigExecStd::IntType(), rigExec::kRigExecPortInput,
     "trigger"},
    {&InertializeDurationPort(), &rigExecStd::DoubleType(),
     rigExec::kRigExecPortInput, "duration"},
    {&InertializeDeltaTimePort(), &rigExecStd::DoubleType(),
     rigExec::kRigExecPortInput, "deltaTime"},
    {&InertializeOutPort(), &rigExecStd::DoubleArray(), rigExec::kRigExecPortOutput,
     "out", rigExec::RigExecOutputBound::Input, &InertializeInPort()},
};

const rigExec::RigExecOpDesc kInertializeDesc = [] {
    rigExec::RigExecOpDesc d;
    d.nameSpace = "brain";
    d.name = "Inertialize";
    d.ports = kInertializePorts;
    d.portCount = std::size(kInertializePorts);
    d.run = &RunInertialize;
    // Per-avar state kept between runs, as cloth keeps its: it runs on
    // the evaluating thread and on every evaluation.
    d.threading = rigExec::RigExecOpThreading::OwnerThread;
    d.state = StateHandlingFor<InertializeOpState>();
    return d;
}();

void
Register(rigExec::RigExecOpRegistrar &registrar)
{
    registrar.Add(ClipPlayerHandle(), kClipPlayerDesc);
    registrar.Add(BlendSpaceHandle(), kBlendSpaceDesc);
    registrar.Add(AvarMaskHandle(), kAvarMaskDesc);
    registrar.Add(InertializeHandle(), kInertializeDesc);
}

const rigExec::RigExecOpLibraryDesc kLibrary = [] {
    rigExec::RigExecOpLibraryDesc d;
    d.name = "brainRigOps";
    d.registerOps = &Register;
    return d;
}();

} // namespace

const rigExec::RigExecOpHandle &ClipPlayerOp() { return ClipPlayerHandle(); }
const rigExec::RigExecPortHandle &ClipPlayerTime() { return ClipPlayerTimePort(); }
const rigExec::RigExecPortHandle &ClipPlayerWeight() { return ClipPlayerWeightPort(); }
const rigExec::RigExecPortHandle &ClipPlayerValues() { return ClipPlayerValuesPort(); }
const rigExec::RigExecPortHandle &ClipPlayerWeightOut() { return ClipPlayerWeightOutPort(); }
const rigExec::RigExecPortHandle &ClipPlayerRootDelta() { return ClipPlayerRootDeltaPort(); }

const rigExec::RigExecOpHandle &BlendSpaceOp() { return BlendSpaceHandle(); }
const rigExec::RigExecPortHandle &BlendSpaceTime() { return BlendSpaceTimePort(); }
const rigExec::RigExecPortHandle &BlendSpaceWeight() { return BlendSpaceWeightPort(); }
const rigExec::RigExecPortHandle &BlendSpaceParamX() { return BlendSpaceParamXPort(); }
const rigExec::RigExecPortHandle &BlendSpaceParamY() { return BlendSpaceParamYPort(); }
const rigExec::RigExecPortHandle &BlendSpaceValues() { return BlendSpaceValuesPort(); }
const rigExec::RigExecPortHandle &BlendSpaceWeightOut() { return BlendSpaceWeightOutPort(); }
const rigExec::RigExecPortHandle &BlendSpaceSampleWeights() { return BlendSpaceSampleWeightsPort(); }

const rigExec::RigExecOpHandle &AvarMaskOp() { return AvarMaskHandle(); }
const rigExec::RigExecPortHandle &AvarMaskBase() { return AvarMaskBasePort(); }
const rigExec::RigExecPortHandle &AvarMaskLayer() { return AvarMaskLayerPort(); }
const rigExec::RigExecPortHandle &AvarMaskMask() { return AvarMaskMaskPort(); }
const rigExec::RigExecPortHandle &AvarMaskWeight() { return AvarMaskWeightPort(); }
const rigExec::RigExecPortHandle &AvarMaskOut() { return AvarMaskOutPort(); }

const rigExec::RigExecOpHandle &InertializeOp() { return InertializeHandle(); }
const rigExec::RigExecPortHandle &InertializeIn() { return InertializeInPort(); }
const rigExec::RigExecPortHandle &InertializeTrigger() { return InertializeTriggerPort(); }
const rigExec::RigExecPortHandle &InertializeDuration() { return InertializeDurationPort(); }
const rigExec::RigExecPortHandle &InertializeDeltaTime() { return InertializeDeltaTimePort(); }
const rigExec::RigExecPortHandle &InertializeOut() { return InertializeOutPort(); }

const rigExec::RigExecOpLibraryDesc *
BrainRigOpsLibrary()
{
    return &kLibrary;
}

} // namespace brainRigOps
