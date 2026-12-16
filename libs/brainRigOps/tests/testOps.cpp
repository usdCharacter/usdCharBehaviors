// The four ops as rigExec sees them, with no USD anywhere: the library
// passes the registry's validation and registers beside the built-ins; the
// payloads survive their saved form; the ops run inside a compiled rigExec
// program (RigExecRigDescBuilder, RigExecCompile, RigExecEvaluator) against
// values worked out here; and a brain drives that program through its
// Host: layer drives with clips in a sync group feed two clip players'
// time and weight, the weights cross-fade them through an avar mask, and
// an inertialize transition pulses the inertialize op.
#include "brainRigOps/ops.h"

#include "brainBinary/hostKinds.h"
#include "brainCompile/compile.h"
#include "brainRuntime/runtime.h"
#include "rigExec/api/compile.h"
#include "rigExec/api/evaluator.h"
#include "rigExec/api/rigDesc.h"
#include "rigExecBuiltins/builtins.h"
#include "rigExecStdTypes/array.h"
#include "rigExecStdTypes/stdTypes.h"

#include "rigOpsTestSupport.h"

#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace brainRigOps;
using namespace rigExec;
using Doubles = rigExecStd::RigExecArray<double>;

namespace {

/// A clip of two avars: avar 0 runs linearly from 0 to \p peak over the
/// clip, avar 1 is the constant \p level. Avar 0 doubles as the root's x.
ClipData
Ramp(double length, double peak, double level)
{
    ClipData clip;
    clip.length = length;
    clip.AddCurve({0, length}, {0, peak});
    clip.AddCurve({0}, {level});
    return clip;
}

void
TestRegistry()
{
    // The library alone is not a registry (its ports need the standard
    // types), and with the built-ins it validates and changes the
    // fingerprint a program is pinned to.
    std::vector<std::string> errors;
    uint64_t builtins = 0, both = 0;
    RigExecRegistryInit init = RigExecBuiltinRegistrations();
    CHECK(RigExecRegistry::Validate(init, &errors, &builtins));
    init.opLibraries.push_back(BrainRigOpsLibrary());
    errors.clear();
    const bool valid = RigExecRegistry::Validate(init, &errors, &both);
    for (const std::string &e : errors)
        std::printf("registry: %s\n", e.c_str());
    CHECK(valid && errors.empty());
    CHECK(builtins != 0 && both != 0 && builtins != both);
    RigExecRegistryInit alone;
    alone.opLibraries.push_back(BrainRigOpsLibrary());
    errors.clear();
    CHECK(!RigExecRegistry::Validate(alone, &errors, nullptr));
    CHECK(!errors.empty());

    const RigExecOpLibraryDesc &library = *BrainRigOpsLibrary();
    CHECK(std::string(library.name) == "brainRigOps");
    CHECK(library.abiVersion == kRigExecRegistryAbiVersion);

    // The process's one registry: the built-ins and this library.
    RigExecRegistryInit more;
    more.opLibraries.push_back(BrainRigOpsLibrary());
    std::string error;
    const bool ok = RigExecEnsureBuiltinRegistry(&error, &more);
    if (!ok)
        std::printf("registry: %s\n", error.c_str());
    CHECK(ok);
    if (!ok)
        return;
    const RigExecRegistry &registry = RigExecRegistry::Get();
    CHECK(registry.Fingerprint() == both);
    const struct {
        const RigExecOpHandle &op;
        const char *name;
        size_t ports;
        bool state, payload;
    } ops[] = {
        {ClipPlayerOp(), "ClipPlayer", 5, true, true},
        {BlendSpaceOp(), "BlendSpace", 7, false, true},
        {AvarMaskOp(), "AvarMask", 5, false, false},
        {InertializeOp(), "Inertialize", 5, true, false},
    };
    for (const auto &op : ops) {
        CHECK(op.op.IsValid());
        if (!op.op.IsValid())
            continue;
        const RigExecRegisteredOp &registered = registry.Op(op.op);
        CHECK(std::string(registered.desc->nameSpace) == "brain");
        CHECK(std::string(registered.desc->name) == op.name);
        CHECK(registered.desc->portCount == op.ports);
        CHECK(registered.library == &library);
        CHECK((registered.desc->state.size != 0) == op.state);
        CHECK((registered.desc->payload.size != 0) == op.payload);
        // A payload is saved and read back, or the op could not be baked.
        if (op.payload)
            CHECK(registered.desc->payload.encode && registered.desc->payload.decode);
    }
    // Port handles are positions in their op's port list.
    CHECK(ClipPlayerTime().Index() == 0 && ClipPlayerRootDelta().Index() == 4);
    CHECK(InertializeOut().Index() == 4 && AvarMaskOut().Index() == 4);
    CHECK(BlendSpaceSampleWeights().Index() == 6);
}

void
TestPayloadCodecs()
{
    const RigExecRegistry &registry = RigExecRegistry::Get();
    // ClipPlayer.
    {
        ClipPlayerPayload p;
        p.clip = Ramp(1.25, 3, -2);
        p.clip.AddCurve({0, 0.5, 1.25}, {1, 4, 9},
                        {uint8_t(Interp::Cubic), uint8_t(Interp::Held), 0});
        p.loop = Loop::PingPong;
        p.rootAvars[0] = 0;
        p.rootAvars[2] = 2;
        const RigExecOpPayloadHandling &h = registry.Op(ClipPlayerOp()).desc->payload;
        std::vector<uint8_t> bytes;
        h.encode(&p, bytes);
        ClipPlayerPayload back;
        std::string error;
        CHECK(h.decode(bytes.data(), bytes.size(), &back, &error));
        CHECK(back == p);
        CHECK(h.equal(&back, &p));
        back.clip.values[1] = 3.5;
        CHECK(!h.equal(&back, &p));
        // Truncated at every length, and with bytes after it: refused,
        // never read past.
        for (size_t n = 0; n < bytes.size(); ++n) {
            std::unique_ptr<uint8_t[]> exact = std::make_unique<uint8_t[]>(n ? n : 1);
            std::memcpy(exact.get(), bytes.data(), n);
            ClipPlayerPayload cut;
            CHECK(!h.decode(exact.get(), n, &cut, &error));
        }
        bytes.push_back(0);
        CHECK(!h.decode(bytes.data(), bytes.size(), &back, &error));
        bytes.pop_back();
        // A clip that is not one: key times that do not ascend.
        ClipPlayerPayload bad = p;
        bad.clip.times[1] = 0;
        h.encode(&bad, bytes);
        CHECK(!h.decode(bytes.data(), bytes.size(), &back, &error));
        bad = p;
        bad.rootAvars[1] = 7; // not one of its three avars
        h.encode(&bad, bytes);
        CHECK(!h.decode(bytes.data(), bytes.size(), &back, &error));
    }
    // BlendSpace.
    {
        BlendSpacePayload p;
        p.dimensions = 2;
        p.length = 2;
        p.points = {0, 0, 1, 0, 0, 1};
        p.triangles = {0, 1, 2};
        p.samples = {Ramp(1, 1, 0), Ramp(0.5, 2, 1), Ramp(2, 3, 2)};
        std::string error;
        CHECK(p.Validate(&error));
        const RigExecOpPayloadHandling &h = registry.Op(BlendSpaceOp()).desc->payload;
        std::vector<uint8_t> bytes;
        h.encode(&p, bytes);
        BlendSpacePayload back;
        CHECK(h.decode(bytes.data(), bytes.size(), &back, &error));
        CHECK(back == p);
        for (size_t n = 0; n < bytes.size(); n += 3) {
            BlendSpacePayload cut;
            CHECK(!h.decode(bytes.data(), n, &cut, &error));
        }
        // What Validate refuses.
        BlendSpacePayload bad = p;
        bad.triangles = {0, 1, 3};
        CHECK(!bad.Validate(&error));
        bad = p;
        bad.points.pop_back();
        CHECK(!bad.Validate(&error));
        bad = p;
        bad.samples[1].AddCurve({0}, {1}); // another avar count
        CHECK(!bad.Validate(&error));
        bad = p;
        bad.dimensions = 3;
        CHECK(!bad.Validate(&error));
        bad = p;
        bad.dimensions = 1;
        bad.triangles.clear();
        bad.points = {0, 2, 1};
        CHECK(!bad.Validate(&error)); // not ascending
        bad.points = {0, 1, 2};
        CHECK(bad.Validate(&error));
    }
}

/// One compiled program holding all four ops:
///   walk, run: ClipPlayers (time and weight are inputs)
///   mask:      AvarMask(base = walk.values, layer = run.values,
///                       weight = an input)
///   inert:     Inertialize(in = mask.out; trigger, duration, deltaTime
///                          are inputs)
///   space:     BlendSpace over three ramps on a line.
struct Rig {
    std::unique_ptr<RigExecEvaluator> evaluator;
    RigExecInputId walkTime, walkWeight, runTime, runWeight;
    RigExecInputId maskWeight, trigger, duration, deltaTime;
    RigExecInputId spaceTime, spaceParam;
    RigExecOutputId walkValues, runValues, walkWeightOut, rootDelta;
    RigExecOutputId masked, smoothed, spaceValues, spaceWeights;

