// One focused case per compile error and warning.

#include "testUtil.h"

#include "brainBinary/hostKinds.h"
#include "brainOps/ops.h"

#include <cmath>
#include <limits>

using namespace braintest;

namespace {

const Diagnostic::Severity kError = Diagnostic::Severity::Error;
const Diagnostic::Severity kWarning = Diagnostic::Severity::Warning;

/// A small valid brain the cases below break one way at a time:
/// slots flag (bool), speed (float), pos (float3); a machine Main with
/// states Idle and Run; two rig inputs and two rig op outputs.
struct Base : Builder {
    uint32_t flag, speed, pos, main, idle, run;
    Base()
    {
        d.rigInputCount = 2;
        d.rigOpOutputCount = 2;
        flag = Slot("flag", ValueType::Bool);
        speed = Slot("speed", ValueType::Float);
        pos = Slot("pos", ValueType::Float3);
        SlotWrite(DescRef::Const(Value::Bool(true)), flag);
        SlotWrite(DescRef::Const(Value::Float(1)), speed);
        SlotWrite(DescRef::Const(Value::Float3(1, 2, 3)), pos);
        main = Machine("Main");
        idle = State("Idle", main);
        run = State("Run", main);
        Transition("Go", idle, run, DescRef::Slot(flag));
    }
};

void
TestBaseIsClean()
{
    Base b;
    std::vector<Diagnostic> diags;
    Program p;
    CHECK(EXPECT_OK(b.d, &p, &diags));
    CHECK(diags.empty());
    // A null diagnostics list and a null program are both allowed.
    CHECK(Compile(b.d, nullptr, nullptr));
    // Diagnostics are appended, not replaced.
    diags.push_back({kWarning, "kept", "earlier"});
    CHECK(Compile(b.d, &p, &diags));
    CHECK(diags.size() == 1 && diags[0].code == "kept");
}

void
TestTickRateAndVersion()
{
    const double bad[] = {0.0, -60.0, 2000.0, 1000.5,
                          std::numeric_limits<double>::quiet_NaN(),
                          std::numeric_limits<double>::infinity()};
    for (double rate : bad) {
        Base b;
        b.d.tickRate = rate;
        EXPECT_ERROR(b.d, "tick-rate", "(0, 1000]");
        std::vector<Diagnostic> diags;
        Program p;
        Compile(b.d, &p, &diags);
        // Nothing but the tick rate is wrong, so nothing else is reported.
        CHECK_EQ(Count(diags, kError), 1);
    }
    const double good[] = {1000.0, 0.5, 24.0, 59.94};
    for (double rate : good) {
        Base b;
        b.d.tickRate = rate;
        Program p;
        if (EXPECT_OK(b.d, &p))
            CHECK(p.tickRate == rate);
    }
    Base v;
    v.d.formatVersion = kBrainFormatVersion + 1;
    EXPECT_ERROR(v.d, "format-version", "format version");
    v.d.formatVersion = 0;
    EXPECT_ERROR(v.d, "format-version", "format version 0");
}

void
TestOps()
{
    {
        Base b;
        b.Node("Mystery", "math.frobnicate");
        EXPECT_ERROR(b.d, "unknown-op", "'Mystery'", "math.frobnicate");
    }
    {
        Base b;
        const uint32_t n = b.Node("Future", "bool.not", {DescRef::Slot(b.flag)});
        b.d.nodes[n].opVersion = 2;
        EXPECT_ERROR(b.d, "unknown-op", "'Future'", "bool.not", "version 2");
        b.d.nodes[n].opVersion = 0;
        EXPECT_ERROR(b.d, "unknown-op", "'Future'", "version 0");
        b.d.nodes[n].opVersion = 1;
        EXPECT_OK(b.d, nullptr);
    }
    { // only the registered version compiles: there is no op upgrader
        OpInfo info;
        info.name = "test.versioned";
        info.version = 3;
        info.inputCount = 1;
        info.inputTypes[0] = ValueType::Bool;
        info.inputDefaults[0] = Value::Bool(false);
        info.inputNames[0] = "a";
        info.outputCount = 1;
        info.outputTypes[0] = ValueType::Bool;
        info.outputNames[0] = "result";
        info.kernel = [](const OpContext &, const Value *in, Value *out) {
            out[0] = in[0];
        };
        CHECK(RegisterOp(info));
        Base b;
        const uint32_t n = b.Node("Old", "test.versioned", {DescRef::Slot(b.flag)});
        for (uint16_t version : {uint16_t(1), uint16_t(2)}) {
            b.d.nodes[n].opVersion = version;
            const std::string authored =
                "authored for version " + std::to_string(version);
            EXPECT_ERROR(b.d, "unknown-op", "'Old'", "'test.versioned'",
                         authored.c_str(), "registry has version 3",
                         "op upgrades are not supported yet");
        }
        b.d.nodes[n].opVersion = 4;
        EXPECT_ERROR(b.d, "unknown-op", "'Old'", "version 4",
                     "registry holds version 3");
        b.d.nodes[n].opVersion = 3;
        Program p;
        if (EXPECT_OK(b.d, &p))
            CHECK_EQ(p.ops[0].opVersion, 3);
        // A refused version is reported once; refs to the node add nothing.
        b.d.nodes[n].opVersion = 2;
        b.Node("User", "bool.not", {DescRef::Node(n)});
        std::vector<Diagnostic> diags;
        CHECK(!Compile(b.d, &p, &diags));
        CHECK_EQ(Count(diags, kError), 1);
    }
    { // an unknown op is reported once; refs to it add nothing
        Base b;
        b.Node("Mystery", "nope");
        b.Node("User", "bool.not", {DescRef::Node(0)});
        std::vector<Diagnostic> diags;
        Program p;
        CHECK(!Compile(b.d, &p, &diags));
        CHECK_EQ(Count(diags, kError), 1);
    }
    { // too many inputs
        Base b;
        b.Node("Wide", "bool.not", {DescRef::Slot(b.flag), DescRef::Slot(b.flag)});
        EXPECT_ERROR(b.d, "bad-index", "'Wide'", "bool.not", "2 inputs");
    }
    { // refs outside their tables
        Base b;
        b.Node("LostSlot", "bool.not", {DescRef::Slot(77)});
        EXPECT_ERROR(b.d, "bad-index", "'LostSlot'", "slot 77");
        Base c;
        c.Node("LostNode", "bool.not", {DescRef::Node(9)});
        EXPECT_ERROR(c.d, "bad-index", "'LostNode'", "node 9");
        Base e;
        e.Node("Src", "bool.not", {DescRef::Slot(e.flag)});
        e.Node("LostOutput", "bool.not", {DescRef::Node(0, 1)});
        EXPECT_ERROR(e.d, "bad-index", "'LostOutput'", "'Src'", "output 1");
        Base f; // output 1 exists on vec.break2
        const uint32_t v = f.Slot("vec", ValueType::Float2);
        f.SlotWrite(DescRef::Const(Value::Float2(1, 2)), v);
        f.Node("Split", "vec.break2", {DescRef::Slot(v)});
        f.Node("Neg", "math.neg", {DescRef::Node(0, 1)});
        EXPECT_OK(f.d, nullptr);
        f.d.nodes[1].inputs[0].output = 2;
        EXPECT_ERROR(f.d, "bad-index", "'Neg'", "'Split'", "output 2");
    }
    { // input types
        Base b;
        b.Node("Mixed", "bool.not", {DescRef::Slot(b.speed)});
        EXPECT_ERROR(b.d, "type-mismatch", "'Mixed'", "'speed'", "float", "bool");
        Base c;
        c.Node("Cmp", "compare.less", {DescRef::Slot(c.speed)});
        c.Node("Add", "math.add", {DescRef::Node(0)});
        EXPECT_ERROR(c.d, "type-mismatch", "'Add'", "'Cmp'");
        Base e; // a constant must have the exact type
        e.Node("IntConst", "math.neg", {DescRef::Const(Value::Int(3))});
        EXPECT_ERROR(e.d, "type-mismatch", "'IntConst'", "int", "float");
        Base f; // an event slot is not a bool
        const uint32_t ev = f.Slot("fired", ValueType::Event);
        f.Node("FromEvent", "bool.fromEvent", {DescRef::Slot(ev)});
        EXPECT_OK(f.d, nullptr);
        f.Node("NotEvent", "bool.not", {DescRef::Slot(ev)});
        EXPECT_ERROR(f.d, "type-mismatch", "'NotEvent'", "'fired'", "event");
    }
}

void
TestSlotsAndChannels()
{
    { // initial value of another type
        Base b;
        b.d.slots[b.flag].initial = Value::Int(1);
        EXPECT_ERROR(b.d, "type-mismatch", "'flag'", "int");
        Base c; // an authored initial is kept
        c.d.slots[c.speed].initial = Value::Float(2.5f);
        Program p;
        if (EXPECT_OK(c.d, &p))
            CHECK(p.slots[c.speed].initial == Value::Float(2.5f));
        Base e;
        e.d.slots[e.pos].type = ValueType(31);
        EXPECT_ERROR(e.d, "bad-value", "'pos'", "unknown type");
    }
    { // channel and slot
        Base b;
        b.Source("Player", SourceKind::Player, 0);
        const uint32_t s = b.Slot("jump", ValueType::Bool);
        const uint32_t e = b.Slot("fire", ValueType::Event);
        b.Channel("Jump", ValueType::Event, s); // event fills bool
        b.Channel("Fire", ValueType::Event, e); // or event
        b.Channel("Speed", ValueType::Float, b.speed, ChannelDirection::Out);
        Program p;
        std::vector<Diagnostic> diags;
        if (EXPECT_OK(b.d, &p, &diags)) {
            CHECK(diags.empty());
            CHECK(p.channels[0].defaultValue == Value::Event(false));
            CHECK(p.channels[2].direction == ChannelDirection::Out);
        }

        Base c;
        const uint32_t f = c.Slot("aim", ValueType::Float);
        c.Channel("Aim", ValueType::Event, f);
        EXPECT_ERROR(c.d, "type-mismatch", "'Aim'", "'aim'", "event", "float");
        Base g; // a bool channel does not fill an event slot
        const uint32_t ev = g.Slot("fired", ValueType::Event);
        g.Channel("Fired", ValueType::Bool, ev);
        EXPECT_ERROR(g.d, "type-mismatch", "'Fired'", "'fired'");
        Base h;
        const uint32_t f2 = h.Slot("look", ValueType::Float2);
        h.Channel("Look", ValueType::Float3, f2);
        EXPECT_ERROR(h.d, "type-mismatch", "'Look'", "'look'", "float3", "float2");
        Base i;
        i.Channel("Lost", ValueType::Float, 50);
        EXPECT_ERROR(i.d, "bad-index", "'Lost'", "slot 50");
        Base j;
        j.Channel("Unset", ValueType::Float, kNone, ChannelDirection::Out);
        EXPECT_ERROR(j.d, "bad-index", "'Unset'");
    }
    { // defaults and ranges
        Base b;
        b.Source("Player", SourceKind::Player, 0);
        const uint32_t s = b.Slot("throttle", ValueType::Float);
        const uint32_t ch = b.Channel("Throttle", ValueType::Float, s);
        b.d.channels[ch].hasDefault = true;
        b.d.channels[ch].defaultValue = Value::Float(0.25f);
        b.d.channels[ch].hasRange = true;
        b.d.channels[ch].rangeMin = 0;
        b.d.channels[ch].rangeMax = 1;
        Program p;
        if (EXPECT_OK(b.d, &p)) {
            CHECK(p.channels[ch].defaultValue == Value::Float(0.25f));
            CHECK(p.channels[ch].hasRange && p.channels[ch].rangeMax == 1.0f);
        }
        b.d.channels[ch].defaultValue = Value::Bool(true);
        EXPECT_ERROR(b.d, "type-mismatch", "'Throttle'", "default", "bool");
        b.d.channels[ch].defaultValue = Value::Float(0);
        b.d.channels[ch].rangeMin = 2;
        EXPECT_ERROR(b.d, "bad-value", "'Throttle'", "range");
        b.d.channels[ch].rangeMin = std::numeric_limits<float>::quiet_NaN();
        EXPECT_ERROR(b.d, "bad-value", "'Throttle'", "range");

        Base c;
        c.Source("Player", SourceKind::Player, 0);
        const uint32_t bs = c.Slot("crouch", ValueType::Bool);
        const uint32_t bc = c.Channel("Crouch", ValueType::Bool, bs);
        c.d.channels[bc].hasRange = true;
        c.d.channels[bc].rangeMax = 1;
        EXPECT_ERROR(c.d, "type-mismatch", "'Crouch'", "range");
    }
}

void
TestSlotWriters()
{
    { // a channel and a tap
        Base b;
        b.Source("Player", SourceKind::Player, 0);
        const uint32_t s = b.Slot("contact", ValueType::Bool);
        b.Channel("Contact", ValueType::Bool, s);
        b.Tap("FootTap", 0, ValueType::Bool, s);
        b.Node("Use", "bool.not", {DescRef::Slot(s)});
        EXPECT_ERROR(b.d, "slot-writers", "'contact'", "'Contact'", "'FootTap'");
        // The same two writers under a merge rule are fine.
        b.d.slots[s].merge = MergeRule::Or;
        Program p;
        if (EXPECT_OK(b.d, &p))
            CHECK(p.slots[s].merge == MergeRule::Or);
    }
    { // every writer kind counts
        Base b;
        const uint32_t s = b.Slot("held", ValueType::Bool);
        b.d.manipHeldSlot = s;
        Program p;
        if (EXPECT_OK(b.d, &p))
            CHECK_EQ(p.manipHeldSlot, s);
        b.SlotWrite(DescRef::Slot(b.flag), s);
        EXPECT_ERROR(b.d, "slot-writers", "'held'", "slot write #3", "manip held");

        Base c;
        const uint32_t r = c.Slot("seen", ValueType::Float);
        c.Sensor("Eyes", r, 10);
        c.Sensor("Ears", r, 10);
        EXPECT_ERROR(c.d, "slot-writers", "'seen'", "'Eyes'", "'Ears'");
        c.d.slots[r].merge = MergeRule::Max;
        EXPECT_OK(c.d, nullptr);

        Base e; // two slot writes
        e.SlotWrite(DescRef::Const(Value::Float(2)), e.speed);
        EXPECT_ERROR(e.d, "slot-writers", "'speed'", "slot write #1",
                     "slot write #3");
        e.d.slots[e.speed].merge = MergeRule::Sum;
        EXPECT_OK(e.d, nullptr);
    }
    { // an out channel reads; it is not a writer
        Base b;
        b.Channel("SpeedOut", ValueType::Float, b.speed, ChannelDirection::Out);
        b.Channel("SpeedOut2", ValueType::Float, b.speed, ChannelDirection::Out);
        EXPECT_OK(b.d, nullptr);
    }
    { // merge rules and slot types
        const struct { MergeRule rule; ValueType type; bool ok; } cases[] = {
            {MergeRule::Max, ValueType::Float, true},
            {MergeRule::Max, ValueType::Int, true},
            {MergeRule::Max, ValueType::Bool, false},
            {MergeRule::Max, ValueType::Float2, false},
            {MergeRule::Or, ValueType::Bool, true},
            {MergeRule::Or, ValueType::Int, false},
            {MergeRule::Or, ValueType::Event, false},
            {MergeRule::Sum, ValueType::Float, true},
            {MergeRule::Sum, ValueType::Float2, true},
            {MergeRule::Sum, ValueType::Float3, true},
            {MergeRule::Sum, ValueType::Int, true},
            {MergeRule::Sum, ValueType::Quatf, false},
            {MergeRule::Sum, ValueType::Bool, false},
        };
        for (const auto &c : cases) {
            Base b;
            const uint32_t s = b.Slot("merged", c.type, c.rule);
            b.SlotWrite(DescRef::Const(Value::Zero(c.type)), s);
            if (c.ok)
                EXPECT_OK(b.d, nullptr);
            else
                EXPECT_ERROR(b.d, "type-mismatch", "'merged'", "merge rule",
                             ValueTypeName(c.type));
        }
    }
    { // slot writes: index, type, missing source
        Base b;
        b.SlotWrite(DescRef::Slot(b.flag), 99);
        EXPECT_ERROR(b.d, "bad-index", "slot write #3", "slot 99");
        Base c;
        const uint32_t s = c.Slot("target", ValueType::Float);
        c.SlotWrite(DescRef::Slot(c.flag), s);
        EXPECT_ERROR(c.d, "type-mismatch", "'target'", "'flag'", "bool", "float");
        Base e;
        const uint32_t t = e.Slot("target", ValueType::Float);
        e.SlotWrite(DescRef(), t);
        EXPECT_ERROR(e.d, "bad-value", "'target'", "no source");
    }
}

void
TestTransitionsAndTimes()
{
    { // guard must be bool
        Base b;
        b.Transition("Bad", b.run, b.idle, DescRef::Slot(b.speed));
        EXPECT_ERROR(b.d, "type-mismatch", "'Bad'", "guard", "'speed'");
        Base c;
        c.Transition("Lost", c.run, c.idle, DescRef::Slot(64));
        EXPECT_ERROR(c.d, "bad-index", "'Lost'", "guard", "slot 64");
        Base e; // a constant guard is allowed
        e.Transition("Always", e.run, e.idle, DescRef::Const(Value::Bool(true)));
        EXPECT_OK(e.d, nullptr);
    }
    { // negative and non-finite times
        Base b;
        b.d.transitions[0].blendTime = -0.1;
        EXPECT_ERROR(b.d, "bad-value", "'Go'", "blend time");
        Base c;
        c.d.states[c.run].minDuration = std::numeric_limits<double>::quiet_NaN();
        EXPECT_ERROR(c.d, "bad-value", "'Run'", "minimum duration");
        Base e;
        e.d.manipReleaseBlend = std::numeric_limits<double>::infinity();
        EXPECT_ERROR(e.d, "bad-value", "manip release blend");
        Base f;
        f.d.transitions[0].blendTime = 1e9; // more ticks than fit
        EXPECT_ERROR(f.d, "bad-value", "'Go'", "blend time");
    }
    { // rounding: nearest tick, and under half a tick is 0
        const struct { double rate, seconds; uint32_t ticks; } cases[] = {
            {60, 0.1, 6},   {60, 0.15, 9},  {60, 0.25, 15},   {60, 0.08, 5},
            {60, 0, 0},     {60, 0.008, 0}, {60, 0.0084, 1},  {60, 1.0 / 120, 1},
            {60, 0.02, 1},  {60, 0.03, 2},  {30, 0.1, 3},     {24, 0.1, 2},
            {1000, 0.0004, 0}, {1000, 0.0006, 1}, {0.5, 1, 1}, {0.5, 0.9, 0},
        };
        for (const auto &c : cases) {
            Base b;
            b.d.tickRate = c.rate;
            b.d.transitions[0].blendTime = c.seconds;
            b.d.states[b.run].minDuration = c.seconds;
            b.d.manipReleaseBlend = c.seconds;
            Program p;
            if (!EXPECT_OK(b.d, &p))
                continue;
            CHECK_EQ(p.transitions[0].blendTicks, c.ticks);
            CHECK_EQ(p.states[b.run].minTicks, c.ticks);
            CHECK_EQ(p.manipReleaseBlendTicks, c.ticks);
        }
    }
    { // state output lists
        Base b;
        b.d.states[b.idle].onExit = {4};
        EXPECT_ERROR(b.d, "bad-index", "'Idle'", "onExit", "output 4");
    }
}

void
TestOutputs()
{
    { // always flags from all three lists
        Base b;
        const uint32_t a = b.LayerDrive("OnEnter", 0, kHostKindFloat, 1);
        const uint32_t u = b.LayerDrive("OnUpdate", 0, kHostKindFloat, 1);
        const uint32_t x = b.LayerDrive("OnExit", 0, kHostKindFloat, 1);
        const uint32_t free = b.LayerDrive("Free", 1, kHostKindDouble, 1);
        b.d.states[b.idle].onEnter = {a};
        b.d.states[b.run].onUpdate = {u};
        b.d.states[b.run].onExit = {x};
        Program p;
        if (EXPECT_OK(b.d, &p)) {
            CHECK(!p.outputs[a].always && !p.outputs[u].always &&
                  !p.outputs[x].always);
            CHECK(p.outputs[free].always);
            CHECK(p.states[b.run].onUpdate == (std::vector<uint32_t>{u}));
            CHECK(p.states[b.run].onExit == (std::vector<uint32_t>{x}));
        }
    }
    { // rig binding
        Base b;
        const uint32_t o = b.RigBinding("Bind", DescRef::Slot(b.pos), 1,
                                        kHostKindVec3f);
        b.d.outputs[o].weight = DescRef::Slot(b.speed);
        b.d.outputs[o].smoothing = 0.125;
        b.d.outputs[o].holdOnExit = true;
        Program p;
        if (EXPECT_OK(b.d, &p)) {
            CHECK(p.outputs[o].weight.kind == RefKind::Slot);
            CHECK(p.outputs[o].smoothing == 0.125f); // stays seconds
            CHECK(p.outputs[o].holdOnExit);
        }
        b.d.outputs[o].weight = DescRef::Slot(b.flag);
        EXPECT_ERROR(b.d, "type-mismatch", "'Bind'", "weight", "'flag'");
        b.d.outputs[o].weight = DescRef();
        b.d.outputs[o].source = DescRef();
        EXPECT_ERROR(b.d, "bad-value", "'Bind'", "no source");
        b.d.outputs[o].source = DescRef::Slot(b.pos);
        b.d.outputs[o].rigInput = 2;
        EXPECT_ERROR(b.d, "bad-index", "'Bind'", "rig input 2");
        b.d.outputs[o].rigInput = kNone;
        EXPECT_ERROR(b.d, "bad-index", "'Bind'", "rig input none");
        b.d.outputs[o].rigInput = 0;
        b.d.outputs[o].hostKind = kHostKindDouble;
        EXPECT_ERROR(b.d, "type-mismatch", "'Bind'", "float3", "double");
        b.d.outputs[o].hostKind = kHostKindVec3fArray;
        EXPECT_ERROR(b.d, "type-mismatch", "'Bind'", "float3", "vec3f[]");
        b.d.outputs[o].hostKind = kHostKindMatrix4d;
        b.d.outputs[o].smoothing = -1;
        EXPECT_ERROR(b.d, "bad-value", "'Bind'", "smoothing");
        b.d.outputs[o].smoothing = 0;
        b.d.outputs[o].source = DescRef::Const(Value::Quatf(0, 0, 0, 1));
        EXPECT_OK(b.d, nullptr);
    }
    { // layer drive
        Base b;
        const uint32_t o = b.LayerDrive("Layer", 0, kHostKindDouble, 0.5);
        b.d.outputs[o].source = DescRef::Slot(b.speed);
        b.d.outputs[o].fadeTime = 0.5;
        b.d.outputs[o].rangeMin = -2;
        b.d.outputs[o].rangeMax = 2;
        Program p;
        if (EXPECT_OK(b.d, &p)) {
            CHECK_EQ(p.outputs[o].fadeTicks, 30u);
            CHECK(p.outputs[o].rangeMin == -2.0f && p.outputs[o].rangeMax == 2.0f);
            CHECK(p.outputs[o].value == 0.5f);
        }
        b.d.outputs[o].source = DescRef::Slot(b.flag);
        EXPECT_ERROR(b.d, "type-mismatch", "'Layer'", "source", "'flag'");
        b.d.outputs[o].source = DescRef();
        b.d.outputs[o].rangeMin = 3;
        EXPECT_ERROR(b.d, "bad-value", "'Layer'", "range");
        b.d.outputs[o].rangeMin = 0;
        b.d.outputs[o].rigInput = 5;
        EXPECT_ERROR(b.d, "bad-index", "'Layer'", "rig input 5");
        b.d.outputs[o].rigInput = 0;
        b.d.outputs[o].hostKind = kHostKindBool;
        EXPECT_ERROR(b.d, "type-mismatch", "'Layer'", "bool");
        b.d.outputs[o].hostKind = kHostKindFloat;
        b.d.outputs[o].fadeTime = -1;
        EXPECT_ERROR(b.d, "bad-value", "'Layer'", "fade time");
        b.d.outputs[o].fadeTime = std::numeric_limits<double>::infinity();
        EXPECT_ERROR(b.d, "bad-value", "'Layer'", "fade time");
    }
    { // event
        Base b;
        const uint32_t o = b.Event("Footstep", DescRef::Slot(b.flag));
        b.d.outputs[o].window = 0.1;
        b.d.outputs[o].edge = EventEdge::Falling;
        b.d.outputs[o].payloadSlots = {b.pos, b.speed};
        Program p;
        if (EXPECT_OK(b.d, &p)) {
            CHECK_EQ(p.outputs[o].windowTicks, 6u);
            CHECK(p.outputs[o].edge == EventEdge::Falling);
            CHECK(p.outputs[o].payloadSlots ==
                  (std::vector<uint32_t>{b.pos, b.speed}));
        }
        b.d.outputs[o].payloadSlots = {b.pos, 30};
        EXPECT_ERROR(b.d, "bad-index", "'Footstep'", "payload slot 30");
        b.d.outputs[o].payloadSlots.clear();
        b.d.outputs[o].trigger = DescRef::Slot(b.speed);
        EXPECT_ERROR(b.d, "type-mismatch", "'Footstep'", "trigger", "'speed'");
        b.d.outputs[o].trigger = DescRef();
        EXPECT_ERROR(b.d, "bad-value", "'Footstep'", "no trigger");
        b.d.outputs[o].trigger = DescRef::Slot(b.flag);
        b.d.outputs[o].window = -0.5;
        EXPECT_ERROR(b.d, "bad-value", "'Footstep'", "window");
    }
    { // locomotion
        Base b;
        const uint32_t o = b.Locomotion("Walk", DescRef::Slot(b.pos));
        b.d.outputs[o].rootInput = 1;
        b.d.outputs[o].rootHostKind = kHostKindMatrix4d;
        Program p;
        if (EXPECT_OK(b.d, &p)) {
            CHECK_EQ(p.outputs[o].rootInput, 1u);
            CHECK_EQ(p.outputs[o].rootHostKind, kHostKindMatrix4d);
        }
        b.d.outputs[o].rootInput = 2;
        EXPECT_ERROR(b.d, "bad-index", "'Walk'", "root input 2");
        b.d.outputs[o].rootInput = kNone;
        b.d.outputs[o].move = DescRef::Slot(b.speed);
        EXPECT_ERROR(b.d, "type-mismatch", "'Walk'", "move", "'speed'");
        b.d.outputs[o].move = DescRef();
        EXPECT_ERROR(b.d, "bad-value", "'Walk'", "no move");
        b.d.outputs[o].move = DescRef::Slot(b.pos);
        b.d.outputs[o].maxSpeed = -1;
        EXPECT_ERROR(b.d, "bad-value", "'Walk'", "max speed");
    }
    { // a root input takes the velocity: vec3d, vec3f or matrix4d
        for (LocomotionMode mode :
             {LocomotionMode::RootMotion, LocomotionMode::Capsule,
              LocomotionMode::Procedural, LocomotionMode::Learned}) {
            Base b;
            const uint32_t o = b.Locomotion("Walk", DescRef::Slot(b.pos));
            b.d.outputs[o].mode = mode;
            b.d.outputs[o].rootInput = 1;
            for (uint8_t kind = 0; kind <= kHostKindCount; ++kind) {
                b.d.outputs[o].rootHostKind = kind;
                if (kind == kHostKindVec3d || kind == kHostKindVec3f ||
                    kind == kHostKindMatrix4d)
                    EXPECT_OK(b.d, nullptr);
                else
                    EXPECT_ERROR(b.d, "type-mismatch", "'Walk'", "root input",
                                 HostKindName(kind),
                                 "must be vec3d, vec3f or matrix4d");
            }
            // With no root input the kind is not looked at.
            b.d.outputs[o].rootInput = kNone;
            b.d.outputs[o].rootHostKind = kHostKindToken;
            EXPECT_OK(b.d, nullptr);
        }
    }
    { // outputs sharing a rig input: what stays legal
        Base b;
        b.RigBinding("A", DescRef::Slot(b.speed), 0, kHostKindDouble);
        b.RigBinding("B", DescRef::Const(Value::Float(2)), 0, kHostKindDouble);
        b.RigBinding("C", DescRef::Slot(b.speed), 0, kHostKindDouble);
        b.LayerDrive("L1", 1, kHostKindFloat, 1);
        b.LayerDrive("L2", 1, kHostKindFloat, 0.5);
        std::vector<Diagnostic> diags;
        CHECK(EXPECT_OK(b.d, nullptr, &diags));
        CHECK(diags.empty());
    }
    { // ...agreeing on the input's kind
        Base b;
        b.RigBinding("Scalar", DescRef::Slot(b.speed), 0, kHostKindDouble);
        b.RigBinding("Other", DescRef::Slot(b.pos), 1, kHostKindVec3d);
        b.RigBinding("Narrow", DescRef::Slot(b.speed), 0, kHostKindFloat);
        EXPECT_ERROR(b.d, "type-mismatch", "'Scalar'", "'Narrow'", "rig input 0",
                     "double", "float");
        Base l;
        l.LayerDrive("L1", 1, kHostKindFloat, 1);
        l.LayerDrive("L2", 1, kHostKindDouble, 1);
        EXPECT_ERROR(l.d, "type-mismatch", "'L1'", "'L2'", "rig input 1");
    }
    { // ...and, for bindings, on the value type: they blend
        Base b;
        const uint32_t turn = b.Slot("turn", ValueType::Quatf);
        b.SlotWrite(DescRef::Const(Value::Quatf(0, 0, 0, 1)), turn);
        b.RigBinding("Move", DescRef::Slot(b.pos), 1, kHostKindMatrix4d);
        b.RigBinding("Turn", DescRef::Slot(turn), 1, kHostKindMatrix4d);
        EXPECT_ERROR(b.d, "type-mismatch", "'Move'", "'Turn'", "rig input 1",
                     "float3", "quatf");
    }
    { // output kinds may not share an input
        Base b;
        b.RigBinding("Bind", DescRef::Slot(b.speed), 0, kHostKindDouble);
        b.LayerDrive("Layer", 0, kHostKindDouble, 1);
        EXPECT_ERROR(b.d, "shared-rig-input", "'Bind'", "'Layer'", "rig input 0",
                     "a rig binding", "a layer drive");
        Base r;
        const uint32_t walk = r.Locomotion("Walk", DescRef::Slot(r.pos));
        r.d.outputs[walk].rootInput = 1;
        r.d.outputs[walk].rootHostKind = kHostKindVec3d;
        r.RigBinding("Bind", DescRef::Slot(r.pos), 1, kHostKindVec3d);
        EXPECT_ERROR(r.d, "shared-rig-input", "'Walk'", "'Bind'", "rig input 1",
                     "a locomotion root", "a rig binding");
        Base d;
        const uint32_t root = d.Locomotion("Walk", DescRef::Slot(d.pos));
        d.d.outputs[root].rootInput = 0;
        d.d.outputs[root].rootHostKind = kHostKindVec3d;
        d.LayerDrive("Layer", 0, kHostKindDouble, 1);
        EXPECT_ERROR(d.d, "shared-rig-input", "'Walk'", "'Layer'");
        // Every later output on the input is reported against the first.
        b.LayerDrive("Layer2", 0, kHostKindDouble, 1);
        std::vector<Diagnostic> diags;
        Program p;
        CHECK(!Compile(b.d, &p, &diags));
        CHECK(Has(diags, kError, "shared-rig-input", {"'Bind'", "'Layer'"}));
        CHECK(Has(diags, kError, "shared-rig-input", {"'Bind'", "'Layer2'"}));
        CHECK_EQ(Count(diags, kError), 2);
    }
    { // an event's stray rigInput shares nothing
        Base b;
        b.RigBinding("Bind", DescRef::Slot(b.speed), 0, kHostKindDouble);
        const uint32_t e = b.Event("Ping", DescRef::Slot(b.flag));
        b.d.outputs[e].rigInput = 0;
        b.d.outputs[e].rootInput = 0;
        const uint32_t walk = b.Locomotion("Walk", DescRef::Slot(b.pos));
        b.d.outputs[walk].rigInput = 0;
        EXPECT_OK(b.d, nullptr);
    }
    { // unknown kind
        Base b;
        OutputDesc o;
        o.label = "Odd";
        o.kind = OutputKind(9);
        b.Output(o);
        EXPECT_ERROR(b.d, "bad-value", "'Odd'", "unknown kind");
    }
    { // fields another kind owns are neither checked nor copied
        Base b;
        const uint32_t o = b.Event("Ping", DescRef::Slot(b.flag));
        b.d.outputs[o].source = DescRef::Slot(900);
        b.d.outputs[o].rigInput = 77;
        b.d.outputs[o].fadeTime = -3;
        Program p;
        if (EXPECT_OK(b.d, &p)) {
            CHECK(p.outputs[o].source.kind == RefKind::None);
            CHECK_EQ(p.outputs[o].rigInput, kNone);
            CHECK_EQ(p.outputs[o].fadeTicks, 0u);
        }
    }
}

void
TestTapsSensorsGoalsManip()
{
    { // taps
        Base b;
        const uint32_t s = b.Slot("height", ValueType::Float);
        const uint32_t t = b.Tap("HeightTap", 1, ValueType::Float, s);
        b.d.taps[t].reduce = TapReduce::Min;
        b.d.taps[t].confidence = 0.75f;
        b.Node("Use", "math.neg", {DescRef::Slot(s)});
        Program p;
        if (EXPECT_OK(b.d, &p)) {
            CHECK(p.taps[t].reduce == TapReduce::Min);
            CHECK(p.taps[t].confidence == 0.75f);
            CHECK_EQ(p.taps[t].rigOpOutput, 1u);
        }
        b.d.taps[t].type = ValueType::Bool; // the tap/slot mismatch
        EXPECT_ERROR(b.d, "type-mismatch", "'HeightTap'", "'height'", "bool",
                     "float");
        b.d.taps[t].type = ValueType::Float;
        b.d.taps[t].reduce = TapReduce::Any;
        EXPECT_ERROR(b.d, "type-mismatch", "'HeightTap'", "any/all");
        b.d.taps[t].reduce = TapReduce::Latest;
        b.d.taps[t].rigOpOutput = 2;
        EXPECT_ERROR(b.d, "bad-index", "'HeightTap'", "rig op output 2");
        b.d.taps[t].rigOpOutput = kNone;
        EXPECT_ERROR(b.d, "bad-index", "'HeightTap'", "rig op output none");
        b.d.taps[t].rigOpOutput = 0;
        b.d.taps[t].slot = 21;
        EXPECT_ERROR(b.d, "bad-index", "'HeightTap'", "slot 21");
        b.d.taps[t].slot = s;
        b.d.taps[t].confidence = 1.5f;
        EXPECT_ERROR(b.d, "bad-value", "'HeightTap'", "confidence");
        b.d.taps[t].confidence = -0.1f;
        EXPECT_ERROR(b.d, "bad-value", "'HeightTap'", "confidence");
        b.d.taps[t].confidence = std::numeric_limits<float>::quiet_NaN();
        EXPECT_ERROR(b.d, "bad-value", "'HeightTap'", "confidence");

        Base c;
        const uint32_t v = c.Slot("normal", ValueType::Float3);
        const uint32_t tv = c.Tap("NormalTap", 0, ValueType::Float3, v);
        c.d.taps[tv].reduce = TapReduce::Max;
        EXPECT_ERROR(c.d, "type-mismatch", "'NormalTap'", "min/max");
        Base e;
        const uint32_t bs = e.Slot("touch", ValueType::Bool);
        const uint32_t tb = e.Tap("TouchTap", 0, ValueType::Bool, bs);
        e.d.taps[tb].reduce = TapReduce::All;
        EXPECT_OK(e.d, nullptr);
    }
    { // sensors
        const struct { double tick, rate; uint32_t period; } cases[] = {
            {60, 10, 6}, {60, 60, 1}, {60, 7, 9}, {60, 45, 1}, {60, 0.5, 120},
            {30, 20, 2},
        };
        for (const auto &c : cases) {
            Base b;
            b.d.tickRate = c.tick;
            const uint32_t s = b.Slot("seen", ValueType::Float3);
            const uint32_t n = b.Sensor("Eyes", s, c.rate);
            b.d.sensors[n].originInput = 1;
            b.d.sensors[n].filterTags = {"enemy", "prop"};
            Program p;
            if (!EXPECT_OK(b.d, &p))
                continue;
            CHECK_EQ(p.sensors[n].periodTicks, c.period);
            CHECK_EQ(p.sensors[n].originInput, 1u);
            CHECK_EQ(p.sensors[n].resultSlot, s);
            CHECK(p.sensors[n].filterTags ==
                  (std::vector<std::string>{"enemy", "prop"}));
            CHECK(p.sensors[n].range == 15.0f && p.sensors[n].fov == 110.0f);
        }
        Base b;
        const uint32_t s = b.Slot("seen", ValueType::Float3);
        const uint32_t n = b.Sensor("Eyes", s, 0);
        EXPECT_ERROR(b.d, "bad-value", "'Eyes'", "rate");
        b.d.sensors[n].rate = -5;
        EXPECT_ERROR(b.d, "bad-value", "'Eyes'", "rate");
        b.d.sensors[n].rate = 61;
        EXPECT_ERROR(b.d, "bad-value", "'Eyes'", "rate", "tick rate");
        b.d.sensors[n].rate = std::numeric_limits<double>::quiet_NaN();
        EXPECT_ERROR(b.d, "bad-value", "'Eyes'", "rate");
        b.d.sensors[n].rate = 10;
        b.d.sensors[n].resultSlot = kNone;
        EXPECT_ERROR(b.d, "bad-index", "'Eyes'", "result slot none");
        b.d.sensors[n].resultSlot = 44;
        EXPECT_ERROR(b.d, "bad-index", "'Eyes'", "result slot 44");
        b.d.sensors[n].resultSlot = s;
        b.d.sensors[n].originInput = 2;
        EXPECT_ERROR(b.d, "bad-index", "'Eyes'", "origin input 2");
    }
    { // goals
        Base b;
        const uint32_t g = b.Goal("Chase", DescRef::Slot(b.speed), b.run);
        b.d.goals[g].commitTime = 0.5;
        b.d.goals[g].weight = 2;
        Program p;
        if (EXPECT_OK(b.d, &p)) {
            CHECK_EQ(p.goals[g].commitTicks, 30u);
            CHECK(p.goals[g].weight == 2.0f);
            CHECK_EQ(p.goals[g].enterState, b.run);
        }
        b.d.goals[g].score = DescRef::Slot(b.flag);
        EXPECT_ERROR(b.d, "type-mismatch", "'Chase'", "score", "'flag'");
        b.d.goals[g].score = DescRef();
        EXPECT_ERROR(b.d, "bad-value", "'Chase'", "no score");
        b.d.goals[g].score = DescRef::Slot(b.speed);
        b.d.goals[g].commitTime = -1;
        EXPECT_ERROR(b.d, "bad-value", "'Chase'", "commit time");
    }
    { // manip held slot
        Base b;
        b.d.manipHeldSlot = b.speed;
        EXPECT_ERROR(b.d, "type-mismatch", "manip held", "'speed'", "bool");
        b.d.manipHeldSlot = 18;
        EXPECT_ERROR(b.d, "bad-index", "manip held slot is 18");
    }
}

void
TestManyErrorsTogether()
{
    Base b;
    b.d.tickRate = 0;
    b.Node("Mystery", "nope.nothing");
    b.Tap("TapA", 0, ValueType::Bool, b.flag); // second writer of flag
    b.Transition("Astray", b.idle, 40);
    b.Transition("BadGuard", b.run, b.idle, DescRef::Slot(b.speed));
    b.RigBinding("Bind", DescRef::Slot(b.pos), 9, kHostKindVec3d);
    Program p;
    p.seed = 99;
    std::vector<Diagnostic> diags;
    CHECK(!Compile(b.d, &p, &diags));
    CHECK_EQ(p.seed, 99u);
    CHECK(Has(diags, kError, "tick-rate"));
    CHECK(Has(diags, kError, "unknown-op", {"'Mystery'"}));
    CHECK(Has(diags, kError, "slot-writers", {"'flag'", "'TapA'", "slot write #0"}));
    CHECK(Has(diags, kError, "bad-index", {"'Astray'"}));
    CHECK(Has(diags, kError, "type-mismatch", {"'BadGuard'"}));
    CHECK(Has(diags, kError, "bad-index", {"'Bind'"}));
    CHECK_EQ(Count(diags, kError), 6);
    CHECK_EQ(Count(diags, kError, "internal"), 0);

    // The same description reports the same diagnostics in the same order.
    std::vector<Diagnostic> again;
    CHECK(!Compile(b.d, &p, &again));
    CHECK_EQ(again.size(), diags.size());
    for (size_t i = 0; i < diags.size() && i < again.size(); ++i)
        CHECK(diags[i].code == again[i].code &&
              diags[i].message == again[i].message &&
              diags[i].severity == again[i].severity);
}

void
TestWarnings()
{
    { // a slot nothing reads or writes
        Base b;
        b.Slot("orphan", ValueType::Float);
        const uint32_t readOnly = b.Slot("readOnly", ValueType::Bool);
        b.Node("Use", "bool.not", {DescRef::Slot(readOnly)});
        const uint32_t payload = b.Slot("payload", ValueType::Int);
        const uint32_t e = b.Event("Ping", DescRef::Slot(b.flag));
        b.d.outputs[e].payloadSlots = {payload};
        std::vector<Diagnostic> diags;
        Program p;
        CHECK(EXPECT_OK(b.d, &p, &diags));
        CHECK(Has(diags, kWarning, "unused-slot", {"'orphan'"}));
        CHECK_EQ(Count(diags, kWarning), 1);
        CHECK_EQ(Count(diags, kError), 0);
    }
    { // a state nothing reaches
        Base b;
        b.State("Island", b.main);
        const uint32_t goalOnly = b.State("GoalOnly", b.main);
        b.Goal("Want", DescRef::Slot(b.speed), goalOnly);
        std::vector<Diagnostic> diags;
        Program p;
        CHECK(EXPECT_OK(b.d, &p, &diags));
        CHECK(Has(diags, kWarning, "unreachable-state", {"'Island'", "'Main'"}));
        CHECK_EQ(Count(diags, kWarning), 1);
    }
    { // in channels and no source
        Base b;
        const uint32_t s = b.Slot("stick", ValueType::Float2);
        b.Channel("Stick", ValueType::Float2, s);
        b.Locomotion("Walk", DescRef::Slot(s));
        std::vector<Diagnostic> diags;
        Program p;
        CHECK(EXPECT_OK(b.d, &p, &diags));
        CHECK(Has(diags, kWarning, "no-sources", {"'Stick'"}));
        CHECK_EQ(Count(diags, kWarning), 1);
        // With a source, or with only out channels, there is no warning.
        b.Source("Player", SourceKind::Player, 0);
        diags.clear();
        CHECK(EXPECT_OK(b.d, &p, &diags));
        CHECK(diags.empty());
        Base c;
        c.Channel("SpeedOut", ValueType::Float, c.speed, ChannelDirection::Out);
        diags.clear();
        CHECK(EXPECT_OK(c.d, &p, &diags));
        CHECK(diags.empty());
    }
    { // a top-level machine that is not the entry machine never runs
        Base b;
        const uint32_t spare = b.Machine("Spare");
        b.State("Lonely", spare);
        // A machine nested under a state of the entry machine does run.
        const uint32_t nested = b.Machine("Nested", b.run);
        b.State("Inner", nested);
        std::vector<Diagnostic> diags;
        Program p;
        CHECK(EXPECT_OK(b.d, &p, &diags));
        CHECK(Has(diags, kWarning, "unused-machine", {"'Spare'", "'Main'"}));
        CHECK(!Has(diags, kWarning, "unused-machine", {"machine 'Nested' is"}));
        CHECK(!Has(diags, kWarning, "unused-machine", {"machine 'Main' is"}));
        CHECK_EQ(Count(diags, kWarning), 1);
        CHECK_EQ(p.machines[spare].parentState, kNone);
    }
    { // fields the runtime stores and does not apply yet
        Base b;
        const uint32_t bind = b.RigBinding("Bind", DescRef::Slot(b.speed), 0,
                                           kHostKindDouble);
        const uint32_t walk = b.Locomotion("Walk", DescRef::Slot(b.pos));
        std::vector<Diagnostic> diags;
        Program p;
        // The defaults (character space, capsule, deterministic) and world
        // space say nothing.
        CHECK(EXPECT_OK(b.d, &p, &diags));
        CHECK(diags.empty());
        b.d.outputs[bind].space = Space::World;
        b.d.outputs[walk].mode = LocomotionMode::Procedural;
        CHECK(EXPECT_OK(b.d, &p, &diags));
        CHECK(diags.empty());

        b.d.outputs[bind].space = Space::Parent;
        CHECK(EXPECT_OK(b.d, &p, &diags));
        CHECK(Has(diags, kWarning, "not-implemented", {"'Bind'", "parent space"}));
        CHECK_EQ(Count(diags, kWarning), 1);
        CHECK(p.outputs[bind].space == Space::Parent); // still stored
        b.d.outputs[bind].space = Space::Character;

        for (LocomotionMode mode :
             {LocomotionMode::RootMotion, LocomotionMode::Learned}) {
            b.d.outputs[walk].mode = mode;
            CHECK(EXPECT_OK(b.d, &p, &diags));
            CHECK(Has(diags, kWarning, "not-implemented",
                      {"'Walk'", mode == LocomotionMode::Learned ? "Learned"
                                                                 : "RootMotion",
                       "moves nothing"}));
            CHECK_EQ(Count(diags, kWarning), 1);
            CHECK(p.outputs[walk].mode == mode);
        }
        b.d.outputs[walk].mode = LocomotionMode::Capsule;
        b.d.outputs[walk].deterministic = false;
        CHECK(EXPECT_OK(b.d, &p, &diags));
        CHECK(Has(diags, kWarning, "not-implemented", {"'Walk'", "deterministic"}));
        CHECK_EQ(Count(diags, kWarning), 1);
        CHECK(!p.outputs[walk].deterministic);
        // A failed compile reports errors only.
        b.d.outputs[walk].maxSpeed = -1;
        diags.clear();
        CHECK(!Compile(b.d, &p, &diags));
        CHECK_EQ(Count(diags, kWarning), 0);
    }
    { // prims without labels are named by index
        Builder b;
        b.Node("", "bool.not", {DescRef::Node(0)});
        EXPECT_ERROR(b.d, "cycle", "node #0");
    }
}

/// The limits of brainBinary/program.h: over any of them is `bad-value`,
/// naming the table, and nothing is compiled.
void
TestLimits()
{
    { // table sizes: at the limit compiles, one more does not
        Base b;
        for (uint32_t k = 0; k < kMaxSources; ++k)
            b.Source("s" + std::to_string(k), SourceKind::Script, 0);
        Program p;
        CHECK(EXPECT_OK(b.d, &p));
        b.Source("extra", SourceKind::Script, 0);
        EXPECT_ERROR(b.d, "bad-value", "257 entries", "source table", "256");
    }
    {
        Base b;
        const uint32_t sum = b.Slot("sum", ValueType::Float, MergeRule::Sum);
        b.Source("pad", SourceKind::Player, 0);
        for (uint32_t k = 0; k < kMaxChannels + 1; ++k)
            b.Channel("c" + std::to_string(k), ValueType::Float, sum);
        EXPECT_ERROR(b.d, "bad-value", "4097 entries", "channel table", "4096");
        b.d.channels.pop_back();
        Program p;
        CHECK(EXPECT_OK(b.d, &p));
    }
    { // each of the other tables, by size alone
        const struct {
            const char *table;
            uint32_t limit;
            void (*grow)(BrainDesc &, size_t);
        } tables[] = {
            {"slot", kMaxSlots, [](BrainDesc &d, size_t n) { d.slots.resize(n); }},
            {"node", kMaxOps, [](BrainDesc &d, size_t n) { d.nodes.resize(n); }},
            {"slot write", kMaxSlotWrites,
             [](BrainDesc &d, size_t n) { d.slotWrites.resize(n); }},
            {"machine", kMaxMachines,
             [](BrainDesc &d, size_t n) { d.machines.resize(n); }},
            {"state", kMaxStates, [](BrainDesc &d, size_t n) { d.states.resize(n); }},
            {"transition", kMaxTransitions,
             [](BrainDesc &d, size_t n) { d.transitions.resize(n); }},
            {"output", kMaxOutputs,
             [](BrainDesc &d, size_t n) { d.outputs.resize(n); }},
            {"tap", kMaxTaps, [](BrainDesc &d, size_t n) { d.taps.resize(n); }},
            {"sensor", kMaxSensors,
             [](BrainDesc &d, size_t n) { d.sensors.resize(n); }},
            {"goal", kMaxGoals, [](BrainDesc &d, size_t n) { d.goals.resize(n); }},
        };
        for (const auto &t : tables) {
            BrainDesc d;
            t.grow(d, size_t(t.limit) + 1);
            const std::string count = std::to_string(t.limit + 1) + " entries";
            const std::string table = std::string(t.table) + " table";
            const std::string limit = "limit is " + std::to_string(t.limit);
            EXPECT_ERROR(d, "bad-value", count.c_str(), table.c_str(),
                         limit.c_str());
            // The only diagnostic: the oversized table is not walked.
            std::vector<Diagnostic> diags;
            CHECK(!Compile(d, nullptr, &diags));
            CHECK_EQ(diags.size(), size_t(1));
        }
    }
    { // wires: each vec.break2 has two, so half the node limit plus one
        Builder b;
        const size_t nodes = kMaxWires / 2 + 1;
        NodeDesc n;
        n.op = "vec.break2";
        n.inputs = {DescRef::Const(Value::Float2(1, 2))};
        b.d.nodes.assign(nodes, n);
        EXPECT_ERROR(b.d, "bad-value", "1048578 entries", "wire table", "1048576");
    }
    { // transitions per tick
        Base b;
        b.d.machines[b.main].maxTransitionsPerTick = kMaxTransitionsPerTick;
        Program p;
        CHECK(EXPECT_OK(b.d, &p));
        CHECK_EQ(p.machines[b.main].maxTransitionsPerTick, 64u);
        b.d.machines[b.main].maxTransitionsPerTick = kMaxTransitionsPerTick + 1;
        EXPECT_ERROR(b.d, "bad-value", "machine 'Main'", "65 transitions per tick",
                     "at most 64");
        b.d.machines[b.main].maxTransitionsPerTick = 50000000u;
        EXPECT_ERROR(b.d, "bad-value", "50000000 transitions per tick");
    }
    { // nesting depth: 64 machines deep compiles, 65 does not
        Base b;
        uint32_t state = b.run; // Main is depth 1
        for (uint32_t depth = 2; depth <= kMaxMachineDepth; ++depth) {
            const uint32_t m = b.Machine("M" + std::to_string(depth), state);
            state = b.State("S" + std::to_string(depth), m);
        }
        Program p;
        CHECK(EXPECT_OK(b.d, &p));
        const uint32_t deep = b.Machine("TooDeep", state);
        b.State("Bottom", deep);
        EXPECT_ERROR(b.d, "bad-value", "machine 'TooDeep'", "65 machines deep",
                     "limit is 64");
    }
    { // a long loop of machines is a loop, reported once, not a depth
        Builder b;
        const uint32_t count = 200;
        for (uint32_t k = 0; k < count; ++k) {
            MachineDesc m;
            m.label = "L" + std::to_string(k);
            m.initialState = k;
            m.parentState = (k + 1) % count; // nested in the next one's state
            b.d.machines.push_back(m);
            StateDesc s;
            s.label = "T" + std::to_string(k);
            s.machine = k;
            b.d.states.push_back(s);
        }
        std::vector<Diagnostic> diags;
        CHECK(!Compile(b.d, nullptr, &diags));
        CHECK(Has(diags, kError, "bad-index",
                  {"machine 'L0'", "nested under one of its own states"}));
        int loops = 0;
        for (const Diagnostic &diag : diags)
            loops += diag.message.find("nested under one of its own") !=
                     std::string::npos;
        CHECK_EQ(loops, 1);
        CHECK(!Has(diags, kError, "bad-value", {"machines deep"}));
    }
    { // opStateWords is exactly what the ops use
        Base b;
        b.Node("t", "timer.elapsed", {DescRef::Slot(b.flag)});
        b.Node("e", "edge.rising", {DescRef::Slot(b.flag)});
        b.Node("n", "bool.not", {DescRef::Slot(b.flag)});
        b.Node("d", "delay.float", {DescRef::Slot(b.speed)});
        Program p;
        CHECK(EXPECT_OK(b.d, &p));
        CHECK_EQ(p.opStateWords, 3u);
    }
}

} // namespace

int
main()
{
    TestBaseIsClean();
    TestTickRateAndVersion();
    TestOps();
    TestSlotsAndChannels();
    TestSlotWriters();
    TestTransitionsAndTimes();
    TestOutputs();
    TestTapsSensorsGoalsManip();
    TestManyErrorsTogether();
    TestWarnings();
    TestLimits();
    return Finish("brainCompileErrors");
}
