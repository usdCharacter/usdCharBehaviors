/// Step 3 and 5 of the tick: op evaluation, cycle-breaking delays, slot
/// writes and their merge rules, seeded random ops, and Create's refusals.

#include "testUtil.h"

using namespace brainTest;

namespace {

void
TestOrderAndDelay()
{
    Builder b;
    const uint32_t result = b.Slot(Value::Float(0));
    const uint32_t toggle = b.Slot(Value::Bool(false));
    const uint32_t elapsed = b.Slot(Value::Float(0));
    const uint32_t sum = b.Op("math.add", {CF(1), CF(2)});
    const uint32_t product = b.Op("math.mul", {W(sum), CF(4)});
    b.Write(W(product), result);
    // not -> delay -> not: the not reads the delay's wire, which the delay
    // (later in the list) publishes from its state before any op runs.
    const uint32_t inverted = b.Op("bool.not", {Ref()});
    const uint32_t delayed = b.Op("delay.bool", {W(inverted)});
    b.p.ops[2].inputs[0] = W(delayed);
    b.Write(W(inverted), toggle);
    // Unconnected inputs take the op's defaults; state counts ticks.
    b.Write(W(b.Op("timer.elapsed", {CB(true)})), elapsed);
    auto brain = Make(b.Done(), nullptr);

    for (int t = 1; t <= 6; ++t) {
        brain->Tick();
        CHECK(brain->GetSlot(result) == Value::Float(12));
        CHECK_MSG(brain->GetSlot(toggle) == Value::Bool(t % 2 == 1), "tick %d", t);
        CHECK(brain->GetSlot(elapsed) == Value::Float(float(t) * brain->GetDt()));
    }
    CHECK(brain->GetDt() == float(1.0 / 60.0));
}

void
TestWritesLandAtEndOfTick()
{
    Builder b;
    const uint32_t a = b.Slot(Value::Float(0));
    const uint32_t seenByOp = b.Slot(Value::Float(-1));
    const uint32_t copied = b.Slot(Value::Float(-1));
    // The reader runs after the writer's op and still sees the old value.
    b.Write(W(b.Op("math.add", {S(a), CF(1)})), a);
    b.Write(W(b.Op("math.add", {S(a), CF(0)})), seenByOp);
    // A slot-to-slot write reads the committed value too, not the pending one.
    b.Write(S(a), copied);
    auto brain = Make(b.Done(), nullptr);
    for (int t = 1; t <= 5; ++t) {
        brain->Tick();
        CHECK(brain->GetSlot(a) == Value::Float(float(t)));
        CHECK(brain->GetSlot(seenByOp) == Value::Float(float(t - 1)));
        CHECK(brain->GetSlot(copied) == Value::Float(float(t - 1)));
        CHECK(brain->GetSlotMeta(a).tick == uint64_t(t));
        CHECK(brain->GetSlotMeta(a).source == kNone);
    }
}

void
TestMergeRules()
{
    Builder b;
    const uint32_t last = b.Slot(Value::Float(0), MergeRule::None);
    const uint32_t mx = b.Slot(Value::Float(0), MergeRule::Max);
    const uint32_t mx3 = b.Slot(Value::Float3(0, 0, 0), MergeRule::Max);
    const uint32_t any = b.Slot(Value::Bool(false), MergeRule::Or);
    const uint32_t sum = b.Slot(Value::Float(100), MergeRule::Sum);
    const uint32_t sumInt = b.Slot(Value::Int(100), MergeRule::Sum);
    const uint32_t untouched = b.Slot(Value::Float(4), MergeRule::Sum);
    b.Write(CF(3), last);
    b.Write(CF(5), last);
    b.Write(CF(5), mx);
    b.Write(CF(3), mx);
    b.Write(C(Value::Float3(1, 9, 2)), mx3);
    b.Write(C(Value::Float3(4, 0, 2)), mx3);
    b.Write(CB(false), any);
    b.Write(CB(true), any);
    b.Write(CB(false), any);
    b.Write(CF(3), sum);
    b.Write(CF(5), sum);
    b.Write(CF(0.5f), sum);
    b.Write(C(Value::Int(2)), sumInt);
    b.Write(C(Value::Int(3)), sumInt);
    auto brain = Make(b.Done(), nullptr);
    for (int t = 0; t < 2; ++t) {
        brain->Tick();
        CHECK(brain->GetSlot(last) == Value::Float(5));
        CHECK(brain->GetSlot(mx) == Value::Float(5));
        CHECK(brain->GetSlot(mx3) == Value::Float3(4, 9, 2));
        CHECK(brain->GetSlot(any) == Value::Bool(true));
        // The tick's writers are summed; the old value is replaced.
        CHECK(brain->GetSlot(sum) == Value::Float(8.5f));
        CHECK(brain->GetSlot(sumInt) == Value::Int(5));
        CHECK(brain->GetSlot(untouched) == Value::Float(4));
        CHECK(brain->GetSlotMeta(untouched).tick == 0);
    }
}

void
TestRandom()
{
    Builder b;
    const uint32_t value = b.Slot(Value::Float(0));
    const uint32_t coin = b.Slot(Value::Bool(false));
    b.Op("math.add", {CF(0), CF(0)}); // so the random op is node 1
    b.Write(W(b.Op("random.uniform", {CF(0), CF(1)})), value);
    b.Write(W(b.Op("random.chance", {CF(0.5f)})), coin);
    b.p.seed = 11;
    const auto program = b.Done();

    std::string error;
    auto a = Brain::Create(program, nullptr, &error);
    auto same = Brain::Create(program, nullptr, &error);
    auto other = Brain::Create(program, nullptr, uint64_t(12), &error);
    CHECK(a && same && other);
    if (!a || !same || !other)
        return;
    // Pinned, from an independent evaluation of the generator: the 24-bit
    // draws of (seed 11, tick t, node 1) and (seed 11, tick t, node 2) for
    // t = 1 .. 8 and of (seed 12, tick t, node 1) for t = 1, 2. A draw u
    // is the float u / 2^24; the coin is u < 2^23.
    const uint32_t uniform11[8] = {8708228u, 13186613u, 4183949u, 1429478u,
                                   0, 0, 0, 0};
    const uint32_t chance11[8] = {1155288u,  2743560u,  9883553u, 4607858u,
                                  10506287u, 12528975u, 5467929u, 8724569u};
    const uint32_t uniform12[2] = {8945897u, 3367408u};
    int differ = 0, heads = 0;
    for (uint64_t t = 1; t <= 64; ++t) {
        a->Tick();
        same->Tick();
        other->Tick();
        if (t <= 4)
            CHECK_MSG(a->GetSlot(value) ==
                          Value::Float(float(uniform11[t - 1]) / 16777216.0f),
                      "tick %d", int(t));
        if (t <= 8)
            CHECK_MSG(a->GetSlot(coin) == Value::Bool(chance11[t - 1] < 8388608u),
                      "tick %d", int(t));
        if (t <= 2)
            CHECK(other->GetSlot(value) ==
                  Value::Float(float(uniform12[t - 1]) / 16777216.0f));
        // The same seed gives the same draw; every draw is in [0, 1).
        CHECK(a->GetSlot(value) == same->GetSlot(value));
        CHECK(a->GetSlot(coin) == same->GetSlot(coin));
        CHECK(a->GetSlot(value).f[0] >= 0.0f && a->GetSlot(value).f[0] < 1.0f);
        differ += a->GetSlot(value) != other->GetSlot(value);
        heads += a->GetSlot(coin).AsBool();
    }
    CHECK(differ > 56);
    CHECK(heads > 12 && heads < 52);
}

void
TestCreateRefusals()
{
    std::string error;
    CHECK(!Brain::Create(nullptr, nullptr, &error));
    CHECK(!error.empty());

    { // Fails ValidateProgram.
        Builder b;
        b.Slot(Value::Float(0));
        b.Write(CF(1), 5);
        error.clear();
        CHECK(!Brain::Create(std::make_shared<const Program>(b.p), nullptr, &error));
        CHECK(!error.empty());
    }
    { // An op the registry lacks.
        Builder b;
        b.Op("math.add", {CF(1), CF(2)});
        b.p.opNames[0] = "no.such.op";
        error.clear();
        CHECK(!Brain::Create(std::make_shared<const Program>(b.p), nullptr, &error));
        CHECK(error.find("no.such.op") != std::string::npos);
    }
    { // Another version of an op.
        Builder b;
        b.Op("math.add", {CF(1), CF(2)});
        b.p.ops[0].opVersion = 9;
        CHECK(!Brain::Create(std::make_shared<const Program>(b.p), nullptr, &error));
    }
    { // An input of the wrong type.
        Builder b;
        b.Op("math.add", {CF(1), CB(true)});
        CHECK(!Brain::Create(std::make_shared<const Program>(b.p), nullptr, &error));
    }
    { // A wire read before any op writes it.
        Builder b;
        b.Op("math.add", {CF(1), Ref()});
        b.Op("math.add", {CF(1), CF(2)});
        b.p.ops[0].inputs[1] = W(1);
        CHECK(!Brain::Create(std::make_shared<const Program>(b.p), nullptr, &error));
    }
    { // Outputs past the wire table.
        Builder b;
        b.Op("math.add", {CF(1), CF(2)});
        b.p.wires.clear();
        CHECK(!Brain::Create(std::make_shared<const Program>(b.p), nullptr, &error));
    }
    { // State past the state words.
        Builder b;
        b.Op("timer.elapsed", {CB(true)});
        b.p.opStateWords = 0;
        CHECK(!Brain::Create(std::make_shared<const Program>(b.p), nullptr, &error));
    }
    { // The empty program runs.
        Builder b;
        auto brain = Make(b.Done(), nullptr);
        brain->Tick();
        CHECK(brain->GetTick() == 1);
        CHECK(brain->GetActiveState(0) == kNone);
        CHECK(brain->GetFiredTransitions().empty());
    }
}

} // namespace

int
main()
{
    TestOrderAndDelay();
    TestWritesLandAtEndOfTick();
    TestMergeRules();
    TestRandom();
    TestCreateRefusals();
    return Finish("brainRuntimeOps");
}