    bool Set(RigExecInputId input, double value)
    {
        return evaluator->SetInput(input, &value);
    }
    bool SetInt(RigExecInputId input, int32_t value)
    {
        return evaluator->SetInput(input, &value);
    }
    const Doubles &Array(RigExecOutputId output) const
    {
        static const Doubles empty;
        const void *value = evaluator->GetOutput(output);
        return value ? *static_cast<const Doubles *>(value) : empty;
    }
};

bool
BuildRig(Rig *rig)
{
    RigExecRigDescBuilder b;
    ClipPlayerPayload walk;
    walk.clip = Ramp(1.0, 1, 2); // avar 0 = time, avar 1 = 2
    walk.rootAvars[0] = 0;
    ClipPlayerPayload run;
    run.clip = Ramp(0.5, 10, 4); // avar 0 = 20 * time, avar 1 = 4
    BlendSpacePayload space;
    space.length = 1;
    space.points = {0, 1, 3};
    space.samples = {Ramp(1, 1, 0), Ramp(0.5, 2, 10), Ramp(2, 4, 30)};

    const RigExecNodeId walkNode = b.AddOp(ClipPlayerOp(), &walk);
    const RigExecNodeId runNode = b.AddOp(ClipPlayerOp(), &run);
    const RigExecNodeId maskNode = b.AddOp(AvarMaskOp());
    const RigExecNodeId inertNode = b.AddOp(InertializeOp());
    const RigExecNodeId spaceNode = b.AddOp(BlendSpaceOp(), &space);
    b.SetOutputBound(walkNode, ClipPlayerValues(), 2);
    b.SetOutputBound(runNode, ClipPlayerValues(), 2);
    b.SetOutputBound(spaceNode, BlendSpaceValues(), 2);
    b.SetOutputBound(spaceNode, BlendSpaceSampleWeights(), 3);
    b.Connect(walkNode, ClipPlayerValues(), maskNode, AvarMaskBase());
    b.Connect(runNode, ClipPlayerValues(), maskNode, AvarMaskLayer());
    b.Connect(maskNode, AvarMaskOut(), inertNode, InertializeIn());
    rig->walkTime = b.BindInput(walkNode, ClipPlayerTime());
    rig->walkWeight = b.BindInput(walkNode, ClipPlayerWeight());
    rig->runTime = b.BindInput(runNode, ClipPlayerTime());
    rig->runWeight = b.BindInput(runNode, ClipPlayerWeight());
    rig->maskWeight = b.BindInput(maskNode, AvarMaskWeight());
    rig->trigger = b.BindInput(inertNode, InertializeTrigger());
    rig->duration = b.BindInput(inertNode, InertializeDuration());
    rig->deltaTime = b.BindInput(inertNode, InertializeDeltaTime());
    rig->spaceTime = b.BindInput(spaceNode, BlendSpaceTime());
    rig->spaceParam = b.BindInput(spaceNode, BlendSpaceParamX());
    rig->walkValues = b.BindOutput(walkNode, ClipPlayerValues());
    rig->runValues = b.BindOutput(runNode, ClipPlayerValues());
    rig->walkWeightOut = b.BindOutput(walkNode, ClipPlayerWeightOut());
    rig->rootDelta = b.BindOutput(walkNode, ClipPlayerRootDelta());
    rig->masked = b.BindOutput(maskNode, AvarMaskOut());
    rig->smoothed = b.BindOutput(inertNode, InertializeOut());
    rig->spaceValues = b.BindOutput(spaceNode, BlendSpaceValues());
    rig->spaceWeights = b.BindOutput(spaceNode, BlendSpaceSampleWeights());
    std::string error;
    const auto desc = b.Build(&error);
    if (!desc) {
        std::printf("rig description: %s\n", error.c_str());
        return false;
    }
    const auto program = RigExecCompile(*desc, {}, &error);
    if (!program) {
        std::printf("rig compile: %s\n", error.c_str());
        return false;
    }
    rig->evaluator = RigExecEvaluator::Create(program, {}, &error);
    if (!rig->evaluator) {
        std::printf("rig evaluator: %s\n", error.c_str());
        return false;
    }
    // Every input holds a value before the first evaluation.
    bool ok = true;
    for (RigExecInputId input :
         {rig->walkTime, rig->runTime, rig->spaceTime, rig->spaceParam,
          rig->duration})
        ok = ok && rig->Set(input, 0);
    for (RigExecInputId input : {rig->walkWeight, rig->runWeight})
        ok = ok && rig->Set(input, 1);
    ok = ok && rig->Set(rig->maskWeight, 0);
    ok = ok && rig->Set(rig->deltaTime, 1.0 / 60);
    ok = ok && rig->SetInt(rig->trigger, 0);
    return ok;
}

/// The ops inside a compiled rigExec program, on values set by hand.
void
TestProgram()
{
    Rig rig;
    CHECK(BuildRig(&rig));
    if (!rig.evaluator)
        return;
    std::string error;
    const auto evaluate = [&]() {
        const bool ok = rig.evaluator->Evaluate(&error);
        if (!ok)
            std::printf("evaluate: %s\n", error.c_str());
        CHECK(ok);
    };
    evaluate();
    CHECK(rig.Array(rig.walkValues).Size() == 2);
    CHECK(rig.Array(rig.walkValues)[0] == 0 && rig.Array(rig.walkValues)[1] == 2);
    CHECK(rig.Array(rig.runValues)[1] == 4);
    CHECK(rig.Array(rig.rootDelta).Size() == 3 && rig.Array(rig.rootDelta)[0] == 0);

    // Clip players: each samples its curves at its own time.
    CHECK(rig.Set(rig.walkTime, 0.25));
    CHECK(rig.Set(rig.runTime, 0.125));
    CHECK(rig.Set(rig.walkWeight, 0.75));
    evaluate();
    CHECK(rig.Array(rig.walkValues)[0] == 0.25);
    CHECK(rig.Array(rig.runValues)[0] == 2.5);
    const void *weightOut = rig.evaluator->GetOutput(rig.walkWeightOut);
    CHECK(weightOut && *static_cast<const double *>(weightOut) == 0.75);
    // The root moved by what avar 0 gained since the last evaluation.
    CHECK(rig.Array(rig.rootDelta)[0] == 0.25 && rig.Array(rig.rootDelta)[1] == 0);
    // The mask at weight 0 is the base, at 1 the layer, in between a mix.
    CHECK(rig.Array(rig.masked)[0] == 0.25 && rig.Array(rig.masked)[1] == 2);
    CHECK(rig.Set(rig.maskWeight, 0.5));
    evaluate();
    CHECK(rig.Array(rig.masked)[0] == 0.25 + (2.5 - 0.25) * 0.5);
    CHECK(rig.Array(rig.masked)[1] == 3);
    CHECK(rig.Array(rig.rootDelta)[0] == 0); // the time did not move
    // Looping: the walk wraps at its length, and the root delta counts
    // the pass through the end: from 0.25 to 1.5 is 1.25 along the ramp.
    CHECK(rig.Set(rig.walkTime, 1.5));
    evaluate();
    CHECK(rig.Array(rig.walkValues)[0] == 0.5);
    CHECK_NEAR(rig.Array(rig.rootDelta)[0], 1.25, 1e-12);
    // Without a pulse the inertializer passes its input through.
    CHECK(rig.Array(rig.smoothed)[0] == rig.Array(rig.masked)[0]);
    CHECK(rig.Array(rig.smoothed)[1] == rig.Array(rig.masked)[1]);

    // Blend space on a line: the parameter picks two neighbours, and all
    // samples are read at one phase. At phase 0.5: sample 0 is at 0.5 of
    // its 1 s (0.5), sample 1 at 0.25 of its 0.5 s (1.0), sample 2 at 1 s
    // of its 2 s (2.0).
    CHECK(rig.Set(rig.spaceTime, 0.5));
    CHECK(rig.Set(rig.spaceParam, 0.25));
    evaluate();
    CHECK(rig.Array(rig.spaceWeights).Size() == 3);
    CHECK(rig.Array(rig.spaceWeights)[0] == 0.75 &&
          rig.Array(rig.spaceWeights)[1] == 0.25 &&
          rig.Array(rig.spaceWeights)[2] == 0);
    CHECK_NEAR(rig.Array(rig.spaceValues)[0], 0.75 * 0.5 + 0.25 * 1.0, 1e-15);
    CHECK_NEAR(rig.Array(rig.spaceValues)[1], 0.25 * 10, 1e-15);
    CHECK(rig.Set(rig.spaceParam, 2));
    evaluate();
    CHECK_NEAR(rig.Array(rig.spaceValues)[0], 0.5 * 1.0 + 0.5 * 2.0, 1e-15);
    CHECK_NEAR(rig.Array(rig.spaceValues)[1], 0.5 * 10 + 0.5 * 30, 1e-15);

    // An input the op cannot act on fails the evaluation with its name.
    CHECK(rig.Set(rig.walkTime, std::nan("")));
    error.clear();
    CHECK(!rig.evaluator->Evaluate(&error));
    CHECK(error.find("brain:ClipPlayer") != std::string::npos);
    CHECK(rig.Set(rig.walkTime, 0));
    evaluate();
}

/// A brain::Host over the evaluator: rig host input i of the brain is one
/// bound input of the program.
class EvaluatorHost : public brain::Host {
public:
    struct Input {
        RigExecInputId id;
        bool isInt = false;
        double rest = 0; // what a reset puts back
    };
    RigExecEvaluator *evaluator = nullptr;
    std::map<uint32_t, Input> inputs;
    size_t sets = 0, resets = 0, commits = 0, refused = 0;

