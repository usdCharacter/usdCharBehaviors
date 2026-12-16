/// Step 6 of the tick: rig bindings, layer drives, drags, locomotion,
/// events and the conversions to host kinds.

#include "testUtil.h"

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
    // B is entered on tick 2: the influence rises 1/4 of the range per
    // tick to 0.75.
    CHECK(step(true) == "set 3 f 0.25" + tail);
    CHECK(step(false) == "set 3 f 0.5" + tail);
    CHECK(step(false) == "set 3 f 0.75" + tail);
    CHECK(step(false) == "set 3 f 0.75" + tail);
    // C on tick 6: it falls at the same rate, and the tick it reaches 0
    // resets the input instead of writing 0.
    CHECK(step(true) == "set 3 f 0.5" + tail);
    CHECK(step(false) == "set 3 f 0.25" + tail);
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
            CHECK(step() == "set 1 d 4; commit");
            CHECK(brain->GetSlot(held) == Value::Bool(false));
            CHECK(step() == "set 1 d 3; commit");
            CHECK(step() == "set 1 d 2; commit");
        }
        CHECK(step() == "set 1 d 1; commit");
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
        if (release) {
            // No brain value to blend to: hold, then reset at the end.
            for (int k = 1; k < 4; ++k)
                CHECK(step() == "set 1 d 1; set 7 v3d 1 2 3; commit");
        }
        CHECK(step() == "set 1 d 1; reset 7; commit");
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
        if (t == 2 || t == 5 || t == 8)
            add("event 3"); // not again within 3 ticks of firing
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
    b.Binding(C(Value::Float2(1, 2)), 8, 6);         // unsupported: skipped
    b.Binding(CF(1), 9, 2);                          // unsupported: skipped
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
    TestConversions();
    TestNullHost();
    return Finish("brainRuntimeOutputs");
}
