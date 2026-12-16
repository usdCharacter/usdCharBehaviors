#ifndef BRAIN_RUNTIME_TESTS_TESTUTIL_H
#define BRAIN_RUNTIME_TESTS_TESTUTIL_H

/// Shared by the brainRuntime tests: a check macro, a builder that makes
/// Program structs by hand (the compiler is not a dependency here), a
/// Host that logs every call, and the scripted "kitchen sink" program the
/// determinism tests run.

#include "brainBinary/binary.h"
#include "brainOps/ops.h"
#include "brainRuntime/runtime.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace brainTest {

using namespace brain;

inline int &
Failures()
{
    static int failures = 0;
    return failures;
}

#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__,     \
                         __LINE__, #cond);                                  \
            ++brainTest::Failures();                                        \
        }                                                                   \
    } while (0)

#define CHECK_MSG(cond, ...)                                                \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s: ", __FILE__,     \
                         __LINE__, #cond);                                  \
            std::fprintf(stderr, __VA_ARGS__);                              \
            std::fprintf(stderr, "\n");                                     \
            ++brainTest::Failures();                                        \
        }                                                                   \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                               \
    do {                                                                    \
        const double _a = double(a), _b = double(b);                        \
        if (!(std::fabs(_a - _b) <= double(eps))) {                         \
            std::fprintf(stderr, "%s:%d: CHECK_NEAR failed: %s = %.9g, "    \
                                 "%s = %.9g\n",                             \
                         __FILE__, __LINE__, #a, _a, #b, _b);               \
            ++brainTest::Failures();                                        \
        }                                                                   \
    } while (0)

inline int
Finish(const char *name)
{
    if (Failures()) {
        std::fprintf(stderr, "%s: %d check(s) failed\n", name, Failures());
        return 1;
    }
    std::printf("%s: ok\n", name);
    return 0;
}

inline Ref
S(uint32_t slot)
{
    Ref r;
    r.kind = RefKind::Slot;
    r.index = slot;
    return r;
}

inline Ref
W(uint32_t wire)
{
    Ref r;
    r.kind = RefKind::Wire;
    r.index = wire;
    return r;
}

inline Ref
C(const Value &v)
{
    Ref r;
    r.kind = RefKind::Const;
    r.constant = v;
    return r;
}

inline Ref
CF(float v)
{
    return C(Value::Float(v));
}

inline Ref
CB(bool v)
{
    return C(Value::Bool(v));
}

/// Builds a Program by hand. Every Add returns the new index.
struct Builder {
    Program p;

    uint32_t Slot(const Value &initial, MergeRule merge = MergeRule::None)
    {
        SlotDef s;
        s.type = initial.type;
        s.initial = initial;
        s.merge = merge;
        s.label = "slot" + std::to_string(p.slots.size());
        p.slots.push_back(s);
        return uint32_t(p.slots.size() - 1);
    }
    uint32_t Source(int32_t priority, Arbitration arbitration = Arbitration::Override,
                    bool enabled = true, bool upstream = false)
    {
        SourceDef s;
        s.priority = priority;
        s.arbitration = arbitration;
        s.enabled = enabled;
        s.upstream = upstream;
        s.label = "source" + std::to_string(p.sources.size());
        p.sources.push_back(s);
        return uint32_t(p.sources.size() - 1);
    }
    /// An In channel of \p def's type filling \p slot.
    uint32_t Channel(uint32_t slot, const Value &def, const std::string &label = "")
    {
        ChannelDef c;
        c.type = def.type;
        c.slot = slot;
        c.defaultValue = def;
        c.label = label.empty() ? "channel" + std::to_string(p.channels.size()) : label;
        p.channels.push_back(c);
        return uint32_t(p.channels.size() - 1);
    }
    uint32_t OutChannel(uint32_t slot, const std::string &label)
    {
        ChannelDef c;
        c.type = p.slots[slot].type;
        c.direction = ChannelDirection::Out;
        c.slot = slot;
        c.defaultValue = Value::Zero(c.type);
        c.label = label;
        p.channels.push_back(c);
        return uint32_t(p.channels.size() - 1);
    }
    /// Adds an op; returns its first wire.
    uint32_t Op(const char *name, std::vector<Ref> inputs)
    {
        const OpInfo *info = FindOp(name);
        if (!info) {
            std::fprintf(stderr, "test builder: no op '%s'\n", name);
            std::exit(2);
        }
        OpDef op;
        uint32_t nameIndex = 0;
        for (; nameIndex < p.opNames.size(); ++nameIndex)
            if (p.opNames[nameIndex] == name)
                break;
        if (nameIndex == p.opNames.size())
            p.opNames.push_back(name);
        op.opName = nameIndex;
        op.opVersion = info->version;
        op.inputs = std::move(inputs);
        op.firstWire = uint32_t(p.wires.size());
        op.firstState = p.opStateWords;
        op.label = std::string(name) + "#" + std::to_string(p.ops.size());
        for (uint8_t k = 0; k < info->outputCount; ++k)
            p.wires.push_back(info->outputTypes[k]);
        p.opStateWords += info->stateWords;
        p.ops.push_back(op);
        return op.firstWire;
    }
    void Write(const Ref &source, uint32_t slot)
    {
        SlotWriteDef w;
        w.source = source;
        w.slot = slot;
        p.slotWrites.push_back(w);
    }
    /// The first machine added becomes the entry machine.
    uint32_t Machine(uint32_t parentState = kNone, uint32_t maxTransitions = 1)
    {
        MachineDef m;
        m.parentState = parentState;
        m.maxTransitionsPerTick = maxTransitions;
        m.label = "machine" + std::to_string(p.machines.size());
        p.machines.push_back(m);
        const uint32_t index = uint32_t(p.machines.size() - 1);
        if (parentState != kNone)
            p.states[parentState].childMachine = index;
        else if (p.entryMachine == kNone)
            p.entryMachine = index;
        return index;
    }
    /// The first state added to a machine is its initial state.
    uint32_t State(uint32_t machine, const std::string &label, uint32_t minTicks = 0,
                   bool resetOnEnter = true)
    {
        StateDef s;
        s.machine = machine;
        s.minTicks = minTicks;
        s.resetOnEnter = resetOnEnter;
        s.label = label;
        p.states.push_back(s);
        const uint32_t index = uint32_t(p.states.size() - 1);
        p.machines[machine].states.push_back(index);
        if (p.machines[machine].initialState == kNone)
            p.machines[machine].initialState = index;
        return index;
    }
    uint32_t Transition(uint32_t from, uint32_t to, const Ref &guard = Ref(),
                        uint32_t blendTicks = 0,
                        BlendCurve curve = BlendCurve::Linear,
                        bool interruptible = true)
    {
        TransitionDef t;
        t.to = to;
        t.guard = guard;
        t.blendTicks = blendTicks;
        t.curve = curve;
        t.interruptible = interruptible;
        t.label = p.states[from].label + "->" + p.states[to].label;
        p.transitions.push_back(t);
        const uint32_t index = uint32_t(p.transitions.size() - 1);
        p.states[from].transitions.push_back(index);
        return index;
    }
    uint32_t Output(const OutputDef &o)
    {
        p.outputs.push_back(o);
        if (p.outputs.back().label.empty())
            p.outputs.back().label = "output" + std::to_string(p.outputs.size() - 1);
        return uint32_t(p.outputs.size() - 1);
    }
    uint32_t Binding(const Ref &source, uint32_t rigInput, uint8_t hostKind)
    {
        OutputDef o;
        o.kind = OutputKind::RigBinding;
        o.source = source;
        o.rigInput = rigInput;
        o.hostKind = hostKind;
        return Output(o);
    }
    uint32_t Layer(float value, uint32_t fadeTicks, uint32_t rigInput, uint8_t hostKind)
    {
        OutputDef o;
        o.kind = OutputKind::LayerDrive;
        o.value = value;
        o.fadeTicks = fadeTicks;
        o.rigInput = rigInput;
        o.hostKind = hostKind;
        return Output(o);
    }
    uint32_t Event(const Ref &trigger, EventEdge edge, uint32_t windowTicks = 0,
                   std::vector<uint32_t> payload = {})
    {
        OutputDef o;
        o.kind = OutputKind::Event;
        o.trigger = trigger;
        o.edge = edge;
        o.windowTicks = windowTicks;
        o.payloadSlots = std::move(payload);
        return Output(o);
    }
    uint32_t Locomotion(const Ref &move, LocomotionMode mode, float maxSpeed,
                        float maxAccel)
    {
        OutputDef o;
        o.kind = OutputKind::Locomotion;
        o.move = move;
        o.mode = mode;
        o.maxSpeed = maxSpeed;
        o.maxAccel = maxAccel;
        return Output(o);
    }
    void OnEnter(uint32_t state, uint32_t output)
    {
        p.states[state].onEnter.push_back(output);
        p.outputs[output].always = false;
    }
    void OnUpdate(uint32_t state, uint32_t output)
    {
        p.states[state].onUpdate.push_back(output);
        p.outputs[output].always = false;
    }
    void OnExit(uint32_t state, uint32_t output)
    {
        p.states[state].onExit.push_back(output);
        p.outputs[output].always = false;
    }
    /// Validates and freezes. A program the validator refuses is a bug in
    /// the test, so it aborts.
    std::shared_ptr<const Program> Done() const
    {
        std::string error;
        if (!ValidateProgram(p, &error)) {
            std::fprintf(stderr, "test builder: invalid program: %s\n", error.c_str());
            std::exit(2);
        }
        return std::make_shared<const Program>(p);
    }
};

inline std::unique_ptr<Brain>
Make(const std::shared_ptr<const Program> &program, Host *host)
{
    std::string error;
    std::unique_ptr<Brain> brain = Brain::Create(program, host, &error);
    if (!brain) {
        std::fprintf(stderr, "Brain::Create failed: %s\n", error.c_str());
        std::exit(2);
    }
    return brain;
}

inline std::string
Num(double v)
{
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.9g", v);
    return buf;
}

/// Logs every host call in order, as text and as numbers.
class MockHost : public Host {
public:
    struct Call {
        std::string text;
        std::vector<double> data;
    };
    std::vector<Call> calls;
    /// What the rig holds as pushed: an input is here from its last Set
    /// until its next Reset, with that Set's text.
    std::map<uint32_t, std::string> rig;
    /// Set by the test before each Tick; sensor answers are a pure
    /// function of it, so a rolled-back run sees the same answers.
    uint64_t now = 0;
    /// Null: no sensor answers. Else called per query.
    bool (*answer)(uint64_t now, uint32_t sensor, Value *result,
                   float *confidence) = nullptr;

    bool SetRigInput(uint32_t input, uint8_t hostKind, const void *data) override
    {
        Call c;
        const char *tag = "?";
        switch (hostKind) {
        case 0: tag = "d"; c.data.push_back(*static_cast<const double *>(data)); break;
        case 1: tag = "f"; c.data.push_back(double(*static_cast<const float *>(data))); break;
        case 2: tag = "b"; c.data.push_back(*static_cast<const uint8_t *>(data)); break;
        case 3: tag = "i"; c.data.push_back(*static_cast<const int32_t *>(data)); break;
        case 4:
            tag = "m4d";
            for (int k = 0; k < 16; ++k)
                c.data.push_back(static_cast<const double *>(data)[k]);
            break;
        case 6:
            tag = "v3d";
            for (int k = 0; k < 3; ++k)
                c.data.push_back(static_cast<const double *>(data)[k]);
            break;
        case 7:
            tag = "v3f";
            for (int k = 0; k < 3; ++k)
                c.data.push_back(double(static_cast<const float *>(data)[k]));
            break;
        default: break;
        }
        c.text = "set " + std::to_string(input) + " " + tag;
        for (double v : c.data)
            c.text += " " + Num(v);
        rig[input] = c.text;
        calls.push_back(c);
        return true;
    }
    bool ResetRigInput(uint32_t input) override
    {
        rig.erase(input);
        calls.push_back({"reset " + std::to_string(input), {}});
        return true;
    }
    void CommitRigInputs() override { calls.push_back({"commit", {}}); }
    bool QuerySensor(uint32_t sensor, Value *result, float *confidence) override
    {
        calls.push_back({"query " + std::to_string(sensor), {}});
        return answer ? answer(now, sensor, result, confidence) : false;
    }
    void EmitEvent(uint32_t output, EventPhase phase, const Value *payload,
                   size_t payloadCount) override
    {
        Call c;
        c.text = "event " + std::to_string(output);
        if (phase != EventPhase::Fire)
            c.text += phase == EventPhase::Open ? " open" : " close";
        for (size_t k = 0; k < payloadCount; ++k) {
            const Value &v = payload[k];
            c.text += std::string(" ") + ValueTypeName(v.type) + "(";
            const int n = ValueTypeFloatCount(v.type);
            if (!n) {
                c.text += std::to_string(v.i);
                c.data.push_back(v.i);
            }
            for (int j = 0; j < n; ++j) {
                c.text += (j ? "," : "") + Num(v.f[j]);
                c.data.push_back(v.f[j]);
            }
            c.text += ")";
        }
        calls.push_back(c);
    }
    void MoveCapsule(const float velocity[3], float dt) override
    {
        Call c;
        c.data = {velocity[0], velocity[1], velocity[2], dt};
        c.text = "capsule " + Num(velocity[0]) + " " + Num(velocity[1]) + " " +
                 Num(velocity[2]);
        calls.push_back(c);
    }

    void OnDragReleased(uint32_t rigInput, const Value &value,
                        ManipCommit commit) override
    {
        Call c;
        c.text = "released " + std::to_string(rigInput) + " " +
                 ValueTypeName(value.type) + "(";
        const int n = ValueTypeFloatCount(value.type);
        if (!n) {
            c.text += std::to_string(value.i);
            c.data.push_back(value.i);
        }
        for (int j = 0; j < n; ++j) {
            c.text += (j ? "," : "") + Num(value.f[j]);
            c.data.push_back(value.f[j]);
        }
        c.text += ") commit " + std::to_string(unsigned(uint8_t(commit)));
        calls.push_back(c);
    }

    /// `rig` as one "; "-joined line, in input order.
    std::string Rig() const
    {
        std::string out;
        for (const auto &entry : rig)
            out += (out.empty() ? "" : "; ") + entry.second;
        return out;
    }

    /// The calls since the last Take, as one "; "-joined line.
    std::string Take()
    {
        std::string out;
        for (const Call &c : calls)
            out += (out.empty() ? "" : "; ") + c.text;
        calls.clear();
        return out;
    }
};

inline std::vector<uint8_t>
Snap(const Brain &brain)
{
    std::vector<uint8_t> bytes(brain.Snapshot(nullptr, 0));
    const size_t size = brain.Snapshot(bytes.data(), bytes.size());
    if (size != bytes.size()) {
        std::fprintf(stderr, "Snapshot size changed between calls\n");
        std::exit(2);
    }
    return bytes;
}

/// xorshift64*, for scripted inputs.
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed * 0x9e3779b97f4a7c15ull + 0x1234567ull)
    {
        if (!s)
            s = 1;
    }
    uint64_t Next()
    {
        s ^= s >> 12;
        s ^= s << 25;
        s ^= s >> 27;
        return s * 0x2545f4914f6cdd1dull;
    }
    /// Uniform in [0, 1).
    float Unit() { return float(Next() >> 40) * (1.0f / 16777216.0f); }
    bool Chance(float p) { return Unit() < p; }
    float Range(float lo, float hi) { return lo + (hi - lo) * Unit(); }
};

