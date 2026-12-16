/// The upper limits of program.h and the machine structure rules, held by
/// ValidateProgram and so by WriteProgram and ReadProgram: a small file
/// cannot ask an instance for unbounded memory, an unbounded tick or an
/// unbounded walk.

#include "testProgram.h"

using namespace brain;
using namespace brainTest;

/// Expects ValidateProgram and WriteProgram to refuse \p program with a
/// reason containing \p part.
static void
ExpectInvalid(const Program &program, const char *part, int line)
{
    std::string error;
    const bool valid = ValidateProgram(program, &error);
    if (valid || error.find(part) == std::string::npos) {
        std::fprintf(stderr, "line %d: expected a refusal containing \"%s\", got %s \"%s\"\n",
                     line, part, valid ? "success" : "refusal", error.c_str());
        ++g_failures;
    }
    CHECK(!ValidateProgram(program, nullptr));
    std::vector<uint8_t> bytes;
    CHECK(!WriteProgram(program, &bytes, nullptr));
}
#define EXPECT_INVALID(program, part) ExpectInvalid(program, part, __LINE__)

static void
ExpectValid(const Program &program, int line)
{
    std::string error;
    if (!ValidateProgram(program, &error)) {
        std::fprintf(stderr, "line %d: expected a valid program, got \"%s\"\n",
                     line, error.c_str());
        ++g_failures;
    }
}
#define EXPECT_VALID(program) ExpectValid(program, __LINE__)

/// Adds a machine nested in \p parentState (kNone: top-level) with one
/// state, its initial one; returns the state.
static uint32_t
AddMachine(Program &p, uint32_t parentState)
{
    const uint32_t machine = uint32_t(p.machines.size());
    const uint32_t state = uint32_t(p.states.size());
    MachineDef m;
    m.parentState = parentState;
    m.initialState = state;
    m.states.push_back(state);
    m.label = "machine" + std::to_string(machine);
    p.machines.push_back(m);
    StateDef s;
    s.machine = machine;
    s.label = "state" + std::to_string(state);
    p.states.push_back(s);
    if (parentState != kNone)
        p.states[parentState].childMachine = machine;
    return state;
}

static void
TestTableLimits()
{
    // The documented values: changing one is a decision, not a refactor.
    CHECK(kMaxSlots == 1048576 && kMaxOps == 1048576 && kMaxWires == 1048576);
    CHECK(kMaxSlotWrites == 1048576 && kMaxStates == 1048576);
    CHECK(kMaxTransitions == 1048576 && kMaxOutputs == 1048576);
    CHECK(kMaxChannels == 4096 && kMaxSources == 256);
    CHECK(kMaxMachines == 65536 && kMaxTaps == 65536);
    CHECK(kMaxSensors == 65536 && kMaxGoals == 65536);
    CHECK(kMaxTransitionsPerTick == 64 && kMaxMachineDepth == 64);
    CHECK(kMaxOpStateWords == 255);

    EXPECT_VALID(Program());

    // Sources and channels: at the limit, and one past it. Their product
    // sizes the pending push table, 6000 x 6000 in the reviewer's file.
    {
        Program p;
        p.sources.resize(kMaxSources);
        EXPECT_VALID(p);
        p.sources.resize(kMaxSources + 1);
        EXPECT_INVALID(p, "the source table has 257 entries, the limit is 256");
    }
    {
        Program p;
        p.slots.push_back(SlotDef());
        p.slots[0].merge = MergeRule::Sum;
        ChannelDef c;
        c.slot = 0;
        p.channels.assign(kMaxChannels, c);
        EXPECT_VALID(p);
        p.channels.push_back(c);
        EXPECT_INVALID(p, "the channel table has 4097 entries, the limit is 4096");
        p.channels.assign(6000, c);
        p.sources.resize(6000);
        EXPECT_INVALID(p, "the source table has 6000 entries");
    }
    // Every other table, one past its limit. The entries are defaults:
    // the size is refused before anything walks them.
    {
        Program p;
        p.taps.resize(kMaxTaps + 1);
        EXPECT_INVALID(p, "the tap table has 65537 entries, the limit is 65536");
    }
    {
        Program p;
        p.sensors.resize(kMaxSensors + 1);
        EXPECT_INVALID(p, "the sensor table has 65537 entries");
    }
    {
        Program p;
        p.goals.resize(kMaxGoals + 1);
        EXPECT_INVALID(p, "the goal table has 65537 entries");
    }
    {
        Program p;
        p.machines.resize(kMaxMachines + 1);
        EXPECT_INVALID(p, "the machine table has 65537 entries");
    }
    {
        Program p;
        p.slots.resize(kMaxSlots + 1);
        EXPECT_INVALID(p, "the slot table has 1048577 entries, the limit is 1048576");
    }
    {
        Program p;
        p.ops.resize(kMaxOps + 1);
        EXPECT_INVALID(p, "the op table has 1048577 entries");
    }
    {
        Program p;
        p.opNames.resize(kMaxOps + 1);
        EXPECT_INVALID(p, "the op name table has 1048577 entries");
    }
    {
        Program p;
        p.wires.resize(kMaxWires + 1);
        EXPECT_INVALID(p, "the wire table has 1048577 entries");
    }
    {
        Program p;
        p.slotWrites.resize(kMaxSlotWrites + 1);
        EXPECT_INVALID(p, "the slot write table has 1048577 entries");
    }
    {
        Program p;
        p.states.resize(kMaxStates + 1);
        EXPECT_INVALID(p, "the state table has 1048577 entries");
    }
    {
        Program p;
        p.transitions.resize(kMaxTransitions + 1);
        EXPECT_INVALID(p, "the transition table has 1048577 entries");
    }
    {
        Program p;
        p.outputs.resize(kMaxOutputs + 1);
        EXPECT_INVALID(p, "the output table has 1048577 entries");
    }
}

