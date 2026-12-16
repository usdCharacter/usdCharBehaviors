/// Step 6 of the tick: rig bindings, layer drives, drags, locomotion,
/// events and the conversions to host kinds.

#include "testUtil.h"

#include "brainBinary/hostKinds.h"

#include <algorithm>
#include <cstring>

using namespace brainTest;

namespace {

/// A machine A -> B -> C -> D stepped by pulses on one event channel.
struct Chain {
    Builder b;
    uint32_t src = 0, go = 0, machine = 0;
    uint32_t states[4] = {0, 0, 0, 0};

    explicit Chain(uint32_t blendTicks = 0, BlendCurve curve = BlendCurve::Linear)
    {
        const uint32_t goSlot = b.Slot(Value::Bool(false));
        src = b.Source(0);
        go = b.Channel(goSlot, Value::Event(false), "go");
        machine = b.Machine();
        const char *names[4] = {"A", "B", "C", "D"};
        for (int k = 0; k < 4; ++k)
            states[k] = b.State(machine, names[k]);
        for (int k = 0; k < 3; ++k)
            b.Transition(states[k], states[k + 1], S(goSlot), blendTicks, curve);
    }
};

double
LastDouble(const Brain &brain, uint32_t input)
{
    Value v;
    return brain.GetLastRigWrite(input, &v) ? double(v.f[0]) : -999.0;
}

void
TestBindingBlend()
{
    Chain c(4);
    const uint32_t kInput = 1;
    const uint32_t fromA = c.b.Binding(CF(0), kInput, 0);
    c.b.OnUpdate(c.states[0], fromA);
    const uint32_t fromB = c.b.Binding(CF(10), kInput, 0);
    c.b.OnUpdate(c.states[1], fromB);
    MockHost host;
    auto brain = Make(c.b.Done(), &host);

    brain->Tick();
    CHECK(host.Take() == "set 1 d 0; commit");
    brain->PushInput(c.go, c.src, Value::Event(true));
    // Taken on tick 2 with 4 linear blend ticks: B's share is 0, 1/4, 2/4,
    // 3/4 on ticks 2 .. 5 and the blend is over on tick 6.
    const double want[6] = {0, 2.5, 5, 7.5, 10, 10};
    for (int k = 0; k < 6; ++k) {
        brain->Tick();
        CHECK_MSG(brain->IsBlending(c.machine) == (k < 4), "tick %d", k + 2);
        CHECK_NEAR(LastDouble(*brain, kInput), want[k], 1e-6);
        // One Set and one Commit per tick, never two Sets of one input.
        CHECK(host.calls.size() == 2 && host.calls[1].text == "commit");
        host.Take();
    }
    CHECK(LastDouble(*brain, kInput) == 10.0);

    { // Weights: (3 * 0 + 1 * 8) / 4, and a weight of 0 gives the input up.
        Builder b;
        const uint32_t w = b.Slot(Value::Float(0));
        const uint32_t src = b.Source(0);
        const uint32_t ch = b.Channel(w, Value::Float(1));
        const uint32_t heavy = b.Binding(CF(0), 4, 1);
        b.p.outputs[heavy].weight = CF(3);
        const uint32_t light = b.Binding(CF(8), 4, 1);
        b.p.outputs[light].weight = S(w);
        const uint32_t alone = b.Binding(CF(6), 5, 1);
        b.p.outputs[alone].weight = S(w);
        MockHost h;
        auto weighted = Make(b.Done(), &h);
        weighted->Tick();
        CHECK(h.Take() == "set 4 f 2; set 5 f 6; commit");
        weighted->PushInput(ch, src, Value::Float(0));
        weighted->Tick();
        CHECK(h.Take() == "set 4 f 0; reset 5; commit");
        weighted->PushInput(ch, src, Value::Float(0));
        weighted->Tick();
        CHECK(h.Take() == "set 4 f 0; commit"); // reset once, not again
    }
}

void
TestHoldOnExit()
{
    for (int hold = 0; hold < 2; ++hold) {
        Chain c;
        const uint32_t kInput = 1;
        const uint32_t held = c.b.Binding(CF(5), kInput, 0);
        c.b.p.outputs[held].holdOnExit = hold != 0;
        c.b.OnUpdate(c.states[0], held);
        const uint32_t taker = c.b.Binding(CF(9), kInput, 0);
        c.b.OnUpdate(c.states[2], taker);
        MockHost host;
        auto brain = Make(c.b.Done(), &host);
        auto step = [&](bool advance) {
            if (advance)
                brain->PushInput(c.go, c.src, Value::Event(true));
            brain->Tick();
            return host.Take();
        };
        CHECK(step(false) == "set 1 d 5; commit"); // A
        if (hold) {
            // B has no binding: the held value keeps being written.
            CHECK(step(true) == "set 1 d 5; commit");
            CHECK(step(false) == "set 1 d 5; commit");
        } else {
            CHECK(step(true) == "reset 1; commit");
            CHECK(step(false) == "");
        }
        CHECK(step(true) == "set 1 d 9; commit"); // C takes the input
        CHECK(step(false) == "set 1 d 9; commit");
        // D: nothing holds the input any more, held value included.
        CHECK(step(true) == "reset 1; commit");
        CHECK(step(false) == "");
        Value v;
        CHECK(!brain->GetLastRigWrite(kInput, &v));
    }
}

void
TestSmoothing()
{
    auto run = [](std::vector<float> *trace) {
        Builder b;
        const uint32_t target = b.Slot(Value::Float(0));
        const uint32_t src = b.Source(0);
        const uint32_t ch = b.Channel(target, Value::Float(1));
        const uint32_t bind = b.Binding(S(target), 2, 1);
        b.p.outputs[bind].smoothing = 0.1f;
        auto brain = Make(b.Done(), nullptr);
        brain->PushInput(ch, src, Value::Float(0)); // tick 1 snaps to 0
        for (int t = 0; t < 240; ++t) {
            brain->Tick();
            Value v;
            CHECK(brain->GetLastRigWrite(2, &v));
            trace->push_back(v.f[0]);
        }
    };
    std::vector<float> a, b;
    run(&a);
    run(&b);
    CHECK(a.size() == 240 && a[0] == 0.0f);
    CHECK(a[1] > 0.0f && a[1] < 0.2f); // eased, not snapped
    for (size_t k = 1; k < a.size(); ++k) {
        CHECK_MSG(a[k] >= a[k - 1] && a[k] <= 1.0f, "tick %d: %.9g", int(k + 1), double(a[k]));
        // Bit-stable across runs.
        CHECK(std::memcmp(&a[k], &b[k], sizeof(float)) == 0);
    }
    CHECK_NEAR(a[30], 1.0, 0.01); // well within 5 time constants
    CHECK_NEAR(a[239], 1.0, 1e-5);
}

void
TestLayerDrive()
{
    Chain c;
    const uint32_t kLayer = 3;
    const uint32_t layer = c.b.Layer(0.75f, 4, kLayer, 1);
    c.b.OnUpdate(c.states[1], layer);
    // Always on, sourced, clamped to its range, no fade.
    OutputDef clamped;
    clamped.kind = OutputKind::LayerDrive;
    clamped.source = CF(5);
    clamped.rangeMin = 0;
    clamped.rangeMax = 2;
    clamped.rigInput = 8;
    clamped.hostKind = 0;
    c.b.Output(clamped);
    MockHost host;
    auto brain = Make(c.b.Done(), &host);
    auto step = [&](bool advance) {
        if (advance)
            brain->PushInput(c.go, c.src, Value::Event(true));
        brain->Tick();
        return host.Take();
    };
    const std::string tail = "; set 8 d 2; commit";
    CHECK(step(false) == "set 8 d 2; commit");
    // B is entered on tick 2: the influence is 1/4, 2/4, 3/4 and then all
    // of 0.75, reaching it on the fourth tick of its 4 fade ticks.
    CHECK(step(true) == "set 3 f 0.1875" + tail);
    CHECK(step(false) == "set 3 f 0.375" + tail);
    CHECK(step(false) == "set 3 f 0.5625" + tail);
    CHECK(step(false) == "set 3 f 0.75" + tail);
    CHECK(step(false) == "set 3 f 0.75" + tail);
    // C on tick 7: it falls by the same steps, and the tick it reaches 0
    // resets the input instead of writing 0.
    CHECK(step(true) == "set 3 f 0.5625" + tail);
    CHECK(step(false) == "set 3 f 0.375" + tail);
    CHECK(step(false) == "set 3 f 0.1875" + tail);
    CHECK(step(false) == "reset 3" + tail);
    CHECK(step(false) == "set 8 d 2; commit");
    Value v;
    CHECK(!brain->GetLastRigWrite(kLayer, &v));
    CHECK(brain->GetLastRigWrite(8, &v) && v == Value::Float(2));
}

void
TestDrags()
{
    for (uint32_t release = 0; release <= 4; release += 4) {
        Builder b;
        const uint32_t held = b.Slot(Value::Bool(false));
        b.Binding(CF(1), 1, 0);
        b.p.manipReleaseBlendTicks = release;
        b.p.manipHeldSlot = held;
        MockHost host;
        auto brain = Make(b.Done(), &host);
        auto step = [&]() {
            brain->Tick();
            return host.Take();
        };
        CHECK(step() == "set 1 d 1; commit");
        CHECK(brain->GetSlot(held) == Value::Bool(false));

        CHECK(brain->PushDrag(1, Value::Float(9), true));
        CHECK(brain->PushDrag(1, Value::Float(5), true)); // the latest sample wins
        CHECK(!brain->PushDrag(1, Value::Bool(true), true)); // not a double
        CHECK(step() == "set 1 d 5; commit");
        CHECK(brain->GetSlot(held) == Value::Bool(true));
        CHECK(step() == "set 1 d 5; commit"); // held without a new sample
        CHECK(brain->GetSlot(held) == Value::Bool(true));

        CHECK(brain->PushDrag(1, Value(), false));
        if (release) {
            // lerp(5, 1, k / 4) for k = 1 .. 3, then the brain's own value.
            // The release is reported once, on its own tick, after the
            // commit, with the last value held.
            CHECK(step() == "set 1 d 4; commit; released 1 float(5) commit 0");
            CHECK(brain->GetSlot(held) == Value::Bool(false));
            CHECK(step() == "set 1 d 3; commit");
            CHECK(step() == "set 1 d 2; commit");
            CHECK(step() == "set 1 d 1; commit");
        } else {
            CHECK(step() == "set 1 d 1; commit; released 1 float(5) commit 0");
        }
        CHECK(brain->GetSlot(held) == Value::Bool(false));
        CHECK(step() == "set 1 d 1; commit");

        // An input no output writes: the kind follows the value type.
        CHECK(!brain->PushDrag(7, Value(), false));               // nothing to release
        CHECK(!brain->PushDrag(7, Value::Float2(1, 2), true));    // no host kind
        CHECK(brain->PushDrag(7, Value::Float3(1, 2, 3), true));
        CHECK(step() == "set 1 d 1; set 7 v3d 1 2 3; commit");
        CHECK(brain->GetSlot(held) == Value::Bool(true));
        Value v;
        CHECK(brain->GetLastRigWrite(7, &v) && v == Value::Float3(1, 2, 3));
        CHECK(brain->PushDrag(7, Value(), false));
        const std::string released = "; released 7 float3(1,2,3) commit 0";
        if (release) {
            // No brain value to blend to: hold, then reset at the end.
            for (int k = 1; k < 4; ++k)
                CHECK(step() == "set 1 d 1; set 7 v3d 1 2 3; commit" +
                                    (k == 1 ? released : std::string()));
            CHECK(step() == "set 1 d 1; reset 7; commit");
        } else {
            CHECK(step() == "set 1 d 1; reset 7; commit" + released);
        }
        CHECK(step() == "set 1 d 1; commit");
        CHECK(!brain->GetLastRigWrite(7, &v));
        CHECK(brain->GetSlot(held) == Value::Bool(false));
    }
}

void
TestLocomotion()
{
    Builder b;
    const uint32_t moveSlot = b.Slot(Value::Float2(0, 0));
    const uint32_t src = b.Source(0);
    const uint32_t move = b.Channel(moveSlot, Value::Float2(0, 0), "move");
    // 6 m/s top speed; 60 m/s^2 at 60 Hz is 1 m/s per tick.
    b.Locomotion(S(moveSlot), LocomotionMode::Capsule, 6, 60);
    OutputDef root;
    root.kind = OutputKind::Locomotion;
    root.mode = LocomotionMode::Procedural;
    root.move = C(Value::Float3(0, 0.5f, 0));
    root.maxSpeed = 2;
    root.maxAccel = 1000;
    root.rootInput = 9;
    root.rootHostKind = 7;
    b.Output(root);
    MockHost host;
    auto brain = Make(b.Done(), &host);

    for (int t = 1; t <= 9; ++t) {
        brain->PushInput(move, src, Value::Float2(1, 0));
        brain->Tick();
        // One capsule call, then the procedural root velocity as a Set.
        CHECK(host.calls.size() == 3);
        if (host.calls.size() != 3)
            return;
        const MockHost::Call &capsule = host.calls[0];
        CHECK(capsule.text.rfind("capsule", 0) == 0);
        CHECK_NEAR(capsule.data[0], std::min(t, 6), 1e-4);
        CHECK(capsule.data[1] == 0 && capsule.data[2] == 0);
        CHECK(capsule.data[3] == double(brain->GetDt()));
        CHECK(host.calls[1].text == "set 9 v3f 0 1 0");
        CHECK(host.calls[2].text == "commit");
        host.Take();
    }
    // (3, 4) is longer than 1: the velocity is clamped to 6 m/s along it,
    // and the turn is acceleration-limited too.
    double prev[3] = {6, 0, 0};
    for (int t = 0; t < 20; ++t) {
        brain->PushInput(move, src, Value::Float2(3, 4));
        brain->Tick();
        const MockHost::Call &capsule = host.calls[0];
        const double dx = capsule.data[0] - prev[0], dz = capsule.data[2] - prev[2];
        CHECK(std::sqrt(dx * dx + dz * dz) <= 1.0 + 1e-4);
        prev[0] = capsule.data[0];
        prev[2] = capsule.data[2];
        host.Take();
    }
    CHECK_NEAR(prev[0], 3.6, 1e-4);
    CHECK_NEAR(prev[2], 4.8, 1e-4);
    // No push: the move channel is back at 0 and the capsule brakes.
    brain->Tick();
    const double speed = std::sqrt(host.calls[0].data[0] * host.calls[0].data[0] +
                                   host.calls[0].data[2] * host.calls[0].data[2]);
    CHECK_NEAR(speed, 5.0, 1e-4);
}

void
TestEvents()
{
    Builder b;
    const uint32_t trigger = b.Slot(Value::Bool(false));
    const uint32_t answer = b.Slot(Value::Float(42));
    const uint32_t src = b.Source(0);
    const uint32_t ch = b.Channel(trigger, Value::Bool(false));
    const uint32_t rising = b.Event(S(trigger), EventEdge::Rising, 0, {answer, trigger});
    const uint32_t falling = b.Event(S(trigger), EventEdge::Falling);
    const uint32_t level = b.Event(S(trigger), EventEdge::Level);
    const uint32_t windowed = b.Event(S(trigger), EventEdge::Level, 3);
    MockHost host;
    auto brain = Make(b.Done(), &host);
    CHECK(rising == 0 && falling == 1 && level == 2 && windowed == 3);

    // The trigger is true on ticks 2 .. 8.
    for (int t = 1; t <= 11; ++t) {
        if (t >= 2 && t <= 8)
            brain->PushInput(ch, src, Value::Bool(true));
        brain->Tick();
        std::string want;
        auto add = [&want](const std::string &s) { want += (want.empty() ? "" : "; ") + s; };
        if (t == 2)
            add("event 0 float(42) bool(1)"); // the payload slots' values
        if (t == 9)
            add("event 1");
        if (t >= 2 && t <= 8)
            add("event 2");
        // The 3-tick window opens on tick 2 and closes on tick 5; the
        // trigger still holds then, so it opens again after the close.
        if (t == 5 || t == 8 || t == 11)
            add("event 3 close");
        if (t == 2 || t == 5 || t == 8)
            add("event 3 open");
        const std::string got = host.Take();
        CHECK_MSG(got == want, "tick %d: got '%s', want '%s'", t, got.c_str(), want.c_str());
    }

    // State-driven events still need their trigger.
    Chain c;
    const uint32_t onExit = c.b.Event(CB(true), EventEdge::Rising);
    c.b.OnExit(c.states[0], onExit);
    const uint32_t onEnter = c.b.Event(CB(true), EventEdge::Rising);
    c.b.OnEnter(c.states[1], onEnter);
    const uint32_t never = c.b.Event(CB(false), EventEdge::Level);
    c.b.OnEnter(c.states[1], never);
    MockHost h;
    auto chained = Make(c.b.Done(), &h);
    chained->Tick();
    CHECK(h.Take().empty());
    chained->PushInput(c.go, c.src, Value::Event(true));
    chained->Tick();
    CHECK(h.Take() == "event " + std::to_string(onExit) + "; event " + std::to_string(onEnter));
    chained->Tick();
    CHECK(h.Take().empty()); // B stays active: no new edge
}

void
TestConversions()
{
    Builder b;
    const uint32_t quat = b.Slot(Value::Quatf(0, 0, 0, 1));
    const uint32_t src = b.Source(0);
    const uint32_t ch = b.Channel(quat, Value::Quatf(0, 0, 0, 1));
    b.Binding(CF(1.5f), 0, 0);                       // float -> double
    b.Binding(CF(1.5f), 1, 1);                       // float -> float
    b.Binding(CB(true), 2, 2);                       // bool
    b.Binding(C(Value::Int(-7)), 3, 3);              // int
    b.Binding(C(Value::Float3(1, 2, 3)), 4, 6);      // vec3d
    b.Binding(C(Value::Float3(1, 2, 3)), 5, 7);      // vec3f
    b.Binding(C(Value::Float3(1, 2, 3)), 6, 4);      // translation matrix
    b.Binding(S(quat), 7, 4);                        // rotation matrix
    MockHost host;
    auto brain = Make(b.Done(), &host);
    // A quarter turn about +Z.
    const float h = std::sqrt(0.5f);
    brain->PushInput(ch, src, Value::Quatf(0, 0, h, h));
    brain->Tick();
    CHECK(host.calls.size() == 9);
    if (host.calls.size() != 9)
        return;
    CHECK(host.calls[0].text == "set 0 d 1.5");
    CHECK(host.calls[1].text == "set 1 f 1.5");
    CHECK(host.calls[2].text == "set 2 b 1");
    CHECK(host.calls[3].text == "set 3 i -7");
    CHECK(host.calls[4].text == "set 4 v3d 1 2 3");
    CHECK(host.calls[5].text == "set 5 v3f 1 2 3");
    CHECK(host.calls[6].text == "set 6 m4d 1 0 0 0 0 1 0 0 0 0 1 0 1 2 3 1");
    // Row-vector convention: +X maps to +Y, so row 0 is (0, 1, 0).
    const double want[16] = {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const std::vector<double> &m = host.calls[7].data;
    CHECK(m.size() == 16);
    for (size_t k = 0; k < m.size() && k < 16; ++k)
        CHECK_NEAR(m[k], want[k], 1e-6);
    CHECK(host.calls[8].text == "commit");
    Value v;
    CHECK(brain->GetLastRigWrite(2, &v) && v == Value::Bool(true));
    CHECK(brain->GetLastRigWrite(3, &v) && v == Value::Int(-7));
    CHECK(brain->GetLastRigWrite(7, &v) && v == Value::Quatf(0, 0, h, h));
    CHECK(!brain->GetLastRigWrite(8, &v));
    CHECK(!brain->GetLastRigWrite(9, &v));
    CHECK(!brain->GetLastRigWrite(1234, &v));
}

void
TestNullHost()
{
    // The same script with and without a host: identical state.
    MockHost host;
    auto with = Make(Sink::Build(), &host);
    auto without = Make(Sink::Build(), nullptr);
    for (uint64_t t = 1; t <= 300; ++t) {
        Sink::Feed(*with, t);
        Sink::Feed(*without, t);
        host.now = t;
        with->Tick();
        without->Tick();
        if (Snap(*with) != Snap(*without)) {
            CHECK_MSG(false, "state differs without a host at tick %d", int(t));
            return;
        }
    }
    CHECK(!host.calls.empty());
}

/// A Procedural locomotion writes its velocity to a vec3d, vec3f or
/// matrix4d root input; the matrix takes it as a translation, as a
/// binding's Float3 does. The other modes write no rig input.
void
TestProceduralRoot()
{
    Builder b;
    const uint8_t kinds[3] = {kHostKindVec3d, kHostKindVec3f, kHostKindMatrix4d};
    for (uint32_t k = 0; k < 3; ++k) {
        OutputDef root;
        root.kind = OutputKind::Locomotion;
        root.mode = LocomotionMode::Procedural;
        root.move = C(Value::Float3(0.5f, 0, -1));
        root.maxSpeed = 2;
        root.maxAccel = 1000;
        root.rootInput = k;
        root.rootHostKind = kinds[k];
        b.Output(root);
    }
    for (LocomotionMode mode : {LocomotionMode::RootMotion, LocomotionMode::Learned,
                                LocomotionMode::Capsule}) {
        OutputDef other;
        other.kind = OutputKind::Locomotion;
        other.mode = mode;
        other.move = C(Value::Float3(1, 0, 0));
        other.maxAccel = 1000;
        other.rootInput = 3 + uint32_t(mode);
        other.rootHostKind = kHostKindVec3d;
        b.Output(other);
    }
    MockHost host;
    auto brain = Make(b.Done(), &host);
    for (int t = 0; t < 2; ++t) {
        brain->Tick();
        // (0.5, 0, -1) * 2 is longer than maxSpeed 2: clamped along it.
        const float len = std::sqrt(1.0f * 1.0f + 2.0f * 2.0f);
        const float x = 1.0f * (2.0f / len), z = -2.0f * (2.0f / len);
        const std::string xyz = Num(x) + " 0 " + Num(z);
        CHECK(host.Take() == "capsule 5 0 0; set 0 v3d " + xyz + "; set 1 v3f " +
                                 xyz + "; set 2 m4d 1 0 0 0 0 1 0 0 0 0 1 0 " + xyz +
                                 " 1; commit");
        Value v;
        CHECK(brain->GetLastRigWrite(2, &v) && v == Value::Float3(x, 0, z));
        CHECK(!brain->GetLastRigWrite(3, &v));
    }
}

/// Create refuses, through ValidateProgram, a program whose rig writes
/// could not be carried out as authored; nothing is skipped at run time.
void
TestCreateRefusesRigWrites()
{
    const auto refused = [](const Builder &b, const char *want) {
        std::string error;
        auto brain = Brain::Create(std::make_shared<const Program>(b.p), nullptr,
                                   &error);
        CHECK_MSG(!brain && error.find(want) != std::string::npos,
                  "wanted '%s', got '%s'", want, error.c_str());
        std::vector<uint8_t> bytes;
        CHECK(!WriteProgram(b.p, &bytes, nullptr));
    };
    const auto accepted = [](const Builder &b) {
        std::string error;
        auto brain = Brain::Create(std::make_shared<const Program>(b.p), nullptr,
                                   &error);
        CHECK_MSG(brain != nullptr, "%s", error.c_str());
    };
    const auto locomotion = [](LocomotionMode mode, uint32_t rootInput,
                               uint8_t rootHostKind) {
        OutputDef o;
        o.kind = OutputKind::Locomotion;
        o.mode = mode;
        o.move = C(Value::Float2(1, 0));
        o.rootInput = rootInput;
        o.rootHostKind = rootHostKind;
        return o;
    };
    // A source its host kind cannot take.
    {
        Builder b;
        b.Binding(C(Value::Float2(1, 2)), 0, kHostKindVec3d);
        refused(b, "cannot be written");
    }
    {
        Builder b;
        b.Binding(CF(1), 0, kHostKindBool);
        refused(b, "cannot be written");
    }
    {
        Builder b;
        b.Layer(1, 0, 0, kHostKindInt);
        refused(b, "must be double or float");
    }
    // A root input that cannot take a velocity, in any mode.
    for (LocomotionMode mode : {LocomotionMode::Procedural, LocomotionMode::Capsule,
                                LocomotionMode::RootMotion}) {
        Builder b;
        b.Output(locomotion(mode, 0, kHostKindDouble));
        refused(b, "must be vec3d, vec3f or matrix4d");
    }
    {
        // No root input: its kind is not looked at.
        Builder b;
        b.Output(locomotion(LocomotionMode::Capsule, kNone, kHostKindDouble));
        accepted(b);
    }
    // Two bindings on one input that disagree on its kind.
    {
        Builder b;
        b.Binding(C(Value::Float3(1, 2, 3)), 4, kHostKindVec3d);
        b.Binding(CF(1), 5, kHostKindDouble);
        b.Binding(C(Value::Float3(1, 2, 3)), 4, kHostKindVec3f);
        refused(b, "disagree on its kind");
    }
    // Two bindings that agree on the kind but could not blend.
    {
        Builder b;
        b.Binding(C(Value::Float3(1, 2, 3)), 4, kHostKindMatrix4d);
        b.Binding(C(Value::Quatf(0, 0, 0, 1)), 4, kHostKindMatrix4d);
        refused(b, "cannot blend");
    }
    // Output kinds sharing an input.
    {
        Builder b;
        b.Binding(CF(1), 2, kHostKindDouble);
        b.Layer(1, 0, 2, kHostKindDouble);
        refused(b, "different output kinds");
    }
    {
        Builder b;
        b.Binding(C(Value::Float3(1, 2, 3)), 2, kHostKindVec3d);
        b.Output(locomotion(LocomotionMode::Procedural, 2, kHostKindVec3d));
        refused(b, "different output kinds");
    }
    {
        Builder b;
        b.Output(locomotion(LocomotionMode::Capsule, 2, kHostKindVec3d));
        b.Event(CB(true), EventEdge::Rising);
        b.Layer(1, 0, 2, kHostKindDouble);
        refused(b, "different output kinds");
    }
    // What stays legal: bindings of one type, several layer drives, and
    // unrelated fields of other kinds that happen to name the same index.
    {
        Builder b;
        b.Binding(CF(1), 2, kHostKindDouble);
        b.Binding(CF(3), 2, kHostKindDouble);
        b.Layer(1, 0, 3, kHostKindFloat);
        b.Layer(0.5f, 0, 3, kHostKindFloat);
        OutputDef event;
        event.kind = OutputKind::Event;
        event.trigger = CB(true);
        event.rigInput = 2;
        event.hostKind = kHostKindVec3i;
        event.rootInput = 3;
        b.Output(event);
        OutputDef walk = locomotion(LocomotionMode::Capsule, kNone, 0);
        walk.rigInput = 2;
        walk.hostKind = kHostKindToken;
        b.Output(walk);
        accepted(b);
    }
}

/// The fade of a LayerDrive does not depend on its range: a drive pinned
/// to one value (rangeMin == rangeMax) used to step by zero and never
/// move. Every drive reaches its level on its fadeTicks-th active tick.
void
TestLayerFadeAnyRange()
{
    struct Case {
        float value, rangeMin, rangeMax, level;
        uint32_t fadeTicks;
    };
    const Case cases[] = {
        {0.5f, 0.5f, 0.5f, 0.5f, 6},   // the reviewer's: exactly 0.5
        {0.5f, 0.0f, 1.0f, 0.5f, 6},   // the default range
        {7.0f, 2.0f, 4.0f, 4.0f, 5},   // clamped down, a wide range
        {-9.0f, -3.0f, -1.0f, -3.0f, 3}, // a negative range
        {0.3f, 0.3f, 0.3f, 0.3f, 1},   // one fade tick: at once
        {0.3f, 0.0f, 0.0f, 0.0f, 4},   // pinned to zero: written as 0
        {1e-3f, 0.0f, 1e-6f, 1e-6f, 600},
    };
    for (const Case &c : cases) {
        Chain chain;
        const uint32_t layer = chain.b.Layer(c.value, c.fadeTicks, 2, kHostKindFloat);
        chain.b.p.outputs[layer].rangeMin = c.rangeMin;
        chain.b.p.outputs[layer].rangeMax = c.rangeMax;
        chain.b.OnEnter(chain.states[1], layer);
        MockHost host;
        auto brain = Make(chain.b.Done(), &host);
        brain->Tick();
        CHECK(host.Take().empty());
        // B on tick 2: step k of the fade writes level * (k / fadeTicks),
        // and the fadeTicks-th writes the level itself.
        brain->PushInput(chain.go, chain.src, Value::Event(true));
        Value v;
        for (uint32_t k = 1; k <= c.fadeTicks + 3; ++k) {
            brain->Tick();
            const float want = k >= c.fadeTicks
                                   ? c.level
                                   : c.level * (float(k) / float(c.fadeTicks));
            CHECK_MSG(brain->GetLastRigWrite(2, &v) && v == Value::Float(want),
                      "value %g range [%g, %g]: fade tick %d wrote %.9g, want %.9g",
                      double(c.value), double(c.rangeMin), double(c.rangeMax),
                      int(k), double(v.f[0]), double(want));
        }
        // C: the same steps back down, and a reset on the tick it ends.
        brain->PushInput(chain.go, chain.src, Value::Event(true));
        for (uint32_t k = 1; k <= c.fadeTicks; ++k) {
            brain->Tick();
            if (k == c.fadeTicks) {
                CHECK(!brain->GetLastRigWrite(2, &v));
                break;
            }
            const float want =
                c.level * (float(c.fadeTicks - k) / float(c.fadeTicks));
            CHECK_MSG(brain->GetLastRigWrite(2, &v) && v == Value::Float(want),
                      "fade-out tick %d", int(k));
        }
        host.Take();
        brain->Tick();
        CHECK(host.Take().empty());
    }

    // 600 ticks of the reviewer's drive, always on: 0.5, not 0.
    Builder b;
    const uint32_t o = b.Layer(0.5f, 6, 2, kHostKindDouble);
    b.p.outputs[o].rangeMin = 0.5f;
    b.p.outputs[o].rangeMax = 0.5f;
    auto brain = Make(b.Done(), nullptr);
    Value v;
    for (int t = 1; t <= 600; ++t) {
        brain->Tick();
        if (t == 3)
            CHECK(brain->GetLastRigWrite(2, &v) && v == Value::Float(0.25f));
    }
    CHECK(brain->GetLastRigWrite(2, &v) && v == Value::Float(0.5f));
}

/// The fade and a transition cross-fade multiply: the level is the
/// clamped value times the activation, and the fade scales the level. A
/// fading value may therefore sit below rangeMin, by design.
void
TestLayerFadeWithCrossFade()
{
    Chain c(4, BlendCurve::Linear);
    const uint32_t layer = c.b.Layer(9, 8, 2, kHostKindFloat);
    c.b.p.outputs[layer].rangeMin = 0.5f;
    c.b.p.outputs[layer].rangeMax = 2.0f;
    c.b.OnEnter(c.states[1], layer);
    MockHost host;
    auto brain = Make(c.b.Done(), &host);
    brain->Tick();
    brain->PushInput(c.go, c.src, Value::Event(true));
    brain->Tick(); // the transition's tick: progress 0, not active yet
    CHECK(host.Take().empty());
    Value v;
    for (uint32_t k = 1; k <= 10; ++k) {
        brain->Tick();
        const float activation = k >= 4 ? 1.0f : 1.0f * (float(k) / 4.0f);
        const float level = 2.0f * activation; // 9 clamped to 2
        const float want = k >= 8 ? level : level * (float(k) / 8.0f);
        CHECK_MSG(brain->GetLastRigWrite(2, &v) && v == Value::Float(want),
                  "tick %d: %.9g, want %.9g", int(k), double(v.f[0]), double(want));
        if (k == 1)
            CHECK(v.f[0] == 0.0625f && v.f[0] < 0.5f); // below rangeMin
    }
}

/// A NaN the brain computes has one bit pattern wherever it goes: slots,
/// snapshots and rig writes hold 0x7fc00000, the host gets
/// 0x7ff8000000000000, on a CPU whose own default NaN is 0xffc00000 (x86)
/// as on one where it is 0x7fc00000. It is still a NaN: nothing turns it
/// into 0.
void
TestNaNBitsAreCanonical()
{
    struct BitsHost : MockHost {
        std::vector<uint64_t> doubles;
        std::vector<uint32_t> floats;
        bool SetRigInput(uint32_t input, uint8_t hostKind, const void *data) override
        {
            const size_t count = hostKind == kHostKindMatrix4d ? 16
                                 : hostKind == kHostKindVec3d || hostKind == kHostKindVec3f ? 3
                                 : 1;
            for (size_t k = 0; k < count; ++k) {
                if (hostKind == kHostKindFloat || hostKind == kHostKindVec3f) {
                    uint32_t u;
                    std::memcpy(&u, static_cast<const float *>(data) + k, 4);
                    floats.push_back(u);
                } else {
                    uint64_t u;
                    std::memcpy(&u, static_cast<const double *>(data) + k, 8);
                    doubles.push_back(u);
                }
            }
            return MockHost::SetRigInput(input, hostKind, data);
        }
        void MoveCapsule(const float velocity[3], float dt) override
        {
            for (int k = 0; k < 3; ++k) {
                uint32_t u;
                std::memcpy(&u, &velocity[k], 4);
                floats.push_back(u);
            }
            MockHost::MoveCapsule(velocity, dt);
        }
    };
    auto bits = [](float f) {
        uint32_t u;
        std::memcpy(&u, &f, 4);
        return u;
    };
    const uint32_t kNaN = 0x7fc00000u;
    const uint64_t kNaN64 = 0x7ff8000000000000ull;

    Builder b;
    const uint32_t in = b.Slot(Value::Float(0));
    const uint32_t out = b.Slot(Value::Float(0));
    const uint32_t negated = b.Slot(Value::Float(0));
    const uint32_t summed = b.Slot(Value::Float(0), MergeRule::Sum);
    const uint32_t vec = b.Slot(Value::Float3(0, 0, 0));
    const uint32_t delayed = b.Slot(Value::Float(0));
    const uint32_t infSlot = b.Slot(Value::Float(0));
    b.Source(0);
    b.Channel(in, Value::Float(0));
    // Finite inputs only: 3e38 * 3e38 is +inf, and inf - inf is a NaN the
    // CPU makes up.
    const uint32_t big = b.Op("math.mul", {S(in), S(in)});
    const uint32_t nan = b.Op("math.sub", {W(big), W(big)});
    const uint32_t neg = b.Op("math.neg", {W(nan)}); // flips the sign bit
    const uint32_t negBig = b.Op("math.neg", {W(big)});
    b.Write(W(nan), out);
    b.Write(W(neg), negated);
    b.Write(W(big), summed); // +inf and -inf merge to a NaN in the slot
    b.Write(W(negBig), summed);
    b.Write(W(b.Op("vec.make3", {W(nan), CF(1), W(neg)})), vec);
    b.Write(W(b.Op("delay.float", {W(neg)})), delayed);
    b.Write(W(big), infSlot);
    b.Binding(S(out), 0, kHostKindDouble);
    b.Binding(S(negated), 1, kHostKindFloat);
    b.Binding(S(vec), 2, kHostKindVec3d);
    b.Binding(S(vec), 3, kHostKindVec3f);
    b.Binding(S(vec), 4, kHostKindMatrix4d);
    b.Binding(S(infSlot), 5, kHostKindDouble);
    const uint32_t smooth = b.Binding(S(summed), 6, kHostKindFloat);
    b.p.outputs[smooth].smoothing = 0.2f;
    OutputDef drive;
    drive.kind = OutputKind::LayerDrive;
    drive.source = S(negated);
    drive.fadeTicks = 3;
    drive.rigInput = 7;
    drive.hostKind = kHostKindDouble;
    b.Output(drive);
    b.Locomotion(S(vec), LocomotionMode::Capsule, 5, 1000);
    BitsHost host;
    auto brain = Make(b.Done(), &host);

    for (int t = 1; t <= 4; ++t) {
        CHECK(brain->PushInput(0, 0, Value::Float(3e38f)));
        host.doubles.clear();
        host.floats.clear();
        brain->Tick();
    }
    // Slots: still NaN, in the one pattern.
    for (uint32_t slot : {out, negated, summed, delayed}) {
        const float f = brain->GetSlot(slot).f[0];
        CHECK_MSG(f != f && bits(f) == kNaN, "slot %d holds 0x%08x", int(slot),
                  unsigned(bits(f)));
    }
    const Value v3 = brain->GetSlot(vec);
    CHECK(bits(v3.f[0]) == kNaN && v3.f[1] == 1.0f && bits(v3.f[2]) == kNaN);
    // Infinities are deterministic already and are left alone.
    CHECK(bits(brain->GetSlot(infSlot).f[0]) == 0x7f800000u);

    // What the host was handed on the last tick.
    size_t nan64 = 0, nan32 = 0;
    for (uint64_t u : host.doubles) {
        const bool isNaN = (u & 0x7fffffffffffffffull) > 0x7ff0000000000000ull;
        CHECK_MSG(!isNaN || u == kNaN64, "the host got the NaN 0x%016llx",
                  static_cast<unsigned long long>(u));
        nan64 += isNaN;
    }
    for (uint32_t u : host.floats) {
        const bool isNaN = (u & 0x7fffffffu) > 0x7f800000u;
        CHECK_MSG(!isNaN || u == kNaN, "the host got the NaN 0x%08x", unsigned(u));
        nan32 += isNaN;
    }
    // Input 0, two components of input 2, the translation of input 4 and
    // the layer; input 1, two of input 3, the smoothed input 6 and two
    // capsule components.
    CHECK_MSG(nan64 >= 6, "%d", int(nan64));
    CHECK_MSG(nan32 >= 6, "%d", int(nan32));
    CHECK(std::count(host.doubles.begin(), host.doubles.end(),
                     0x7ff0000000000000ull) == 1); // input 5: +inf as it was

    // The snapshot holds no other NaN pattern either: no 0xffc00000
    // anywhere a float lives means the bytes are the same on every CPU.
    const std::vector<uint8_t> snap = Snap(*brain);
    size_t canonical = 0;
    for (size_t k = 0; k + 4 <= snap.size(); ++k) {
        const uint32_t u = uint32_t(snap[k]) | uint32_t(snap[k + 1]) << 8 |
                           uint32_t(snap[k + 2]) << 16 | uint32_t(snap[k + 3]) << 24;
        CHECK_MSG(u != 0xffc00000u, "an x86 default NaN at snapshot byte %d", int(k));
        canonical += u == kNaN;
    }
    CHECK(canonical >= 8);
    Value last;
    CHECK(brain->GetLastRigWrite(0, &last) && bits(last.f[0]) == kNaN);
}

/// Event windows: an event with windowTicks opens when it triggers and
/// closes that many ticks later, whatever happened in between.
void
TestEventWindows()
{
    Builder b;
    const uint32_t hit = b.Slot(Value::Bool(false));
    const uint32_t power = b.Slot(Value::Float(0));
    const uint32_t src = b.Source(0);
    const uint32_t hitCh = b.Channel(hit, Value::Bool(false));
    const uint32_t powerCh = b.Channel(power, Value::Float(0));
    const uint32_t swing = b.Event(S(hit), EventEdge::Rising, 4, {power});
    const uint32_t plain = b.Event(S(hit), EventEdge::Rising, 0, {power});
    const uint32_t one = b.Event(S(hit), EventEdge::Rising, 1);
    CHECK(swing == 0 && plain == 1 && one == 2);
    MockHost host;
    auto brain = Make(b.Done(), &host);
    auto tick = [&](bool pressed, float value) {
        if (pressed)
            brain->PushInput(hitCh, src, Value::Bool(true));
        brain->PushInput(powerCh, src, Value::Float(value));
        brain->Tick();
        return host.Take();
    };
    CHECK(tick(false, 1) == "");
    // Tick 2: the trigger rises. The windowed events open; the plain one
    // fires. Each carries the payload as of its own tick.
    CHECK(tick(true, 2) == "event 0 open float(2); event 1 float(2); event 2 open");
    // Tick 3: the 1-tick window closes. The 4-tick one is open.
    CHECK(tick(false, 3) == "event 2 close");
    // Tick 4: a second rising edge inside the open window is dropped for
    // the windowed event, not deferred; the others take it.
    CHECK(tick(true, 4) == "event 1 float(4); event 2 open");
    CHECK(tick(false, 5) == "event 2 close");
    // Tick 6 = 2 + 4: the close, with the payload of tick 6.
    CHECK(tick(false, 6) == "event 0 close float(6)");
    CHECK(tick(false, 7) == "");
    // An edge on the very tick a window closes opens the next one, after
    // the close: open on 8, close and open on 12.
    CHECK(tick(true, 8) == "event 0 open float(8); event 1 float(8); event 2 open");
    CHECK(tick(false, 9) == "event 2 close");
    CHECK(tick(false, 10) == "");
    CHECK(tick(false, 11) == "");
    CHECK(tick(true, 12) == "event 0 close float(12); event 0 open float(12); "
                            "event 1 float(12); event 2 open");
    // The open window is part of the state: a restored instance closes it
    // on the same tick.
    const std::vector<uint8_t> open = Snap(*brain);
    CHECK(tick(false, 13) == "event 2 close");
    CHECK(tick(false, 14) == "");
    CHECK(tick(false, 15) == "");
    CHECK(tick(false, 16) == "event 0 close float(16)");
    CHECK(brain->Restore(open.data(), open.size()));
    CHECK(tick(false, 13) == "event 2 close");
    CHECK(tick(false, 14) == "");
    CHECK(tick(false, 15) == "");
    CHECK(tick(false, 16) == "event 0 close float(16)");
    CHECK(tick(false, 17) == "");

    // An event that goes inactive while its window is open still closes
    // on its tick. The event is held by state B of the chain.
    Chain c;
    const uint32_t payload = c.b.Slot(Value::Float(5));
    const uint32_t window = c.b.Event(CB(true), EventEdge::Rising, 3, {payload});
    c.b.OnUpdate(c.states[1], window);
    MockHost chainHost;
    auto chain = Make(c.b.Done(), &chainHost);
    auto step = [&](bool advance) {
        if (advance)
            chain->PushInput(c.go, c.src, Value::Event(true));
        chain->Tick();
        return chainHost.Take();
    };
    const std::string name = "event " + std::to_string(window);
    CHECK(step(false) == "");
    CHECK(step(true) == name + " open float(5)"); // B on tick 2
    CHECK(step(true) == "");                     // C on tick 3: inactive now
    CHECK(step(false) == "");
    CHECK(step(false) == name + " close float(5)"); // tick 5 = 2 + 3
    CHECK(step(false) == "");
    // A window that outlives a null host changes nothing but the calls.
    auto quiet = Make(c.b.Done(), nullptr);
    for (int t = 0; t < 8; ++t)
        quiet->Tick();
}

/// The controls a drag is holding, by index.
void
TestHeldRigInputs()
{
    Builder b;
    const uint32_t held = b.Slot(Value::Bool(false));
    b.Binding(CF(1), 4, kHostKindDouble);
    b.Binding(CF(2), 9, kHostKindDouble);
    b.p.manipHeldSlot = held;
    b.p.manipReleaseBlendTicks = 2;
    auto brain = Make(b.Done(), nullptr);
    uint32_t inputs[4] = {99, 99, 99, 99};
    CHECK(brain->GetHeldRigInputs(inputs, 4) == 0 && inputs[0] == 99);
    CHECK(brain->GetHeldRigInputs(nullptr, 0) == 0);

    // Queued drags count from the tick that samples them, like the flag.
    CHECK(brain->PushDrag(9, Value::Float(5), true));
    CHECK(brain->PushDrag(2, Value::Float(6), true)); // no output's input
    CHECK(brain->PushDrag(30, Value::Float3(1, 2, 3), true));
    CHECK(brain->GetHeldRigInputs(inputs, 4) == 0);
    brain->Tick();
    CHECK(brain->GetSlot(held) == Value::Bool(true));
    CHECK(brain->GetHeldRigInputs(inputs, 4) == 3);
    CHECK(inputs[0] == 2 && inputs[1] == 9 && inputs[2] == 30 && inputs[3] == 99);
    // A short buffer gets the first entries; the count is still the total.
    uint32_t two[2] = {99, 99};
    CHECK(brain->GetHeldRigInputs(two, 2) == 3 && two[0] == 2 && two[1] == 9);
    CHECK(brain->GetHeldRigInputs(nullptr, 0) == 3);
    CHECK(brain->GetHeldRigInputs(nullptr, 5) == 3);

    // A released input is no longer held, though its blend still runs.
    CHECK(brain->PushDrag(9, Value(), false));
    brain->Tick();
    CHECK(brain->GetHeldRigInputs(inputs, 4) == 2 && inputs[0] == 2 && inputs[1] == 30);
    CHECK(brain->PushDrag(2, Value(), false));
    CHECK(brain->PushDrag(30, Value(), false));
    brain->Tick();
    CHECK(brain->GetHeldRigInputs(inputs, 4) == 0);
    CHECK(brain->GetSlot(held) == Value::Bool(false));
}


/// SetHeld: the held flag and GetHeldRigInputs follow it, the brain's
/// own write does not stop, and it survives snapshots and replays.
void
TestSetHeld()
{
    Builder b;
    const uint32_t held = b.Slot(Value::Bool(false));
    b.Binding(CF(1), 1, 0);
    b.p.manipHeldSlot = held;
    b.p.manipPauseWhileHeld = true;
    b.p.manipReleaseBlendTicks = 2;
    const auto program = b.Done();
    MockHost host;
    auto brain = Make(program, &host);
    auto step = [&]() {
        brain->Tick();
        return host.Take();
    };
    CHECK(!brain->SetHeld(kNone, true));
    CHECK(brain->SetHeld(50, false)); // nothing held it: no entry
    CHECK(step() == "set 1 d 1; commit");
    std::vector<uint8_t> fresh(brain->GetSnapshotMaxSize(0));
    fresh.resize(brain->Snapshot(fresh.data(), fresh.size()));
    CHECK(!fresh.empty());
    brain->SetRecording(true);

    // Sampled at the next tick; the brain keeps writing, no pause.
    CHECK(brain->SetHeld(1, true));
    CHECK(brain->SetHeld(7, false));
    CHECK(brain->SetHeld(7, true)); // the later call wins
    uint32_t inputs[4] = {99, 99, 99, 99};
    CHECK(brain->GetHeldRigInputs(inputs, 4) == 0);
    CHECK(brain->GetSlot(held) == Value::Bool(false));
    CHECK(step() == "set 1 d 1; commit");
    CHECK(brain->GetSlot(held) == Value::Bool(true));
    CHECK(brain->GetHeldRigInputs(inputs, 4) == 2 && inputs[0] == 1 && inputs[1] == 7);
    CHECK(step() == "set 1 d 1; commit");

    std::vector<uint8_t> snap(brain->GetSnapshotMaxSize(1));
    snap.resize(brain->Snapshot(snap.data(), snap.size()));
    CHECK(!snap.empty());

    // A drag on the hold-only input takes the kind of its value; its
    // release leaves the hold alone and reports as usual.
    CHECK(brain->PushDrag(7, Value::Float3(1, 2, 3), true));
    CHECK(step() == "set 1 d 1; set 7 v3d 1 2 3; commit");
    CHECK(brain->PushDrag(7, Value(), false));
    CHECK(step() == "set 1 d 1; set 7 v3d 1 2 3; commit; released 7 float3(1,2,3) commit 0");
    CHECK(brain->GetHeldRigInputs(inputs, 4) == 2);
    CHECK(step() == "set 1 d 1; reset 7; commit");
    CHECK(brain->SetHeld(1, false));
    CHECK(brain->SetHeld(7, false));
    CHECK(step() == "set 1 d 1; commit"); // no release for a hold
    CHECK(brain->GetSlot(held) == Value::Bool(false));
    CHECK(brain->GetHeldRigInputs(inputs, 4) == 0);
    // The hold-only entry is gone: the state is the fresh one again.
    std::vector<uint8_t> after(brain->GetSnapshotMaxSize(0));
    after.resize(brain->Snapshot(after.data(), after.size()));
    CHECK(after.size() == fresh.size());

    // The holds come back with a restore.
    CHECK(brain->Restore(snap.data(), snap.size()));
    CHECK(brain->GetSlot(held) == Value::Bool(true));
    CHECK(brain->GetHeldRigInputs(inputs, 4) == 2 && inputs[0] == 1 && inputs[1] == 7);

    // A replay of the recording reproduces every tick.
    const std::vector<InputEvent> events = brain->GetRecording();
    size_t holds = 0;
    for (const InputEvent &e : events)
        holds += e.kind == InputEvent::Kind::Held;
    CHECK(holds == 4);
    MockHost replayHost;
    auto replica = Make(program, &replayHost);
    replica->Tick();
    replayHost.Take();
    std::vector<std::string> original = {
        "set 1 d 1; commit", "set 1 d 1; commit", "set 1 d 1; set 7 v3d 1 2 3; commit",
        "set 1 d 1; set 7 v3d 1 2 3; commit; released 7 float3(1,2,3) commit 0",
        "set 1 d 1; reset 7; commit", "set 1 d 1; commit"};
    for (const std::string &expect : original) {
        replica->ReplayNextTick(events);
        replica->Tick();
        CHECK(replayHost.Take() == expect);
    }
    CHECK(replica->GetSlot(held) == Value::Bool(false));
    std::vector<uint8_t> replayed(replica->GetSnapshotMaxSize(0));
    replayed.resize(replica->Snapshot(replayed.data(), replayed.size()));
    CHECK(replayed == after);
}

} // namespace

int
main()
{
    TestBindingBlend();
    TestHoldOnExit();
    TestSmoothing();
    TestLayerDrive();
    TestDrags();
    TestLocomotion();
    TestEvents();
    TestEventWindows();
    TestLayerFadeAnyRange();
    TestLayerFadeWithCrossFade();
    TestNaNBitsAreCanonical();
    TestHeldRigInputs();
    TestSetHeld();
    TestConversions();
    TestProceduralRoot();
    TestCreateRefusesRigWrites();
    TestNullHost();
    return Finish("brainRuntimeOutputs");
}
