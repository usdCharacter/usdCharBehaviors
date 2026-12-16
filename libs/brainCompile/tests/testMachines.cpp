// State machines: transition lists, fromAny expansion, nesting.

#include "testUtil.h"

using namespace braintest;

namespace {

using List = std::vector<uint32_t>;

void
TestFromAnyAndPriority()
{
    Builder b;
    const uint32_t m = b.Machine("M");
    const uint32_t A = b.State("A", m);
    const uint32_t B = b.State("B", m);
    const uint32_t C = b.State("C", m);
    const uint32_t D = b.State("D", m);
    const uint32_t t0 = b.Transition("AtoB", A, B, DescRef(), 0);
    const uint32_t t1 = b.Transition("AtoC", A, C, DescRef(), 5);
    // fromAny authored under A: it replaces `from`, so A lists it once.
    const uint32_t t2 = b.Transition("AnyToD", A, D, DescRef(), 5);
    b.d.transitions[t2].fromAny = true;
    const uint32_t t3 = b.Transition("AtoD", A, D, DescRef(), 0);
    // fromAny with no `from` at all: the machine is the target's.
    const uint32_t t4 = b.Transition("AnyToA", kNone, A, DescRef(), 10);
    b.d.transitions[t4].fromAny = true;
    const uint32_t t5 = b.Transition("BtoA", B, A, DescRef(), 5);
    const uint32_t t6 = b.Transition("BtoC", B, C, DescRef(), -3);
    const uint32_t t7 = b.Transition("BtoB", B, B, DescRef(), 5); // self

    Program p;
    if (!EXPECT_OK(b.d, &p))
        return;
    // Priority high to low; equal priorities keep authored order.
    CHECK(p.states[A].transitions == (List{t1, t2, t0, t3}));
    CHECK(p.states[B].transitions == (List{t4, t2, t5, t7, t6}));
    CHECK(p.states[C].transitions == (List{t4, t2}));
    CHECK(p.states[D].transitions == (List{t4})); // not AnyToD: D is its target
    CHECK_EQ(p.transitions[t2].to, D);
    CHECK_EQ(p.transitions[t2].priority, 5);
    CHECK_EQ(p.transitions[t6].priority, -3);
    CHECK(p.machines[m].states == (List{A, B, C, D}));
}

void
TestNestedMachines()
{
    Builder b;
    const uint32_t flag = b.Slot("flag", ValueType::Bool);
    b.SlotWrite(DescRef::Const(Value::Bool(true)), flag);
    const uint32_t main = b.Machine("Main");
    const uint32_t ground = b.State("Ground", main);
    const uint32_t air = b.State("Air", main);
    const uint32_t airSub = b.Machine("AirSub", air);
    // States of two machines interleaved in authored order.
    const uint32_t rise = b.State("Rise", airSub);
    const uint32_t swim = b.State("Swim", main);
    const uint32_t fall = b.State("Fall", airSub);
    const uint32_t fallSub = b.Machine("FallSub", fall);
    const uint32_t tumble = b.State("Tumble", fallSub);
    const uint32_t dive = b.State("Dive", fallSub);
    b.d.machines[fallSub].initialState = dive;
    b.d.machines[fallSub].maxTransitionsPerTick = 3;

    const uint32_t toAir = b.Transition("ToAir", ground, air, DescRef::Slot(flag));
    const uint32_t toFall = b.Transition("ToFall", rise, fall);
    const uint32_t anyRise = b.Transition("AnyToRise", fall, rise);
    b.d.transitions[anyRise].fromAny = true;
    const uint32_t toTumble = b.Transition("ToTumble", dive, tumble);
    const uint32_t toSwim = b.Transition("ToSwim", air, swim);
    const uint32_t toGround = b.Transition("ToGround", swim, ground);

    Program p;
    std::vector<Diagnostic> diags;
    if (!EXPECT_OK(b.d, &p, &diags))
        return;
    CHECK(diags.empty());
    CHECK_EQ(p.entryMachine, main);
    CHECK_EQ(p.machines[main].parentState, kNone);
    CHECK_EQ(p.machines[airSub].parentState, air);
    CHECK_EQ(p.machines[fallSub].parentState, fall);
    CHECK_EQ(p.states[ground].childMachine, kNone);
    CHECK_EQ(p.states[air].childMachine, airSub);
    CHECK_EQ(p.states[fall].childMachine, fallSub);
    CHECK_EQ(p.states[rise].childMachine, kNone);
    CHECK_EQ(p.states[swim].childMachine, kNone);
    CHECK(p.machines[main].states == (List{ground, air, swim}));
    CHECK(p.machines[airSub].states == (List{rise, fall}));
    CHECK(p.machines[fallSub].states == (List{tumble, dive}));
    CHECK_EQ(p.machines[main].initialState, ground);
    CHECK_EQ(p.machines[airSub].initialState, rise);
    CHECK_EQ(p.machines[fallSub].initialState, dive);
    CHECK_EQ(p.machines[fallSub].maxTransitionsPerTick, 3u);
    CHECK_EQ(p.states[rise].machine, airSub);
    CHECK_EQ(p.states[swim].machine, main);
    CHECK_EQ(p.states[dive].machine, fallSub);
    // A child machine's fromAny stays inside the child machine.
    CHECK(p.states[ground].transitions == (List{toAir}));
    CHECK(p.states[air].transitions == (List{toSwim}));
    CHECK(p.states[swim].transitions == (List{toGround}));
    CHECK(p.states[rise].transitions == (List{toFall}));
    CHECK(p.states[fall].transitions == (List{anyRise}));
    CHECK(p.states[dive].transitions == (List{toTumble}));
    CHECK(p.states[tumble].transitions.empty());
}

void
TestMachineErrors()
{
    auto two = [] {
        Builder b;
        const uint32_t main = b.Machine("Main");
        b.State("Ground", main);
        b.State("Air", main);
        const uint32_t sub = b.Machine("AirSub", 1);
        b.State("Rise", sub);
        b.State("Fall", sub);
        return b;
    };
    {
        Builder b = two();
        EXPECT_OK(b.d, nullptr);
    }
    { // a transition between machines
        Builder b = two();
        b.Transition("Escape", 2, 0);
        EXPECT_ERROR(b.d, "bad-index", "'Escape'", "'Rise'", "'Ground'");
    }
    { // a fromAny transition whose `from` is in another machine
        Builder b = two();
        const uint32_t t = b.Transition("Wild", 0, 3);
        b.d.transitions[t].fromAny = true;
        EXPECT_ERROR(b.d, "bad-index", "'Wild'", "'Ground'", "'Fall'");
    }
    { // target and source outside the state table
        Builder b = two();
        b.Transition("Nowhere", 0, 9);
        EXPECT_ERROR(b.d, "bad-index", "'Nowhere'", "target state 9");
        Builder c = two();
        c.Transition("FromNowhere", 9, 0);
        EXPECT_ERROR(c.d, "bad-index", "'FromNowhere'", "source state 9");
        Builder e = two();
        e.Transition("Unset", kNone, 0);
        EXPECT_ERROR(e.d, "bad-index", "'Unset'", "source state none");
        Builder f = two();
        f.Transition("NoTarget", 0, kNone);
        EXPECT_ERROR(f.d, "bad-index", "'NoTarget'", "target state none");
    }
    { // two machines under one state
        Builder b = two();
        const uint32_t extra = b.Machine("Second", 1);
        b.State("Only", extra);
        EXPECT_ERROR(b.d, "bad-index", "'Air'", "'AirSub'", "'Second'");
    }
    { // parent state outside the table
        Builder b = two();
        b.d.machines[1].parentState = 40;
        EXPECT_ERROR(b.d, "bad-index", "'AirSub'", "parent state 40");
    }
    { // a state naming a machine that does not exist
        Builder b = two();
        b.d.states[3].machine = 7;
        EXPECT_ERROR(b.d, "bad-index", "'Fall'", "machine 7");
    }
    { // initial state of another machine, unset, or outside the table
        Builder b = two();
        b.d.machines[1].initialState = 0;
        EXPECT_ERROR(b.d, "bad-index", "'AirSub'", "'Ground'");
        Builder c = two();
        c.d.machines[0].initialState = kNone;
        EXPECT_ERROR(c.d, "bad-index", "'Main'", "initial state none");
        Builder e = two();
        e.d.machines[0].initialState = 12;
        EXPECT_ERROR(e.d, "bad-index", "'Main'", "initial state 12");
        Builder f; // a machine with no states has no valid initial state
        f.Machine("Empty");
        EXPECT_ERROR(f.d, "bad-index", "'Empty'");
    }
    { // entry machine: nested, outside the table, missing
        Builder b = two();
        b.d.entryMachine = 1;
        EXPECT_ERROR(b.d, "bad-index", "'AirSub'", "top-level");
        Builder c = two();
        c.d.entryMachine = 5;
        EXPECT_ERROR(c.d, "bad-index", "entry machine 5");
        Builder e = two();
        e.d.entryMachine = kNone;
        EXPECT_ERROR(e.d, "bad-index", "no entry machine");
        Builder none; // no machines at all: no entry is fine
        Program p;
        if (EXPECT_OK(none.d, &p))
            CHECK_EQ(p.entryMachine, kNone);
    }
    { // a machine nested under its own state
        Builder b = two();
        b.d.machines[0].parentState = 2; // Main under Rise, Rise in AirSub
        b.d.entryMachine = 0;
        EXPECT_ERROR(b.d, "bad-index", "'Main'", "nested under one of its own");
    }
    { // maxTransitionsPerTick 0
        Builder b = two();
        b.d.machines[1].maxTransitionsPerTick = 0;
        EXPECT_ERROR(b.d, "bad-value", "'AirSub'", "maxTransitionsPerTick");
    }
    { // a goal must enter a state of the entry machine
        Builder b = two();
        const uint32_t s = b.Slot("want", ValueType::Float);
        b.SlotWrite(DescRef::Const(Value::Float(1)), s);
        b.Goal("Flee", DescRef::Slot(s), 1);
        Program p;
        if (EXPECT_OK(b.d, &p)) {
            CHECK_EQ(p.goals[0].enterState, 1u);
            CHECK_EQ(p.goals[0].commitTicks, 60u);
            CHECK(p.goals[0].weight == 1.0f);
        }
        b.d.goals[0].enterState = 3;
        EXPECT_ERROR(b.d, "bad-index", "'Flee'", "'Fall'", "entry machine");
        b.d.goals[0].enterState = 11;
        EXPECT_ERROR(b.d, "bad-index", "'Flee'", "enter state 11");
    }
}

} // namespace

int
main()
{
    TestFromAnyAndPriority();
    TestNestedMachines();
    TestMachineErrors();
    return Finish("brainCompileMachines");
}