static void
TestOpStateWords()
{
    // No op, so no state: the reviewer's 2^28 words in a 100-byte file.
    Program p;
    p.opStateWords = 0x10000000u;
    EXPECT_INVALID(p, "268435456 op state words, more than its 0 ops can use");
    p.opStateWords = 1;
    EXPECT_INVALID(p, "1 op state words");

    // One op: at most 255 words.
    p.opNames.push_back("some.op");
    OpDef op;
    p.ops.push_back(op);
    p.wires.push_back(ValueType::Float);
    p.opStateWords = kMaxOpStateWords;
    EXPECT_VALID(p);
    p.opStateWords = kMaxOpStateWords + 1;
    EXPECT_INVALID(p, "256 op state words, more than its 1 ops can use (255 each)");

    // The reader refuses the same thing in a file: the rich image with
    // its state word count patched.
    std::vector<uint8_t> image;
    CHECK(WriteProgram(BuildRichProgram(), &image, nullptr));
    for (int k = 0; k < 4; ++k)
        image[internal::kV1OpStateWordsOffset + k] = uint8_t(0x10000000u >> (8 * k));
    CHECK(internal::SealImage(&image));
    Program read;
    std::string error;
    CHECK(!ReadExact(image, &read, &error));
    CHECK_CONTAINS(error, "op state words");
}

static void
TestTransitionsPerTick()
{
    Program p;
    AddMachine(p, kNone);
    p.entryMachine = 0;
    p.machines[0].maxTransitionsPerTick = kMaxTransitionsPerTick;
    EXPECT_VALID(p);
    p.machines[0].maxTransitionsPerTick = kMaxTransitionsPerTick + 1;
    EXPECT_INVALID(p, "allows 65 transitions per tick, the limit is 64");
    p.machines[0].maxTransitionsPerTick = 50000000u;
    EXPECT_INVALID(p, "allows 50000000 transitions per tick");
    p.machines[0].maxTransitionsPerTick = 0;
    EXPECT_INVALID(p, "allows no transitions");
}

static void
TestMachineNesting()
{
    // A chain of nested machines at the depth limit, and one deeper.
    {
        Program p;
        uint32_t state = AddMachine(p, kNone);
        p.entryMachine = 0;
        for (uint32_t depth = 2; depth <= kMaxMachineDepth; ++depth)
            state = AddMachine(p, state);
        EXPECT_VALID(p);
        AddMachine(p, state);
        EXPECT_INVALID(p, "machine 'machine64' is nested deeper than 64 machines");
    }
    // Two machines nested in each other that the entry machine does not
    // reach: no walk starting at the entry would find the loop.
    {
        Program p;
        AddMachine(p, kNone); // machine 0, the entry
        p.entryMachine = 0;
        const uint32_t a = AddMachine(p, kNone);
        const uint32_t b = AddMachine(p, a);
        EXPECT_VALID(p); // unreachable, but a tree
        p.machines[1].parentState = b;
        p.states[b].childMachine = 1;
        EXPECT_INVALID(p, "is nested inside itself");
    }
    // A machine nested in its own state.
    {
        Program p;
        const uint32_t s = AddMachine(p, kNone);
        p.machines[0].parentState = s;
        p.states[s].childMachine = 0;
        EXPECT_INVALID(p, "machine 'machine0' is nested inside itself");
    }
    // The entry machine is top-level.
    {
        Program p;
        const uint32_t s = AddMachine(p, kNone);
        AddMachine(p, s);
        p.entryMachine = 1;
        EXPECT_INVALID(p, "entry machine 'machine1' is nested in a state");
        p.entryMachine = 0;
        EXPECT_VALID(p);
    }
}

static void
TestGoalStates()
{
    Program p;
    const uint32_t top = AddMachine(p, kNone);
    p.entryMachine = 0;
    const uint32_t nested = AddMachine(p, top);
    const uint32_t stray = AddMachine(p, kNone); // top-level, not the entry
    const uint32_t strayChild = AddMachine(p, stray);
    GoalDef g;
    g.score = ConstRef(Value::Float(1));
    g.label = "goal";
    p.goals.push_back(g);

    // A goal may enter a state of the entry machine or of one nested in it.
    p.goals[0].enterState = top;
    EXPECT_VALID(p);
    p.goals[0].enterState = nested;
    EXPECT_VALID(p);
    // Not one the entry machine never reaches: nothing steps that machine.
    p.goals[0].enterState = stray;
    EXPECT_INVALID(p, "goal 'goal' enters state 'state2', whose machine the "
                      "entry machine does not reach");
    p.goals[0].enterState = strayChild;
    EXPECT_INVALID(p, "whose machine the entry machine does not reach");
}

int
main()
{
    TestTableLimits();
    TestOpStateWords();
    TestTransitionsPerTick();
    TestMachineNesting();
    TestGoalStates();
    return Finish("brainBinaryLimitsTest");
}
