/// Step 4 of the tick: state machines, transitions, blends, nesting and
/// goals, with the spec's jump/land example built by hand.

#include "testUtil.h"

#include <algorithm>

using namespace brainTest;

namespace {

/// Ground -> Jump on the jump event; Jump lasts at least 9 ticks; Jump ->
/// Land when the left foot touches down while falling; Land raises the
/// crouch layer and plants the foot; Land -> Ground with a 15-tick blend.
void
TestJumpLand()
{
    Builder b;
    const uint32_t jumpSlot = b.Slot(Value::Bool(false));
    const uint32_t footL = b.Slot(Value::Bool(false));
    const uint32_t vspeed = b.Slot(Value::Float(0));
    const uint32_t footPos = b.Slot(Value::Float3(0, 0, 0));
    const uint32_t player = b.Source(0);
    const uint32_t jump = b.Channel(jumpSlot, Value::Event(false), "jump");
    auto tap = [&b](uint32_t slot) {
        TapDef t;
        t.rigOpOutput = uint32_t(b.p.taps.size());
        t.slot = slot;
        b.p.taps.push_back(t);
        return uint32_t(b.p.taps.size() - 1);
    };
    const uint32_t tapFoot = tap(footL), tapSpeed = tap(vspeed), tapPos = tap(footPos);
    const uint32_t falling = b.Op("compare.less", {S(vspeed), CF(0)});
    const uint32_t landing = b.Op("bool.and", {S(footL), W(falling)});

    const uint32_t m = b.Machine();
    const uint32_t ground = b.State(m, "Ground");
    const uint32_t jumping = b.State(m, "Jump", 9);
    const uint32_t land = b.State(m, "Land", 5);
    const uint32_t toJump = b.Transition(ground, jumping, S(jumpSlot));
    const uint32_t toLand = b.Transition(jumping, land, W(landing));
    const uint32_t toGround = b.Transition(land, ground, Ref(), 15, BlendCurve::Linear);

    const uint32_t kCrouch = 10, kFoot = 20;
    const uint32_t crouch = b.Layer(1, 4, kCrouch, 0);
    b.OnEnter(land, crouch);
    const uint32_t plant = b.Binding(S(footPos), kFoot, 6);
    b.OnEnter(land, plant);

    MockHost host;
    auto brain = Make(b.Done(), &host);
    CHECK(brain->GetActiveState(m) == ground); // before any tick

    const std::string foot = "set 20 v3d 1 2 3";
    for (uint64_t t = 1; t <= 40; ++t) {
        if (t == 5)
            brain->PushInput(jump, player, Value::Event(true));
        if (t >= 8) { // the rig reports a touchdown from tick 8 on
            brain->FeedTap(tapFoot, Value::Bool(true));
            brain->FeedTap(tapSpeed, Value::Float(-1));
            brain->FeedTap(tapPos, Value::Float3(1, 2, 3));
        }
        brain->Tick();
        const std::string log = host.Take();
        const std::vector<uint32_t> &fired = brain->GetFiredTransitions();

        // Exact transition ticks: the jump on its event tick 5; Jump's 9
        // ticks end on tick 14 although the guard held from tick 8; Land's
        // 5 ticks end on tick 19.
        const uint32_t state = t < 5 ? ground : t < 14 ? jumping : t < 19 ? land : ground;
        CHECK_MSG(brain->GetActiveState(m) == state, "tick %d", int(t));
        if (t == 5)
            CHECK(fired == std::vector<uint32_t>{toJump});
        else if (t == 14)
            CHECK(fired == std::vector<uint32_t>{toLand});
        else if (t == 19)
            CHECK(fired == std::vector<uint32_t>{toGround});
        else
            CHECK_MSG(fired.empty(), "tick %d", int(t));
        // The 15-tick blend covers ticks 19 .. 33.
        CHECK_MSG(brain->IsBlending(m) == (t >= 19 && t < 34), "tick %d", int(t));

        // The host call log, tick by tick.
        std::string want;
        if (t >= 14 && t < 19) {
            // The crouch layer rises 1/4 per tick; the foot is planted.
            const float crouchNow = t - 14 >= 3 ? 1.0f : 0.25f * float(t - 13);
            want = "set 10 d " + Num(crouchNow) + "; " + foot + "; commit";
        } else if (t >= 19 && t < 34) {
            // Land fades out with the blend: the layer follows its
            // weight, the foot stays planted until the weight is 0.
            const float weight = 1.0f * (1.0f - float(t - 19) / 15.0f);
            want = "set 10 d " + Num(double(1.0f * weight)) + "; " + foot + "; commit";
        } else if (t >= 34 && t < 37) {
            // Land is inactive from tick 34. The foot is reset at once.
            // The layer's fade step counts down 3, 2, 1 from its 4 fade
            // ticks, scaling the level the last active tick left.
            const float level = 1.0f * (1.0f - 14.0f / 15.0f);
            const float step = float(37 - t);
            want = "set 10 d " + Num(double(level * (step / 4.0f))) +
                   (t == 34 ? "; reset 20" : "") + "; commit";
        } else if (t == 37) {
            want = "reset 10; commit";
        }
        CHECK_MSG(log == want, "tick %d: got '%s', want '%s'", int(t), log.c_str(),
                  want.c_str());

        Value written;
        CHECK(brain->GetLastRigWrite(kFoot, &written) == (t >= 14 && t < 34));
        if (t >= 14 && t < 34)
            CHECK(written == Value::Float3(1, 2, 3));
    }
}

void
TestMinTicksAndChaining()
{
    { // minTicks: entered on tick 1, left on tick 1 + 3.
        Builder b;
        const uint32_t m = b.Machine();
        const uint32_t a = b.State(m, "A", 3);
        const uint32_t s = b.State(m, "B", 2);
        const uint32_t c = b.State(m, "C");
        b.Transition(a, s);
        b.Transition(s, c);
        auto brain = Make(b.Done(), nullptr);
        const uint32_t want[8] = {a, a, a, s, s, c, c, c};
        for (int t = 0; t < 8; ++t) {
            brain->Tick();
            CHECK_MSG(brain->GetActiveState(m) == want[t], "tick %d", t + 1);
        }
    }
    for (uint32_t limit = 1; limit <= 4; ++limit) {
        Builder b;
        const uint32_t m = b.Machine(kNone, limit);
        const uint32_t s0 = b.State(m, "S0");
        const uint32_t s1 = b.State(m, "S1");
        const uint32_t s2 = b.State(m, "S2");
        const uint32_t s3 = b.State(m, "S3", 1); // minTicks stops a chain
        const uint32_t s4 = b.State(m, "S4");
        const uint32_t t0 = b.Transition(s0, s1);
        const uint32_t t1 = b.Transition(s1, s2);
        const uint32_t t2 = b.Transition(s2, s3);
        const uint32_t t3 = b.Transition(s3, s4);
        auto brain = Make(b.Done(), nullptr);
        brain->Tick();
        const std::vector<uint32_t> all{t0, t1, t2};
        const uint32_t reach[5] = {s0, s1, s2, s3, s3};
        CHECK_MSG(brain->GetActiveState(m) == reach[limit], "limit %u", limit);
        CHECK(brain->GetFiredTransitions() ==
              std::vector<uint32_t>(all.begin(), all.begin() + std::min<uint32_t>(limit, 3)));
        if (limit >= 3) {
            brain->Tick(); // S3 has now been active for one tick
            CHECK(brain->GetActiveState(m) == s4);
            CHECK(brain->GetFiredTransitions() == std::vector<uint32_t>{t3});
        }
    }
    { // Guards are checked in list order; the first true one is taken.
        Builder b;
        const uint32_t m = b.Machine();
        const uint32_t a = b.State(m, "A");
        const uint32_t x = b.State(m, "X");
        const uint32_t y = b.State(m, "Y");
        b.Transition(a, x, CB(false));
        const uint32_t second = b.Transition(a, y, CB(true));
        b.Transition(a, x);
        auto brain = Make(b.Done(), nullptr);
        brain->Tick();
        CHECK(brain->GetActiveState(m) == y);
        CHECK(brain->GetFiredTransitions() == std::vector<uint32_t>{second});
    }
}

void
TestNonInterruptibleBlend()
{
    for (int interruptible = 0; interruptible < 2; ++interruptible) {
        Builder b;
        const uint32_t m = b.Machine();
        const uint32_t a = b.State(m, "A");
        const uint32_t s = b.State(m, "B");
        const uint32_t c = b.State(m, "C");
        b.Transition(a, s, Ref(), 5, BlendCurve::Smoothstep, interruptible != 0);
        b.Transition(s, c);
        auto brain = Make(b.Done(), nullptr);
        for (int t = 1; t <= 8; ++t) {
            brain->Tick();
            if (interruptible) {
                // B is left on the next tick, which ends the blend too.
                CHECK_MSG(brain->GetActiveState(m) == (t == 1 ? s : c), "tick %d", t);
                CHECK(brain->IsBlending(m) == (t == 1));
            } else {
                // Taken on tick 1 with 5 blend ticks: locked through tick
                // 5, free on tick 6.
                CHECK_MSG(brain->GetActiveState(m) == (t <= 5 ? s : c), "tick %d", t);
                CHECK_MSG(brain->IsBlending(m) == (t <= 5), "tick %d", t);
            }
        }
    }
    { // Inertialize runs as an instant switch.
        Builder b;
        const uint32_t m = b.Machine();
        const uint32_t a = b.State(m, "A");
        const uint32_t s = b.State(m, "B");
        const uint32_t t = b.Transition(a, s, Ref(), 5, BlendCurve::Linear, false);
        b.p.transitions[t].mode = BlendMode::Inertialize;
        auto brain = Make(b.Done(), nullptr);
        brain->Tick();
        CHECK(brain->GetActiveState(m) == s);
        CHECK(!brain->IsBlending(m));
    }
}

void
TestNested()
{
    for (int reset = 0; reset < 2; ++reset) {
        Builder b;
        const uint32_t goSlot = b.Slot(Value::Bool(false));
        const uint32_t backSlot = b.Slot(Value::Bool(false));
        const uint32_t src = b.Source(0);
        const uint32_t go = b.Channel(goSlot, Value::Event(false));
        const uint32_t back = b.Channel(backSlot, Value::Event(false));
        const uint32_t top = b.Machine();
        const uint32_t p1 = b.State(top, "P1", 0, reset != 0);
        const uint32_t p2 = b.State(top, "P2");
        b.Transition(p1, p2, S(goSlot));
        b.Transition(p2, p1, S(backSlot));
        const uint32_t child = b.Machine(p1);
        const uint32_t c1 = b.State(child, "C1", 2);
        const uint32_t c2 = b.State(child, "C2");
        b.Transition(c1, c2);
        // A machine nothing reaches never runs.
        const uint32_t orphan = b.Machine();
        b.State(orphan, "Lonely");
        // An event that fires when the child's state exits.
        const uint32_t left = b.Event(CB(true), EventEdge::Rising);
        b.OnExit(c2, left);

        MockHost host;
        auto brain = Make(b.Done(), &host);
        CHECK(brain->GetActiveState(top) == p1);
        CHECK(brain->GetActiveState(child) == c1);
        CHECK(brain->GetActiveState(orphan) == kNone);

        // C1 is entered on tick 1 and holds for 2 ticks.
        const uint32_t early[3] = {c1, c1, c2};
        for (int t = 0; t < 3; ++t) {
            brain->Tick();
            CHECK_MSG(brain->GetActiveState(child) == early[t], "tick %d", t + 1);
            CHECK(host.Take().empty());
        }
        brain->PushInput(go, src, Value::Event(true));
        brain->Tick(); // tick 4: the parent leaves P1
        CHECK(brain->GetActiveState(top) == p2);
        CHECK(brain->GetActiveState(child) == kNone);
        CHECK(host.Take() == "event " + std::to_string(left)); // C2 exited too
        brain->Tick();
        CHECK(host.Take().empty());

        brain->PushInput(back, src, Value::Event(true));
        brain->Tick(); // tick 6: back into P1
        CHECK(brain->GetActiveState(top) == p1);
        if (reset) {
            // The child restarts at C1, entered on tick 6: C2 on tick 8.
            CHECK(brain->GetActiveState(child) == c1);
            brain->Tick();
            CHECK(brain->GetActiveState(child) == c1);
            brain->Tick();
            CHECK(brain->GetActiveState(child) == c2);
        } else {
            CHECK(brain->GetActiveState(child) == c2); // resumed
        }
        CHECK(brain->GetActiveState(orphan) == kNone);
    }
}

void
TestGoals()
{
    Builder b;
    const uint32_t scoreA = b.Slot(Value::Float(0));
    const uint32_t scoreB = b.Slot(Value::Float(0));
    const uint32_t src = b.Source(0);
    const uint32_t chA = b.Channel(scoreA, Value::Float(0));
    const uint32_t chB = b.Channel(scoreB, Value::Float(0));
    const uint32_t m = b.Machine();
    const uint32_t idle = b.State(m, "Idle");
    const uint32_t doA = b.State(m, "DoA");
    const uint32_t doB = b.State(m, "DoB");
    GoalDef g;
    g.score = S(scoreA);
    g.weight = 1;
    g.commitTicks = 5;
    g.enterState = doA;
    b.p.goals.push_back(g);
    g.score = S(scoreB);
    g.weight = 0.5f;
    g.commitTicks = 0;
    g.enterState = doB;
    b.p.goals.push_back(g);
    auto brain = Make(b.Done(), nullptr);

    auto tick = [&](float a, float bScore) {
        brain->PushInput(chA, src, Value::Float(a));
        brain->PushInput(chB, src, Value::Float(bScore));
        brain->Tick();
        CHECK(brain->GetFiredTransitions().empty()); // a goal switch is not a transition
        return brain->GetActiveState(m);
    };
    CHECK(tick(0, 0) == idle);    // tick 1: no goal scores above 0
    CHECK(tick(-1, -2) == idle);  // tick 2
    CHECK(tick(1, 1.5f) == doA);  // tick 3: 1 * 1 beats 1.5 * 0.5
    // B is better from tick 4 on, but A was picked on tick 3 and commits
    // for 5 ticks: the switch is on tick 8.
    for (int t = 4; t <= 7; ++t)
        CHECK_MSG(tick(1, 4) == doA, "tick %d", t);
    CHECK(tick(1, 4) == doB);     // tick 8
    // B commits for 0 ticks: A takes over as soon as it is better.
    CHECK(tick(3, 4) == doA);     // tick 9
    // No goal scoring keeps the current one.
    CHECK(tick(0, 0) == doA);     // tick 10
    // A tie goes to the lowest index, which is already current.
    CHECK(tick(1, 2) == doA);     // tick 11
}

} // namespace

int
main()
{
    TestJumpLand();
    TestMinTicksAndChaining();
    TestNonInterruptibleBlend();
    TestNested();
    TestGoals();
    return Finish("brainRuntimeMachines");
}