    bool SetRigInput(uint32_t input, uint8_t hostKind, const void *data) override
    {
        const auto it = inputs.find(input);
        if (it == inputs.end()) {
            ++refused;
            return false;
        }
        ++sets;
        if (it->second.isInt) {
            if (hostKind != brain::kHostKindInt) {
                ++refused;
                return false;
            }
            return evaluator->SetInput(it->second.id, data);
        }
        double value = 0;
        if (hostKind == brain::kHostKindDouble)
            value = *static_cast<const double *>(data);
        else if (hostKind == brain::kHostKindFloat)
            value = double(*static_cast<const float *>(data));
        else
            ++refused;
        return evaluator->SetInput(it->second.id, &value);
    }
    bool ResetRigInput(uint32_t input) override
    {
        const auto it = inputs.find(input);
        if (it == inputs.end())
            return false;
        ++resets;
        if (it->second.isInt) {
            const int32_t zero = 0;
            return evaluator->SetInput(it->second.id, &zero);
        }
        return evaluator->SetInput(it->second.id, &it->second.rest);
    }
    void CommitRigInputs() override { ++commits; }
    bool QuerySensor(uint32_t, brain::Value *, float *) override { return false; }
    void EmitEvent(uint32_t, brain::EventPhase, const brain::Value *, size_t) override {}
    void MoveCapsule(const float[3], float) override {}
};

/// The full loop: brain tick, rig evaluation, op outputs.
void
TestBrainDrivesProgram()
{
    Rig rig;
    CHECK(BuildRig(&rig));
    if (!rig.evaluator)
        return;
    // The brain's rig host inputs, by index.
    enum : uint32_t {
        kWalkTime,
        kWalkWeight,
        kRunTime,
        kRunWeight,
        kMaskWeight,
        kTrigger,
        kDuration,
        kInputCount
    };
    EvaluatorHost host;
    host.evaluator = rig.evaluator.get();
    host.inputs[kWalkTime] = {rig.walkTime, false, 0};
    host.inputs[kWalkWeight] = {rig.walkWeight, false, 0};
    host.inputs[kRunTime] = {rig.runTime, false, 0};
    host.inputs[kRunWeight] = {rig.runWeight, false, 0};
    host.inputs[kMaskWeight] = {rig.maskWeight, false, 0};
    host.inputs[kTrigger] = {rig.trigger, true, 0};
    host.inputs[kDuration] = {rig.duration, false, 0};

    // The brain: Walk and Run play in one sync group; `blend` is the
    // run's weight and the mask's; a Snap state replaces both by a pose
    // (the run clip held at weight 1 with the walk off) through an
    // inertialize transition.
    using namespace brain;
    BrainDesc d;
    d.label = "Driver";
    d.tickRate = 60;
    d.rigInputCount = kInputCount;
    SourceDesc player;
    player.label = "Player";
    d.sources.push_back(player);
    const auto slot = [&d](const char *label, ValueType type) {
        SlotDesc s;
        s.label = label;
        s.type = type;
        s.initial = Value::Zero(type);
        d.slots.push_back(s);
        return uint32_t(d.slots.size() - 1);
    };
    const uint32_t blend = slot("blend", ValueType::Float);
    const uint32_t snap = slot("snap", ValueType::Bool);
    const auto channel = [&d](const char *label, ValueType type, uint32_t s) {
        ChannelDesc c;
        c.label = label;
        c.type = type;
        c.slot = s;
        d.channels.push_back(c);
        return uint32_t(d.channels.size() - 1);
    };
    const uint32_t chBlend = channel("Blend", ValueType::Float, blend);
    const uint32_t chSnap = channel("Snap", ValueType::Bool, snap);
    NodeDesc inverse;
    inverse.label = "WalkWeight";
    inverse.op = "math.sub";
    inverse.inputs = {DescRef::Const(Value::Float(1)), DescRef::Slot(blend)};
    d.nodes.push_back(inverse);
    NodeDesc notSnap;
    notSnap.label = "NotSnap";
    notSnap.op = "bool.not";
    notSnap.inputs = {DescRef::Slot(snap)};
    d.nodes.push_back(notSnap);

    const auto clip = [](const char *label, uint32_t time, uint32_t weight,
                         double length) {
        OutputDesc o;
        o.label = label;
        o.kind = OutputKind::LayerDrive;
        o.clipTimeInput = time;
        o.clipTimeHostKind = kHostKindDouble;
        o.clipWeightInput = weight;
        o.clipWeightHostKind = kHostKindDouble;
        o.clipLength = length;
        o.fadeTime = 0;
        o.syncGroup = "loco";
        return o;
    };
    OutputDesc walk = clip("Walk", kWalkTime, kWalkWeight, 1.0);
    walk.source = DescRef::Node(0);
    OutputDesc run = clip("Run", kRunTime, kRunWeight, 0.5);
    run.source = DescRef::Slot(blend);
    // The mask's weight: a layer drive on the mask's weight input.
    OutputDesc mask;
    mask.label = "Mask";
    mask.kind = OutputKind::LayerDrive;
    mask.rigInput = kMaskWeight;
    mask.hostKind = kHostKindDouble;
    mask.source = DescRef::Slot(blend);
    mask.fadeTime = 0;
    // Snap: the mask fully on the run.
    OutputDesc full = mask;
    full.label = "MaskFull";
    full.source = DescRef();
    full.value = 1;
    d.outputs = {walk, run, mask, full};
    InertializeDesc inert;
    inert.label = "Body";
    inert.triggerInput = kTrigger;
    inert.triggerHostKind = kHostKindInt;
    inert.durationInput = kDuration;
    inert.durationHostKind = kHostKindDouble;
    d.inertializers.push_back(inert);
    MachineDesc machine;
    machine.label = "Main";
    machine.initialState = 0;
    d.machines.push_back(machine);
    d.entryMachine = 0;
    StateDesc move;
    move.label = "Move";
    move.machine = 0;
    move.onEnter = {0, 1, 2};
    StateDesc snapped;
    snapped.label = "Snapped";
    snapped.machine = 0;
    snapped.onEnter = {0, 1, 3};
    d.states = {move, snapped};
    TransitionDesc toSnap;
    toSnap.label = "ToSnap";
    toSnap.from = 0;
    toSnap.to = 1;
    toSnap.guard = DescRef::Slot(snap);
    toSnap.mode = BlendMode::Inertialize;
    toSnap.blendTime = 0.2; // 12 ticks
    TransitionDesc back;
    back.label = "Back";
    back.from = 1;
    back.to = 0;
    back.guard = DescRef::Node(1);
    back.blendTime = 0;
    d.transitions = {toSnap, back};

    auto program = std::make_shared<Program>();
    std::vector<Diagnostic> diagnostics;
    const bool compiled = Compile(d, program.get(), &diagnostics);
    for (const Diagnostic &g : diagnostics)
        std::printf("brain compile [%s] %s\n", g.code.c_str(), g.message.c_str());
    CHECK(compiled && diagnostics.empty());
    if (!compiled)
        return;
    std::string error;
    auto brain = Brain::Create(program, &host, &error);
    CHECK(brain);
    if (!brain)
        return;

    const double dt = 1.0 / 60;
    std::vector<double> smoothed0, masked0;
    const auto tick = [&](float blendValue, bool snapNow) {
        CHECK(brain->PushInput(chBlend, 0, Value::Float(blendValue)));
        CHECK(brain->PushInput(chSnap, 0, Value::Bool(snapNow)));
        brain->Tick();
        const bool ok = rig.evaluator->Evaluate(&error);
        if (!ok)
            std::printf("evaluate: %s\n", error.c_str());
        CHECK(ok);
        masked0.push_back(rig.Array(rig.masked)[0]);
        smoothed0.push_back(rig.Array(rig.smoothed)[0]);
    };

    // 1. The clip players follow the brain's clip time. With the blend at
    // 0.25 the walk (weight 0.75) leads: k ticks after the start the
    // phase is k / 60 of a cycle, so the walk's avar 0 (its time) is
    // k / 60 and the run's (20 times its time, at half the walk's time)
    // is 10 k / 60.
    for (int k = 0; k <= 30; ++k) {
        tick(0.25f, false);
        double walkTime = -1, runTime = -1;
        CHECK(brain->GetClipTime(0, &walkTime) && brain->GetClipTime(1, &runTime));
        CHECK_NEAR(walkTime, k * dt, 1e-9);
        // In step: one phase, two lengths.
        CHECK_NEAR(walkTime / 1.0, runTime / 0.5, 2e-9);
        // The op outputs are the clips at those times.
        CHECK_NEAR(rig.Array(rig.walkValues)[0], k * dt, 1e-9);
        CHECK_NEAR(rig.Array(rig.runValues)[0], 10 * k * dt, 2e-8);
        CHECK(rig.Array(rig.walkValues)[0] == walkTime);
        CHECK(rig.Array(rig.runValues)[0] == 20 * runTime);
        // The weights arrive too: the walk's 1 - blend, the run's blend.
        const void *w = rig.evaluator->GetOutput(rig.walkWeightOut);
        CHECK(w && *static_cast<const double *>(w) == double(1.0f - 0.25f));
        // And the cross-fade is the mask of the two at the blend.
        const double want = walkTime + (20 * runTime - walkTime) * 0.25;
        CHECK_NEAR(rig.Array(rig.masked)[0], want, 1e-12);
        CHECK_NEAR(rig.Array(rig.masked)[1], 2 + (4 - 2) * 0.25, 1e-12);
        // No pulse yet: the inertializer passes the pose through.
        CHECK(rig.Array(rig.smoothed)[0] == rig.Array(rig.masked)[0]);
    }
    // 2. A phase-synced cross-fade from walk to run: the blend rises over
    // 30 ticks. The phase never jumps: the walk's time moves by between
    // one walk tick (1/60 s) and one run tick mapped to the walk (1/30 s)
    // each tick, and both clips stay at one phase throughout.
    double lastWalk = 30 * dt;
    for (int k = 1; k <= 30; ++k) {
        tick(0.25f + 0.75f * float(k) / 30.0f, false);
        double walkTime = 0, runTime = 0;
        CHECK(brain->GetClipTime(0, &walkTime) && brain->GetClipTime(1, &runTime));
        double advance = walkTime - lastWalk;
        if (advance < 0)
            advance += 1.0; // the walk wrapped
        CHECK(advance >= dt - 1e-9 && advance <= 2 * dt + 1e-9);
        CHECK_NEAR(walkTime / 1.0, runTime / 0.5, 2e-9);
        lastWalk = walkTime;
    }
    // Fully on the run: the masked pose is the run clip.
    CHECK(rig.Array(rig.masked)[0] == rig.Array(rig.runValues)[0]);
    CHECK(rig.Array(rig.masked)[1] == 4);

    // 3. An inertialized transition. Back at a low blend the pose is
    // near the walk; then Snap switches the mask to the run at once.
    for (int k = 0; k < 5; ++k)
        tick(0.0f, false);
    const size_t before = masked0.size() - 1;
    CHECK(host.resets == 0);
    tick(0.0f, true); // the switch
    const size_t at = masked0.size() - 1;
    // The brain raised the pulse: number 1, for 12 ticks = 0.2 s.
    Value written;
    CHECK(brain->GetLastRigWrite(kTrigger, &written) && written == Value::Int(1));
    // The un-smoothed pose jumped: from the walk (about its time, under
    // 1) to the run clip (up to 10).
    const double jump = std::fabs(masked0[at] - masked0[before]);
    CHECK(jump > 1.0);
    // The inertialized pose did not: on the tick of the switch it is the
    // pose of the tick before, exactly.
    CHECK(smoothed0[at] == smoothed0[before]);
    // It then closes on the new pose without ever stepping by more than a
    // fraction of the jump.
    for (int k = 1; k <= 12; ++k) {
        tick(0.0f, true);
        const size_t now = masked0.size() - 1;
        const double offset = std::fabs(smoothed0[now] - masked0[now]);
        const double previous = std::fabs(smoothed0[now - 1] - masked0[now - 1]);
        CHECK(offset <= previous + 1e-12);
        if (k < 12)
            CHECK(offset > 0);
    }
    // Twelve steps of 1/60 s sum to a rounding under 0.2 s, so the last
    // sliver of the offset goes on the next evaluation. On that tick the
    // pulse inputs, held for the blend, are handed back.
    tick(0.0f, true);
    CHECK(host.resets == 2);
    CHECK(!brain->GetLastRigWrite(kTrigger, &written));
    CHECK(smoothed0.back() == masked0.back());
    // Leaving Snap is an instant transition with no pulse: the pose
    // jumps, since nothing was asked to hide it.
    tick(0.0f, false);
    CHECK(std::fabs(smoothed0.back() - smoothed0[smoothed0.size() - 2]) > 1.0);
    CHECK(host.refused == 0 && host.sets > 300 && host.commits > 80);
}

} // namespace

int
main()
{
    TestRegistry();
    if (rigOpsTest::failures == 0) {
        TestPayloadCodecs();
        TestProgram();
        TestBrainDrivesProgram();
    }
    return rigOpsTest::Finish("brainRigOpsOps");
}