/// A program that uses every feature at once, and the script that feeds
/// it. Indices are fixed by construction order.
struct Sink {
    enum : uint32_t {
        // channels
        kMove = 0, kJump, kAim, kLook, kStatus,
        // taps
        kContact = 0, kVspeed, kFootPos,
        // rig inputs
        kLookInput = 0, kFootInput = 1, kCrouchInput = 2, kFidgetInput = 3,
        kAimInput = 5, kFreeInput = 99,
    };

    static std::shared_ptr<const Program> Build(uint64_t seed = 7)
    {
        Builder b;
        b.p.seed = seed;
        const uint32_t move = b.Slot(Value::Float2(0, 0));
        const uint32_t jump = b.Slot(Value::Bool(false));
        const uint32_t aim = b.Slot(Value::Float(0));
        const uint32_t look = b.Slot(Value::Quatf(0, 0, 0, 1));
        const uint32_t contact = b.Slot(Value::Bool(false));
        const uint32_t vspeed = b.Slot(Value::Float(0));
        const uint32_t footPos = b.Slot(Value::Float3(0, 0, 0));
        const uint32_t seen = b.Slot(Value::Float(0));
        const uint32_t counter = b.Slot(Value::Float(0));
        const uint32_t noise = b.Slot(Value::Float(0), MergeRule::Sum);
        const uint32_t held = b.Slot(Value::Bool(false));
        const uint32_t landOk = b.Slot(Value::Bool(false));

        b.Source(1, Arbitration::Override);
        b.Source(1, Arbitration::Blend);
        b.Source(0, Arbitration::Max);
        b.Source(5, Arbitration::Override, false);

        b.Channel(move, Value::Float2(0, 0), "move");
        b.p.channels.back().hasRange = true;
        b.p.channels.back().rangeMin = -1;
        b.p.channels.back().rangeMax = 1;
        b.Channel(jump, Value::Event(false), "jump");
        b.Channel(aim, Value::Float(0.5f), "aim");
        b.Channel(look, Value::Quatf(0, 0, 0, 1), "look");
        b.OutChannel(counter, "status");

        auto tap = [&b](uint32_t slot, TapReduce reduce, float confidence) {
            TapDef t;
            t.rigOpOutput = uint32_t(b.p.taps.size());
            t.slot = slot;
            t.reduce = reduce;
            t.confidence = confidence;
            t.label = "tap" + std::to_string(b.p.taps.size());
            b.p.taps.push_back(t);
        };
        tap(contact, TapReduce::Any, 1.0f);
        tap(vspeed, TapReduce::Latest, 1.0f);
        tap(footPos, TapReduce::Latest, 0.8f);

        SensorDef sensor;
        sensor.periodTicks = 5;
        sensor.resultSlot = seen;
        sensor.label = "sight";
        b.p.sensors.push_back(sensor);

        const uint32_t less = b.Op("compare.less", {S(vspeed), CF(0)});
        const uint32_t land = b.Op("bool.and", {S(contact), W(less)});
        const uint32_t rnd = b.Op("random.uniform", {CF(0), CF(1)});
        const uint32_t add = b.Op("math.add", {S(counter), CF(1)});
        const uint32_t dly = b.Op("delay.float", {W(add)});
        const uint32_t timer = b.Op("timer.elapsed", {S(contact)});
        const uint32_t mul = b.Op("math.mul", {W(rnd), S(aim)});
        const uint32_t fresh = b.Op("fresh.float", {S(vspeed), CF(0.1f)});
        const uint32_t rare = b.Op("compare.greater", {W(rnd), CF(0.97f)});
        const uint32_t seenMore = b.Op("math.add", {S(seen), W(dly)});

        b.Write(W(add), counter);
        b.Write(W(rnd), noise);
        b.Write(W(mul), noise);
        b.Write(W(seenMore), noise);
        b.Write(W(land), landOk);

        const uint32_t m0 = b.Machine(kNone, 2);
        const uint32_t ground = b.State(m0, "Ground", 0, false);
        const uint32_t jumpState = b.State(m0, "Jump", 9);
        const uint32_t landState = b.State(m0, "Land", 3);
        b.Transition(ground, jumpState, S(jump), 3, BlendCurve::Smoothstep);
        b.Transition(ground, landState, W(rare), 6, BlendCurve::EaseIn);
        b.Transition(jumpState, landState, W(land), 0);
        b.Transition(landState, ground, Ref(), 15, BlendCurve::Linear, false);
        const uint32_t m1 = b.Machine(ground, 1);
        const uint32_t idle = b.State(m1, "Idle");
        const uint32_t fidget = b.State(m1, "Fidget", 4);
        b.Transition(idle, fidget, W(fresh), 2, BlendCurve::EaseOut);
        b.Transition(fidget, idle, Ref(), 0);
        (void)idle;

        GoalDef g0;
        g0.score = S(aim);
        g0.commitTicks = 20;
        g0.enterState = ground;
        g0.label = "calm";
        b.p.goals.push_back(g0);
        GoalDef g1;
        g1.score = W(rnd);
        g1.weight = 0.9f;
        g1.commitTicks = 10;
        g1.enterState = jumpState;
        g1.label = "hop";
        b.p.goals.push_back(g1);

        const uint32_t lookBind = b.Binding(S(look), kLookInput, 4);
        b.p.outputs[lookBind].smoothing = 0.2f;
        const uint32_t plant = b.Binding(S(footPos), kFootInput, 6);
        b.p.outputs[plant].holdOnExit = true;
        b.OnEnter(landState, plant);
        const uint32_t lift = b.Binding(C(Value::Float3(0, 1, 0)), kFootInput, 6);
        b.p.outputs[lift].weight = S(aim);
        b.OnUpdate(jumpState, lift);
        const uint32_t crouch = b.Layer(1, 4, kCrouchInput, 0);
        b.OnEnter(landState, crouch);
        const uint32_t fidgetLayer = b.Layer(1, 2, kFidgetInput, 1);
        b.p.outputs[fidgetLayer].source = W(timer);
        b.OnUpdate(fidget, fidgetLayer);
        b.Locomotion(S(move), LocomotionMode::Capsule, 5, 10);
        b.Event(S(landOk), EventEdge::Rising, 0, {counter, footPos});
        const uint32_t left = b.Event(CB(true), EventEdge::Level);
        b.OnExit(jumpState, left);
        const uint32_t aimBind = b.Binding(S(aim), kAimInput, 0);
        b.p.outputs[aimBind].smoothing = 0.05f;
        b.Event(W(fresh), EventEdge::Level, 7);

        b.p.manipReleaseBlendTicks = 5;
        b.p.manipHeldSlot = held;
        return b.Done();
    }

