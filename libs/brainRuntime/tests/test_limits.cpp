/// The bounds of an instance: what Create refuses to allocate, how many
/// transitions one tick can take, how deep the machine walks go, and the
/// machine states Restore will not put an instance in.

#include "testUtil.h"

#include <cstring>

using namespace brainTest;

namespace {

void
PutU32(std::vector<uint8_t> &bytes, size_t at, uint32_t v)
{
    for (int k = 0; k < 4; ++k)
        bytes[at + k] = uint8_t(v >> (8 * k));
}

uint32_t
GetU32(const std::vector<uint8_t> &bytes, size_t at)
{
    uint32_t v = 0;
    for (int k = 0; k < 4; ++k)
        v |= uint32_t(bytes[at + k]) << (8 * k);
    return v;
}

/// Rewrites the trailing hash, so only the state checks can refuse.
void
Reseal(std::vector<uint8_t> &bytes)
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t k = 0; k + 8 < bytes.size(); ++k)
        h = (h ^ bytes[k]) * 0x100000001b3ull;
    for (int k = 0; k < 8; ++k)
        bytes[bytes.size() - 8 + k] = uint8_t(h >> (8 * k));
}

/// Offset of machine \p m's record in a snapshot of a program with no
/// slots and no op state: header 16, tick 8, goal fields 8, then 27 bytes
/// per machine (active, last, ticksInState, blend).
size_t
MachineAt(uint32_t m)
{
    return 16 + 8 + 8 + 27 * size_t(m);
}

std::unique_ptr<Brain>
Create(const Program &p, std::string *error)
{
    return Brain::Create(std::make_shared<const Program>(p), nullptr, error);
}

/// The reviewer's files: a few bytes that asked Create for gigabytes.
void
TestCreateRefusesOversizedState()
{
    std::string error;
    {
        // 2^28 op state words and no op to use them.
        Program p;
        p.opStateWords = 0x10000000u;
        CHECK(!Create(p, &error));
        CHECK(error.find("op state words") != std::string::npos);
    }
    {
        // 6000 channels x 6000 sources: a 36-million-entry push table.
        Program p;
        p.slots.push_back(SlotDef());
        p.slots[0].merge = MergeRule::Sum;
        p.sources.resize(6000);
        ChannelDef c;
        c.slot = 0;
        p.channels.assign(6000, c);
        error.clear();
        CHECK(!Create(p, &error));
        CHECK(error.find("source table has 6000 entries") != std::string::npos);
    }
    {
        // State words the validator's bound allows but the ops do not
        // use: Create wants exactly the sum of the bound ops' words.
        Builder b;
        b.Op("timer.elapsed", {CB(true)}); // 1 word
        b.Op("math.add", {CF(1), CF(2)});  // none
        Program p = *b.Done();
        CHECK(p.opStateWords == 1);
        CHECK(Create(p, &error));
        p.opStateWords = 2;
        CHECK(ValidateProgram(p, nullptr));
        error.clear();
        CHECK(!Create(p, &error));
        CHECK(error.find("2 op state words but its ops use 1") != std::string::npos);
        p.opStateWords = 510; // 2 ops x 255, the validator's ceiling
        CHECK(ValidateProgram(p, nullptr));
        CHECK(!Create(p, &error));
        p.opStateWords = 0;
        error.clear();
        CHECK(!Create(p, &error));
        CHECK(!error.empty());
    }
    {
        // The largest legal push table: 4096 channels x 256 sources.
        Program p;
        p.slots.push_back(SlotDef());
        p.slots[0].merge = MergeRule::Sum;
        p.sources.resize(kMaxSources);
        ChannelDef c;
        c.slot = 0;
        p.channels.assign(kMaxChannels, c);
        error.clear();
        auto brain = Create(p, &error);
        CHECK_MSG(brain != nullptr, "%s", error.c_str());
        if (brain) {
            CHECK(brain->PushInput(kMaxChannels - 1, kMaxSources - 1, Value::Float(3)));
            CHECK(brain->PushInput(0, 0, Value::Float(4)));
            brain->Tick();
            // The Sum slot: 4 from channel 0, defaults, then 3.
            CHECK(brain->GetSlot(0) == Value::Float(7));
            const std::vector<uint8_t> snap = Snap(*brain);
            CHECK(brain->Restore(snap.data(), snap.size()));
        }
    }
}

