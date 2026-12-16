// Op ordering, wire and state layout, and determinism.

#include "testUtil.h"

#include "brainOps/ops.h"

#include <algorithm>
#include <numeric>

using namespace braintest;

namespace {

/// Every wire an op reads must come from an earlier op, or from an op
/// that breaks cycles (its outputs exist before the op list runs).
bool
OrderIsValid(const Program &p)
{
    std::vector<uint32_t> producer(p.wires.size(), kNone);
    for (size_t k = 0; k < p.ops.size(); ++k) {
        const OpInfo *info = FindOp(p.opNames[p.ops[k].opName]);
        if (!info)
            return false;
        for (uint32_t w = 0; w < info->outputCount; ++w) {
            if (p.ops[k].firstWire + w >= p.wires.size() ||
                producer[p.ops[k].firstWire + w] != kNone)
                return false;
            producer[p.ops[k].firstWire + w] = uint32_t(k);
        }
    }
    for (uint32_t owner : producer)
        if (owner == kNone)
            return false;
    for (size_t k = 0; k < p.ops.size(); ++k)
        for (const Ref &r : p.ops[k].inputs) {
            if (r.kind != RefKind::Wire)
                continue;
            const uint32_t from = producer[r.index];
            const OpInfo *info = FindOp(p.opNames[p.ops[from].opName]);
            if (from >= k && !info->breaksCycle)
                return false;
        }
    return true;
}

std::vector<std::string>
Labels(const Program &p)
{
    std::vector<std::string> labels;
    for (const OpDef &op : p.ops)
        labels.push_back(op.label);
    return labels;
}

using Names = std::vector<std::string>;

void
TestChainAuthoredBackwards()
{
    Builder b;
    const uint32_t s = b.Slot("flag", ValueType::Bool);
    b.Node("N0", "bool.not", {DescRef::Node(1)});
    b.Node("N1", "bool.not", {DescRef::Node(2)});
    b.Node("N2", "bool.not", {DescRef::Slot(s)});
    b.SlotWrite(DescRef::Node(0), s);
    Program p;
    if (!EXPECT_OK(b.d, &p))
        return;
    CHECK(Labels(p) == (Names{"N2", "N1", "N0"}));
    CHECK_EQ(p.ops[0].firstWire, 0u);
    CHECK_EQ(p.ops[1].firstWire, 1u);
    CHECK_EQ(p.ops[2].firstWire, 2u);
    CHECK(p.ops[1].inputs[0].kind == RefKind::Wire && p.ops[1].inputs[0].index == 0);
    CHECK(p.ops[2].inputs[0].kind == RefKind::Wire && p.ops[2].inputs[0].index == 1);
    // The slot write follows N0 to its final wire.
    CHECK(p.slotWrites[0].source.kind == RefKind::Wire);
    CHECK_EQ(p.slotWrites[0].source.index, 2u);
    CHECK(p.opNames == (Names{"bool.not"}));
    CHECK(OrderIsValid(p));
}

void
TestTiesByAuthoredIndex()
{
    Builder b;
    const uint32_t s = b.Slot("flag", ValueType::Bool);
    // N0 waits for N3; the others are ready at once and go in index order.
    b.Node("N0", "bool.not", {DescRef::Node(3)});
    b.Node("N1", "bool.not", {DescRef::Slot(s)});
    b.Node("N2", "bool.not", {DescRef::Slot(s)});
    b.Node("N3", "bool.not", {DescRef::Slot(s)});
    b.Node("N4", "bool.not", {DescRef::Node(0)});
    b.Node("N5", "bool.not", {DescRef::Slot(s)});
    Program p;
    if (!EXPECT_OK(b.d, &p))
        return;
    // After N3, N0 is the lowest ready index, so it runs before N5.
    CHECK(Labels(p) == (Names{"N1", "N2", "N3", "N0", "N4", "N5"}));
    CHECK(OrderIsValid(p));
}

void
TestCycleThroughDelay()
{
    Builder b;
    // Authored delay first: the order must still be A, then the delay.
    const uint32_t delay = b.Node("Hold", "delay.bool", {DescRef::Node(1)});
    const uint32_t a = b.Node("A", "bool.not", {DescRef::Node(delay)});
    (void)a;
    Program p;
    if (!EXPECT_OK(b.d, &p))
        return;
    CHECK(Labels(p) == (Names{"A", "Hold"}));
    CHECK(p.opNames == (Names{"bool.not", "delay.bool"}));
    CHECK_EQ(p.ops[0].firstWire, 0u); // A
    CHECK_EQ(p.ops[1].firstWire, 1u); // Hold
    // A reads the delay's emitted output; the delay stores A's output.
    CHECK(p.ops[0].inputs[0].kind == RefKind::Wire && p.ops[0].inputs[0].index == 1);
    CHECK(p.ops[1].inputs[0].kind == RefKind::Wire && p.ops[1].inputs[0].index == 0);
    CHECK_EQ(p.ops[0].firstState, 0u);
    CHECK_EQ(p.ops[1].firstState, 0u);
    CHECK_EQ(p.opStateWords, 1u);
    CHECK(OrderIsValid(p));

    // A delay may feed itself, and a longer loop needs only one delay.
    Builder self;
    self.Node("Self", "delay.bool", {DescRef::Node(0)});
    EXPECT_OK(self.d, &p);

    Builder ring;
    ring.Node("R0", "math.add", {DescRef::Node(3), DescRef::Const(Value::Float(1))});
    ring.Node("R1", "math.neg", {DescRef::Node(0)});
    ring.Node("R2", "delay.float", {DescRef::Node(1)});
    ring.Node("R3", "math.abs", {DescRef::Node(2)});
    if (EXPECT_OK(ring.d, &p)) {
        // R3 reads only the delay, so it is ready first after nothing.
        CHECK(Labels(p) == (Names{"R3", "R0", "R1", "R2"}));
        CHECK(OrderIsValid(p));
    }

    // Two delays in a row: the second waits for nothing but its own
    // producer rule (a breaksCycle producer imposes no order).
    Builder two;
    const uint32_t f = two.Slot("x", ValueType::Float);
    two.Node("D2", "delay.float", {DescRef::Node(1)});
    two.Node("D1", "delay.float", {DescRef::Slot(f)});
    if (EXPECT_OK(two.d, &p))
        CHECK(Labels(p) == (Names{"D2", "D1"}));
}

void
TestCycleWithoutDelay()
{
    Builder b;
    b.Node("Ping", "bool.not", {DescRef::Node(1)});
    b.Node("Pong", "bool.not", {DescRef::Node(0)});
    b.Node("Downstream", "bool.not", {DescRef::Node(1)});
    EXPECT_ERROR(b.d, "cycle", "'Ping'", "'Pong'");
    std::vector<Diagnostic> diags;
    Program p;
    CHECK(!Compile(b.d, &p, &diags));
    CHECK_EQ(Count(diags, Diagnostic::Severity::Error, "cycle"), 1);
    // A node fed by the cycle is not on it and is not named.
    CHECK(!Has(diags, Diagnostic::Severity::Error, "cycle", {"Downstream"}));

    Builder self;
    self.Node("Ouroboros", "bool.not", {DescRef::Node(0)});
    EXPECT_ERROR(self.d, "cycle", "'Ouroboros'");

    // Two separate cycles are both reported.
    Builder two;
    two.Node("A0", "bool.not", {DescRef::Node(1)});
    two.Node("A1", "bool.not", {DescRef::Node(0)});
    two.Node("B0", "math.neg", {DescRef::Node(3)});
    two.Node("B1", "math.neg", {DescRef::Node(4)});
    two.Node("B2", "math.neg", {DescRef::Node(2)});
    diags.clear();
    CHECK(!Compile(two.d, &p, &diags));
    CHECK_EQ(Count(diags, Diagnostic::Severity::Error, "cycle"), 2);
    CHECK(Has(diags, Diagnostic::Severity::Error, "cycle", {"'A0'", "'A1'"}));
    CHECK(Has(diags, Diagnostic::Severity::Error, "cycle", {"'B0'", "'B1'", "'B2'"}));

    // A delay elsewhere in the graph does not excuse a cycle it is not on.
    Builder off;
    off.Node("X", "bool.not", {DescRef::Node(1)});
    off.Node("Y", "bool.not", {DescRef::Node(0)});
    off.Node("Late", "delay.bool", {DescRef::Node(1)});
    EXPECT_ERROR(off.d, "cycle", "'X'", "'Y'");
}

void
TestStateWiresAndNames()
{
    Builder b;
    const uint32_t flag = b.Slot("flag", ValueType::Bool);
    const uint32_t vec = b.Slot("vec", ValueType::Float2);
    // Authored so the final order differs: Sum needs Split and Clock.
    b.Node("Sum", "math.add", {DescRef::Node(1, 1), DescRef::Node(2)});
    b.Node("Split", "vec.break2", {DescRef::Slot(vec)});
    b.Node("Clock", "timer.elapsed", {DescRef::Slot(flag)});
    b.Node("Edge", "edge.rising", {DescRef::Slot(flag)});
    b.Node("Latch", "bool.latch", {DescRef::Node(3)});
    b.Node("Sum2", "math.add", {DescRef::Node(0)});
    b.Node("Clamp", "math.clamp", {DescRef::Node(5), DescRef()});
    Program p;
    if (!EXPECT_OK(b.d, &p))
        return;
    CHECK(Labels(p) ==
          (Names{"Split", "Clock", "Sum", "Edge", "Latch", "Sum2", "Clamp"}));
    // First use in final order, deduplicated.
    CHECK(p.opNames == (Names{"vec.break2", "timer.elapsed", "math.add",
                              "edge.rising", "bool.latch", "math.clamp"}));
    const uint32_t names[] = {0, 1, 2, 3, 4, 2, 5};
    const uint32_t wires[] = {0, 2, 3, 4, 5, 6, 7};
    const uint32_t state[] = {0, 0, 1, 1, 2, 3, 3};
    for (size_t k = 0; k < p.ops.size(); ++k) {
        CHECK_EQ(p.ops[k].opName, names[k]);
        CHECK_EQ(p.ops[k].firstWire, wires[k]);
        CHECK_EQ(p.ops[k].firstState, state[k]);
    }
    CHECK_EQ(p.opStateWords, 3u);
    CHECK(p.wires ==
          (std::vector<ValueType>{ValueType::Float, ValueType::Float,
                                  ValueType::Float, ValueType::Float,
                                  ValueType::Bool, ValueType::Bool,
                                  ValueType::Float, ValueType::Float}));
    // Sum reads Split's second output (wire 1) and Clock (wire 2).
    CHECK(p.ops[2].inputs[0].kind == RefKind::Wire && p.ops[2].inputs[0].index == 1);
    CHECK(p.ops[2].inputs[1].kind == RefKind::Wire && p.ops[2].inputs[1].index == 2);
    // Unauthored inputs take the op's defaults as constants.
    CHECK_EQ(p.ops[4].inputs.size(), 2u); // Latch: reset defaults to false
    CHECK(p.ops[4].inputs[1].kind == RefKind::Const &&
          p.ops[4].inputs[1].constant == Value::Bool(false));
    CHECK_EQ(p.ops[5].inputs.size(), 2u); // Sum2: b defaults to 0
    CHECK(p.ops[5].inputs[1].kind == RefKind::Const &&
          p.ops[5].inputs[1].constant == Value::Float(0));
    CHECK_EQ(p.ops[6].inputs.size(), 3u); // Clamp: min 0 (Kind::None), max 1
    CHECK(p.ops[6].inputs[1].kind == RefKind::Const &&
          p.ops[6].inputs[1].constant == Value::Float(0));
    CHECK(p.ops[6].inputs[2].kind == RefKind::Const &&
          p.ops[6].inputs[2].constant == Value::Float(1));
    CHECK(OrderIsValid(p));
}

/// One graph of eight nodes, authored at the positions \p at gives.
/// It holds a loop Mix -> Toggle -> Hold -> Mix that Hold (a delay) breaks.
BrainDesc
ShuffledGraph(const std::vector<uint32_t> &at)
{
    enum { Less, Not, And, Hold, Mix, Toggle, Clock, Sum, Count };
    Builder b;
    const uint32_t f = b.Slot("speed", ValueType::Float);
    const uint32_t flag = b.Slot("flag", ValueType::Bool);
    const uint32_t out = b.Slot("out", ValueType::Float);
    b.d.nodes.resize(Count);
    auto put = [&](int id, const char *label, const char *op,
                   std::vector<DescRef> inputs) {
        NodeDesc &n = b.d.nodes[at[id]];
        n.label = label;
        n.op = op;
        n.inputs = std::move(inputs);
    };
    auto node = [&](int id) { return DescRef::Node(at[id]); };
    put(Less, "Less", "compare.less", {DescRef::Slot(f), DescRef::Const(Value::Float(2))});
    put(Not, "Not", "bool.not", {node(Less)});
    put(And, "And", "bool.and", {node(Less), node(Not)});
    put(Hold, "Hold", "delay.bool", {node(Toggle)});
    put(Mix, "Mix", "bool.or", {node(And), node(Hold)});
    put(Toggle, "Toggle", "bool.xor", {node(Mix), DescRef::Slot(flag)});
    put(Clock, "Clock", "timer.elapsed", {node(Toggle)});
    put(Sum, "Sum", "math.add", {node(Clock), DescRef::Slot(f)});
    b.SlotWrite(node(Sum), out);
    return b.d;
}

void
TestShuffledAuthoring()
{
    std::vector<uint32_t> at(8);
    std::iota(at.begin(), at.end(), 0u);
    Program first;
    if (!EXPECT_OK(ShuffledGraph(at), &first))
        return;
    CHECK(Labels(first) == (Names{"Less", "Not", "And", "Mix", "Toggle", "Hold",
                                  "Clock", "Sum"}));
    CHECK(OrderIsValid(first));

    uint32_t rng = 12345;
    for (int round = 0; round < 200; ++round) {
        for (size_t i = at.size() - 1; i > 0; --i) {
            rng = rng * 1664525u + 1013904223u;
            std::swap(at[i], at[(rng >> 8) % (i + 1)]);
        }
        const BrainDesc desc = ShuffledGraph(at);
        Program p;
        if (!EXPECT_OK(desc, &p))
            return;
        CHECK(OrderIsValid(p));
        CHECK_EQ(p.ops.size(), 8u);
        CHECK_EQ(p.wires.size(), 8u);
        CHECK_EQ(p.opStateWords, 2u);
        std::vector<std::string> sorted = Labels(p), want = Labels(first);
        std::sort(sorted.begin(), sorted.end());
        std::sort(want.begin(), want.end());
        CHECK(sorted == want);
        // Each op kept its own inputs: Sum still reads Clock's wire.
        for (const OpDef &op : p.ops) {
            if (op.label != "Sum")
                continue;
            const Ref &r = op.inputs[0];
            CHECK(r.kind == RefKind::Wire);
            for (const OpDef &other : p.ops)
                if (other.firstWire == r.index)
                    CHECK(other.label == "Clock");
        }
        // The same description compiles to the same program every time.
        Program again;
        CHECK(Compile(desc, &again, nullptr));
        std::string where;
        if (!SamePrograms(p, again, &where)) {
            std::printf("round %d: programs differ in %s\n", round, where.c_str());
            ++gFailures;
        }
    }
}

void
TestComparisonNoticesDifferences()
{
    std::vector<uint32_t> at(8);
    std::iota(at.begin(), at.end(), 0u);
    Program a, b;
    if (!EXPECT_OK(ShuffledGraph(at), &a))
        return;
    std::string where;
    b = a;
    CHECK(SamePrograms(a, b, &where));
    b.ops[3].inputs[1].index ^= 1;
    CHECK(!SamePrograms(a, b, &where) && where == "ops");
    b = a;
    b.wires[2] = ValueType::Float;
    CHECK(!SamePrograms(a, b, &where) && where == "wires");
    b = a;
    b.slots[0].initial.f[0] = -0.0f;
    CHECK(!SamePrograms(a, b, &where) && where == "slots");
    b = a;
    b.seed = 1;
    CHECK(!SamePrograms(a, b, &where) && where == "header");
}

} // namespace

int
main()
{
    TestChainAuthoredBackwards();
    TestTiesByAuthoredIndex();
    TestCycleThroughDelay();
    TestCycleWithoutDelay();
    TestStateWiresAndNames();
    TestShuffledAuthoring();
    TestComparisonNoticesDifferences();
    return Finish("brainCompileOrder");
}