    /// The inputs of \p tick, a pure function of the tick number.
    static void Feed(Brain &brain, uint64_t tick)
    {
        Rng r(tick);
        if (r.Chance(0.5f))
            brain.PushInput(kMove, uint32_t(r.Next() % 3),
                            Value::Float2(r.Range(-2, 2), r.Range(-2, 2)));
        if (r.Chance(0.3f))
            brain.PushInput(kMove, uint32_t(r.Next() % 3),
                            Value::Float2(r.Range(-2, 2), r.Range(-2, 2)));
        if (r.Chance(0.05f))
            brain.PushInput(kJump, 0, Value::Event(true));
        if (r.Chance(0.4f))
            brain.PushInput(kAim, uint32_t(r.Next() % 4), Value::Float(r.Unit()));
        if (r.Chance(0.2f)) {
            float q[4] = {r.Range(-1, 1), r.Range(-1, 1), r.Range(-1, 1), r.Range(0.1f, 1)};
            const float len = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
            brain.PushInput(kLook, uint32_t(r.Next() % 2),
                            Value::Quatf(q[0] / len, q[1] / len, q[2] / len, q[3] / len));
        }
        if (r.Chance(0.6f)) {
            const int feeds = 1 + int(r.Next() % 3);
            for (int k = 0; k < feeds; ++k)
                brain.FeedTap(kContact, Value::Bool(r.Chance(0.5f)));
        }
        if (r.Chance(0.7f))
            brain.FeedTap(kVspeed, Value::Float(r.Range(-3, 3)));
        if (r.Chance(0.5f))
            brain.FeedTap(kFootPos, Value::Float3(r.Range(-1, 1), 0, r.Range(-1, 1)));
        if (r.Chance(0.05f))
            brain.PushDrag(kFootInput, Value::Float3(r.Unit(), r.Unit(), r.Unit()), true);
        if (r.Chance(0.05f))
            brain.PushDrag(kFootInput, Value(), false);
        if (r.Chance(0.03f))
            brain.PushDrag(kFreeInput, Value::Float(r.Unit()), true);
        if (r.Chance(0.03f))
            brain.PushDrag(kFreeInput, Value(), false);
        if (r.Chance(0.03f))
            brain.PushDrag(kAimInput, Value::Float(r.Unit()), true);
        if (r.Chance(0.03f))
            brain.PushDrag(kAimInput, Value(), false);
    }

    static bool Answer(uint64_t now, uint32_t, Value *result, float *confidence)
    {
        if (now % 10 != 0)
            return false;
        *result = Value::Float(float(now) * 0.5f);
        *confidence = 0.9f;
        return true;
    }
};

} // namespace brainTest

#endif