/// Two states that always step to each other: the machine takes exactly
/// maxTransitionsPerTick transitions on every tick, and at the limit of
/// 64 that is all a tick can be asked for.
void
TestTransitionStorm()
{
    Builder b;
    const uint32_t m = b.Machine(kNone, kMaxTransitionsPerTick);
    const uint32_t ping = b.State(m, "Ping"), pong = b.State(m, "Pong");
    const uint32_t there = b.Transition(ping, pong);
    const uint32_t back = b.Transition(pong, ping);
    // A nested machine under each, storming too: the tick's total is the
    // sum over the machines that run.
    const uint32_t inner = b.Machine(ping, 7);
    const uint32_t tick = b.State(inner, "Tick"), tock = b.State(inner, "Tock");
    b.Transition(tick, tock);
    b.Transition(tock, tick);
    auto brain = Make(b.Done(), nullptr);

    const size_t capacity = brain->GetFiredTransitions().capacity();
    CHECK(capacity >= 64 + 7);
    for (int t = 1; t <= 50; ++t) {
        brain->Tick();
        const std::vector<uint32_t> &fired = brain->GetFiredTransitions();
        CHECK_MSG(fired.size() == 64 + 7, "tick %d: %d transitions", t,
                  int(fired.size()));
        for (size_t k = 0; k < 64 && k < fired.size(); ++k)
            CHECK(fired[k] == (k % 2 == 0 ? there : back));
        // An even count leaves the machine where it started.
        CHECK(brain->GetActiveState(m) == ping);
        // The storage Create reserved is never outgrown.
        CHECK(fired.capacity() == capacity && fired.data() != nullptr);
    }
    const std::vector<uint8_t> snap = Snap(*brain);
    CHECK(brain->Restore(snap.data(), snap.size()));
    CHECK(brain->GetFiredTransitions().size() == 64 + 7);
    CHECK(brain->GetFiredTransitions().capacity() >= 64 + 7);

    // One past the limit is not a program.
    Program over = *b.Done();
    over.machines[m].maxTransitionsPerTick = kMaxTransitionsPerTick + 1;
    std::string error;
    CHECK(!Create(over, &error));
    CHECK(error.find("65 transitions per tick") != std::string::npos);
    over.machines[m].maxTransitionsPerTick = 50000000u;
    CHECK(!Create(over, &error));
}

/// Machines nested to the depth limit: entering, exiting and resuming the
/// whole chain in one tick.
void
TestDeepNesting()
{
    Builder b;
    const uint32_t flag = b.Slot(Value::Bool(false));
    b.Source(0);
    const uint32_t ch = b.Channel(flag, Value::Bool(false));
    const uint32_t notFlag = b.Op("bool.not", {S(flag)});
    const uint32_t top = b.Machine();
    const uint32_t on = b.State(top, "On", 0, false); // resumes its child
    const uint32_t off = b.State(top, "Off");
    b.Transition(on, off, S(flag));
    b.Transition(off, on, W(notFlag));
    std::vector<uint32_t> machines{top};
    std::vector<uint32_t> second; // the non-initial state of each nested machine
    uint32_t parent = on;
    const uint32_t exitEvent = b.Event(CB(true), EventEdge::Level);
    for (uint32_t depth = 2; depth <= kMaxMachineDepth; ++depth) {
        const uint32_t m = b.Machine(parent);
        const uint32_t first = b.State(m, "a" + std::to_string(depth), 0, false);
        const uint32_t next = b.State(m, "b" + std::to_string(depth), 0, false);
        b.Transition(first, next); // leaves the initial state on tick 1
        machines.push_back(m);
        second.push_back(next);
        parent = next;
    }
    b.OnExit(second.back(), exitEvent); // the deepest state
    MockHost host;
    auto brain = Make(b.Done(), &host);

    // Tick 1 .. 63: one level per tick moves to its second state, which
    // activates the next level.
    for (int t = 1; t <= 70; ++t)
        brain->Tick();
    for (size_t k = 1; k < machines.size(); ++k)
        CHECK(brain->GetActiveState(machines[k]) == second[k - 1]);
    host.Take();

    // Off: all 63 nested machines exit in one tick, the deepest state's
    // onExit event included.
    brain->PushInput(ch, 0, Value::Bool(true));
    brain->Tick();
    CHECK(brain->GetActiveState(top) == off);
    for (size_t k = 1; k < machines.size(); ++k)
        CHECK(brain->GetActiveState(machines[k]) == kNone);
    CHECK(host.Take() == "event " + std::to_string(exitEvent));

    // On again: every level resumes the state it was in (deep history).
    brain->Tick();
    CHECK(brain->GetActiveState(top) == on);
    for (size_t k = 1; k < machines.size(); ++k)
        CHECK(brain->GetActiveState(machines[k]) == second[k - 1]);
    const std::vector<uint8_t> snap = Snap(*brain);
    CHECK(brain->Restore(snap.data(), snap.size()));
}

/// The reviewer's forged snapshot: a program with two machines nested in
/// each other that the entry machine does not reach, a goal that enters
/// one of them, and a snapshot edited to mark both active made Tick
/// recurse without end. Each link of that chain is now refused.
void
TestForgedMachineStates()
{
    // The program itself: refused for the loop, and without the loop for
    // the goal.
    {
        Builder b;
        const uint32_t entry = b.Machine();
        b.State(entry, "e0");
        const uint32_t a = b.Machine();
        const uint32_t a1 = b.State(a, "a1"), a2 = b.State(a, "a2");
        const uint32_t inner = b.Machine(a1);
        const uint32_t b1 = b.State(inner, "b1");
        GoalDef g;
        g.score = CF(1);
        g.enterState = a2;
        g.label = "g";
        b.p.goals.push_back(g);
        std::string error;
        CHECK(!ValidateProgram(b.p, &error));
        CHECK(error.find("does not reach") != std::string::npos);
        CHECK(!Create(b.p, &error));

        b.p.goals.clear();
        CHECK(ValidateProgram(b.p, &error)); // unreachable but a tree
        b.p.machines[a].parentState = b1;
        b.p.states[b1].childMachine = a;
        error.clear();
        CHECK(!ValidateProgram(b.p, &error));
        CHECK(error.find("nested inside itself") != std::string::npos);
        CHECK(!Create(b.p, &error));
    }

    // Snapshots: entry machine 0 with states On (child machine 1) and
    // Off, and machine 2 top-level and never run.
    Builder b;
    const uint32_t entry = b.Machine();
    const uint32_t on = b.State(entry, "On"), off = b.State(entry, "Off");
    const uint32_t child = b.Machine(on);
    const uint32_t c0 = b.State(child, "c0");
    const uint32_t stray = b.Machine();
    b.p.entryMachine = entry;
    const uint32_t s0 = b.State(stray, "s0");
    auto brain = Make(b.Done(), nullptr);
    brain->Tick();
    const std::vector<uint8_t> good = Snap(*brain);
    CHECK(GetU32(good, MachineAt(entry)) == on);
    CHECK(GetU32(good, MachineAt(child)) == c0);
    CHECK(GetU32(good, MachineAt(stray)) == kNone);

    auto refused = [&](std::vector<uint8_t> bad, const char *what) {
        Reseal(bad);
        CHECK_MSG(!brain->Restore(bad.data(), bad.size()), "%s was accepted", what);
        CHECK_MSG(Snap(*brain) == good, "%s changed the state", what);
    };
    std::vector<uint8_t> bad = good;
    // A machine the entry machine does not reach, marked active.
    PutU32(bad, MachineAt(stray), s0);
    PutU32(bad, MachineAt(stray) + 4, s0);
    refused(bad, "an unreachable machine marked active");
    bad = good;
    PutU32(bad, MachineAt(stray) + 4, s0);
    refused(bad, "an unreachable machine with a state to resume");
    // The entry machine inactive.
    bad = good;
    PutU32(bad, MachineAt(entry), kNone);
    refused(bad, "an inactive entry machine");
    // A child inactive while its parent state is active.
    bad = good;
    PutU32(bad, MachineAt(child), kNone);
    refused(bad, "a nested machine inactive under its active parent state");
    // A child active while its parent state is not.
    bad = good;
    PutU32(bad, MachineAt(entry), off);
    PutU32(bad, MachineAt(entry) + 4, off);
    refused(bad, "a nested machine active under an inactive parent state");
    // The consistent version of that one is a state the program can be in.
    PutU32(bad, MachineAt(child), kNone);
    Reseal(bad);
    CHECK(brain->Restore(bad.data(), bad.size()));
    CHECK(brain->GetActiveState(entry) == off && brain->GetActiveState(child) == kNone);
    brain->Tick();

    // More fired transitions than a tick can take.
    CHECK(brain->Restore(good.data(), good.size()));
    const size_t firedAt = MachineAt(3);
    CHECK(GetU32(good, firedAt) == 0);
    bad = good;
    PutU32(bad, firedAt, 4); // the three machines allow one each
    bad.insert(bad.begin() + long(firedAt) + 4, 16, uint8_t(0));
    refused(bad, "more fired transitions than the machines allow");
}

} // namespace

int
main()
{
    TestCreateRefusesOversizedState();
    TestTransitionStorm();
    TestDeepNesting();
    TestForgedMachineStates();
    return Finish("brainRuntimeLimits");
}
