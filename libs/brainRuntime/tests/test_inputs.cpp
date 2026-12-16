/// Step 1 and 2 of the tick: channel arbitration, taps, sensors and the
/// upstream mind -> body link.

#include "testUtil.h"

#include <limits>

using namespace brainTest;

namespace {

void
TestOverrideAndDefault()
{
    Builder b;
    const uint32_t slot = b.Slot(Value::Float(0));
    const uint32_t player = b.Source(0);
    const uint32_t ai = b.Source(10);
    const uint32_t off = b.Source(99, Arbitration::Override, false);
    const uint32_t ch = b.Channel(slot, Value::Float(0.25f));
    const uint32_t out = b.OutChannel(slot, "out");
    auto brain = Make(b.Done(), nullptr);

    CHECK(brain->GetTick() == 0);
    CHECK(brain->GetSlot(slot) == Value::Float(0));
    CHECK(brain->GetSlotMeta(slot).tick == 0);

    CHECK(brain->PushInput(ch, player, Value::Float(0.3f)));
    CHECK(brain->PushInput(ch, ai, Value::Float(0.7f)));
    brain->Tick();
    CHECK(brain->GetTick() == 1);
    CHECK(brain->GetSlot(slot) == Value::Float(0.7f));
    CHECK(brain->GetSlotMeta(slot).source == ai);
    CHECK(brain->GetSlotMeta(slot).tick == 1);
    CHECK(brain->GetSlotMeta(slot).confidence == 1.0f);

    // Pushes are consumed: nobody pushed, the default lands.
    brain->Tick();
    CHECK(brain->GetSlot(slot) == Value::Float(0.25f));
    CHECK(brain->GetSlotMeta(slot).source == kNone);
    CHECK(brain->GetSlotMeta(slot).tick == 2);

    // A later push from the same source replaces the earlier one.
    CHECK(brain->PushInput(ch, player, Value::Float(0.1f)));
    CHECK(brain->PushInput(ch, player, Value::Float(0.2f)));
    brain->Tick();
    CHECK(brain->GetSlot(slot) == Value::Float(0.2f));
    CHECK(brain->GetSlotMeta(slot).source == player);

    // Refused pushes.
    CHECK(!brain->PushInput(ch, off, Value::Float(9)));       // disabled source
    CHECK(!brain->PushInput(ch, player, Value::Bool(true)));  // type mismatch
    CHECK(!brain->PushInput(out, player, Value::Float(1)));   // out channel
    CHECK(!brain->PushInput(77, player, Value::Float(1)));    // bad channel
    CHECK(!brain->PushInput(ch, 77, Value::Float(1)));        // bad source
    brain->Tick();
    CHECK(brain->GetSlot(slot) == Value::Float(0.25f));

    Value published;
    CHECK(brain->GetOutChannel(out, &published));
    CHECK(published == Value::Float(0.25f));
    CHECK(!brain->GetOutChannel(ch, &published));
}

void
TestMaxAndBlend()
{
    Builder b;
    const uint32_t f = b.Slot(Value::Float(0));
    const uint32_t flag = b.Slot(Value::Bool(false));
    const uint32_t v2 = b.Slot(Value::Float2(0, 0));
    const uint32_t top = b.Source(5, Arbitration::Max);
    const uint32_t low = b.Source(0, Arbitration::Override);
    const uint32_t blendA = b.Source(7, Arbitration::Blend);
    const uint32_t blendB = b.Source(7, Arbitration::Blend);
    const uint32_t chF = b.Channel(f, Value::Float(0));
    const uint32_t chFlag = b.Channel(flag, Value::Bool(false));
    const uint32_t chV2 = b.Channel(v2, Value::Float2(0, 0));
    auto brain = Make(b.Done(), nullptr);

    // Max is the top source's rule: every pusher takes part.
    brain->PushInput(chF, top, Value::Float(0.2f));
    brain->PushInput(chF, low, Value::Float(0.9f));
    brain->PushInput(chFlag, top, Value::Bool(false));
    brain->PushInput(chFlag, low, Value::Bool(true));
    brain->PushInput(chV2, top, Value::Float2(1, -4));
    brain->PushInput(chV2, low, Value::Float2(-2, 3));
    brain->Tick();
    CHECK(brain->GetSlot(f) == Value::Float(0.9f));
    CHECK(brain->GetSlotMeta(f).source == top);
    CHECK(brain->GetSlot(flag) == Value::Bool(true));
    CHECK(brain->GetSlot(v2) == Value::Float2(1, 3));

    // Blend averages the sources sharing the top priority and ignores the
    // rest; the lowest index of them is the recorded winner.
    brain->PushInput(chF, blendA, Value::Float(0.2f));
    brain->PushInput(chF, blendB, Value::Float(0.6f));
    brain->PushInput(chF, top, Value::Float(100));
    brain->PushInput(chV2, blendA, Value::Float2(1, 2));
    brain->PushInput(chV2, blendB, Value::Float2(3, 6));
    // Blend on a bool behaves as Override.
    brain->PushInput(chFlag, blendA, Value::Bool(false));
    brain->PushInput(chFlag, blendB, Value::Bool(true));
    brain->Tick();
    CHECK(brain->GetSlot(f) == Value::Float((0.2f + 0.6f) / 2.0f));
    CHECK(brain->GetSlotMeta(f).source == blendA);
    CHECK(brain->GetSlot(v2) == Value::Float2(2, 4));
    CHECK(brain->GetSlot(flag) == Value::Bool(false));

    // One blending source alone passes through bit for bit.
    brain->PushInput(chF, blendB, Value::Float(0.3f));
    brain->Tick();
    CHECK(brain->GetSlot(f) == Value::Float(0.3f));
    CHECK(brain->GetSlotMeta(f).source == blendB);
}

void
TestRangeAndEvents()
{
    Builder b;
    const uint32_t f = b.Slot(Value::Float(0));
    const uint32_t asBool = b.Slot(Value::Bool(false));
    const uint32_t asEvent = b.Slot(Value::Event(false));
    const uint32_t src = b.Source(0);
    const uint32_t chF = b.Channel(f, Value::Float(0));
    b.p.channels[chF].hasRange = true;
    b.p.channels[chF].rangeMin = -1;
    b.p.channels[chF].rangeMax = 1;
    const uint32_t chBool = b.Channel(asBool, Value::Event(false));
    const uint32_t chEvent = b.Channel(asEvent, Value::Event(false));
    auto brain = Make(b.Done(), nullptr);

    brain->PushInput(chF, src, Value::Float(5));
    brain->Tick();
    CHECK(brain->GetSlot(f) == Value::Float(1));
    brain->PushInput(chF, src, Value::Float(-5));
    brain->Tick();
    CHECK(brain->GetSlot(f) == Value::Float(-1));

    // An event is 1 for exactly the tick that consumes the push; a bool
    // slot holds it as a bool.
    brain->PushInput(chBool, src, Value::Event(true));
    brain->PushInput(chEvent, src, Value::Event(true));
    brain->Tick();
    CHECK(brain->GetSlot(asBool) == Value::Bool(true));
    CHECK(brain->GetSlot(asEvent) == Value::Event(true));
    brain->Tick();
    CHECK(brain->GetSlot(asBool) == Value::Bool(false));
    CHECK(brain->GetSlot(asEvent) == Value::Event(false));
    brain->PushInput(chBool, src, Value::Event(false));
    brain->Tick();
    CHECK(brain->GetSlot(asBool) == Value::Bool(false));
    CHECK(!brain->PushInput(chBool, src, Value::Bool(true))); // not an Event
}

void
TestTaps()
{
    Builder b;
    const uint32_t latest = b.Slot(Value::Float(-1));
    const uint32_t any = b.Slot(Value::Bool(false));
    const uint32_t all = b.Slot(Value::Bool(false));
    const uint32_t mn = b.Slot(Value::Float(0));
    const uint32_t mx = b.Slot(Value::Int(0));
    const uint32_t isFresh = b.Slot(Value::Bool(false));
    const uint32_t isSure = b.Slot(Value::Bool(false));
    auto tap = [&b](uint32_t slot, TapReduce reduce, float confidence) {
        TapDef t;
        t.rigOpOutput = uint32_t(b.p.taps.size());
        t.slot = slot;
        t.reduce = reduce;
        t.confidence = confidence;
        b.p.taps.push_back(t);
        return uint32_t(b.p.taps.size() - 1);
    };
    const uint32_t tLatest = tap(latest, TapReduce::Latest, 0.5f);
    const uint32_t tAny = tap(any, TapReduce::Any, 1);
    const uint32_t tAll = tap(all, TapReduce::All, 1);
    const uint32_t tMin = tap(mn, TapReduce::Min, 1);
    const uint32_t tMax = tap(mx, TapReduce::Max, 1);
    // Fresh for 0.04 s: ages 0, 1 and 2 ticks at 60 Hz.
    b.Write(W(b.Op("fresh.float", {S(latest), CF(0.04f)})), isFresh);
    b.Write(W(b.Op("confident.float", {S(latest), CF(0.6f)})), isSure);
    auto brain = Make(b.Done(), nullptr);

    // Never written: infinitely old, so never fresh; the confidence is 1.
    for (int t = 0; t < 4; ++t) {
        brain->Tick();
        CHECK_MSG(!brain->GetSlot(isFresh).AsBool(), "tick %d", t + 1);
        CHECK(brain->GetSlot(isSure).AsBool());
        CHECK(brain->GetSlot(latest) == Value::Float(-1));
        CHECK(brain->GetSlotMeta(latest).tick == 0);
    }

    CHECK(brain->FeedTap(tLatest, Value::Float(1)));
    CHECK(brain->FeedTap(tLatest, Value::Float(2)));
    CHECK(brain->FeedTap(tAny, Value::Bool(false)));
    CHECK(brain->FeedTap(tAny, Value::Bool(true)));
    CHECK(brain->FeedTap(tAny, Value::Bool(false)));
    CHECK(brain->FeedTap(tAll, Value::Bool(true)));
    CHECK(brain->FeedTap(tAll, Value::Bool(false)));
    CHECK(brain->FeedTap(tMin, Value::Float(3)));
    CHECK(brain->FeedTap(tMin, Value::Float(1)));
    CHECK(brain->FeedTap(tMin, Value::Float(2)));
    CHECK(brain->FeedTap(tMax, Value::Int(3)));
    CHECK(brain->FeedTap(tMax, Value::Int(8)));
    CHECK(brain->FeedTap(tMax, Value::Int(-2)));
    CHECK(!brain->FeedTap(tMax, Value::Float(2))); // type mismatch
    CHECK(!brain->FeedTap(99, Value::Float(2)));
    brain->Tick(); // tick 5
    CHECK(brain->GetSlot(latest) == Value::Float(2));
    CHECK(brain->GetSlotMeta(latest).tick == 5);
    CHECK(brain->GetSlotMeta(latest).confidence == 0.5f);
    CHECK(brain->GetSlot(any) == Value::Bool(true));
    CHECK(brain->GetSlot(all) == Value::Bool(false));
    CHECK(brain->GetSlot(mn) == Value::Float(1));
    CHECK(brain->GetSlot(mx) == Value::Int(8));
    CHECK(brain->GetSlot(isFresh).AsBool());
    CHECK(!brain->GetSlot(isSure).AsBool()); // 0.5 < 0.6

    // Not fed: value and meta stay, the age grows past the limit.
    const bool freshAfter[4] = {true, true, false, false};
    for (int t = 0; t < 4; ++t) {
        brain->Tick();
        CHECK_MSG(brain->GetSlot(isFresh).AsBool() == freshAfter[t], "tick %d", t + 6);
        CHECK(brain->GetSlot(latest) == Value::Float(2));
        CHECK(brain->GetSlotMeta(latest).tick == 5);
        CHECK(!brain->GetSlot(isSure).AsBool());
    }

    CHECK(brain->FeedTap(tAll, Value::Bool(true)));
    CHECK(brain->FeedTap(tAll, Value::Bool(true)));
    brain->Tick();
    CHECK(brain->GetSlot(all) == Value::Bool(true));
}

bool
AnswerVec(uint64_t now, uint32_t sensor, Value *result, float *confidence)
{
    if (sensor == 1) { // the wrong type: dropped
        *result = Value::Float(1);
        return true;
    }
    *result = Value::Float3(float(now), 2, 3);
    *confidence = 0.7f;
    return true;
}

void
TestSensors()
{
    Builder b;
    const uint32_t result = b.Slot(Value::Float3(0, 0, 0));
    const uint32_t other = b.Slot(Value::Bool(false));
    SensorDef s;
    s.periodTicks = 3;
    s.resultSlot = result;
    b.p.sensors.push_back(s);
    s.periodTicks = 4;
    s.resultSlot = other;
    b.p.sensors.push_back(s);
    MockHost host;
    host.answer = AnswerVec;
    auto brain = Make(b.Done(), &host);

    std::vector<std::string> log;
    for (uint64_t t = 1; t <= 7; ++t) {
        host.now = t;
        brain->Tick();
        log.push_back(host.Take());
        if (t <= 3) {
            // Queried on tick 3; the answer has not landed yet.
            CHECK(brain->GetSlot(result) == Value::Float3(0, 0, 0));
        } else if (t <= 6) {
            CHECK(brain->GetSlot(result) == Value::Float3(3, 2, 3));
            CHECK(brain->GetSlotMeta(result).tick == 4);
            CHECK(brain->GetSlotMeta(result).confidence == 0.7f);
        } else {
            CHECK(brain->GetSlot(result) == Value::Float3(6, 2, 3));
            CHECK(brain->GetSlotMeta(result).tick == 7);
        }
        CHECK(brain->GetSlot(other) == Value::Bool(false));
        CHECK(brain->GetSlotMeta(other).tick == 0);
    }
    const char *want[7] = {"", "", "query 0", "query 1", "", "query 0", ""};
    for (int t = 0; t < 7; ++t)
        CHECK_MSG(log[t] == want[t], "tick %d: '%s'", t + 1, log[t].c_str());
}

void
TestUpstream()
{
    // The mind counts ticks and publishes the count on "move".
    Builder m;
    const uint32_t count = m.Slot(Value::Float(0));
    m.Write(W(m.Op("math.add", {S(count), CF(1)})), count);
    const uint32_t mindOut = m.OutChannel(count, "move");
    auto mind = Make(m.Done(), nullptr);

    Builder b;
    const uint32_t moveSlot = b.Slot(Value::Float(0));
    const uint32_t otherSlot = b.Slot(Value::Float(0));
    const uint32_t wrongSlot = b.Slot(Value::Bool(false));
    const uint32_t player = b.Source(0);
    const uint32_t link = b.Source(5, Arbitration::Override, true, true);
    const uint32_t move = b.Channel(moveSlot, Value::Float(-1), "move");
    b.Channel(otherSlot, Value::Float(-2), "other");
    auto body = Make(b.Done(), nullptr);

    std::string error;
    CHECK(!body->SetUpstream(9, mind.get(), &error));
    CHECK(!error.empty());
    error.clear();
    CHECK(!body->SetUpstream(player, mind.get(), &error)); // not upstream
    CHECK(!error.empty());

    // A brain whose only out channel has another type under the label.
    Builder w;
    w.OutChannel(w.Slot(Value::Bool(false)), "move");
    auto wrong = Make(w.Done(), nullptr);
    error.clear();
    CHECK(!body->SetUpstream(link, wrong.get(), &error));
    CHECK(!error.empty());
    (void)wrongSlot;

    CHECK(body->SetUpstream(link, mind.get(), &error));
    for (int t = 1; t <= 5; ++t) {
        // The caller ticks the mind first: the body sees this tick's value.
        mind->Tick();
        body->PushInput(move, player, Value::Float(50)); // lower priority
        body->Tick();
        Value published;
        CHECK(mind->GetOutChannel(mindOut, &published));
        CHECK(published == Value::Float(float(t)));
        CHECK(body->GetSlot(moveSlot) == Value::Float(float(t)));
        CHECK(body->GetSlotMeta(moveSlot).source == link);
        CHECK(body->GetSlot(otherSlot) == Value::Float(-2)); // no such out
    }
    // Body first: it reads what the mind published on its last tick.
    body->Tick();
    CHECK(body->GetSlot(moveSlot) == Value::Float(5));
    mind->Tick();

    CHECK(body->SetUpstream(link, nullptr, &error)); // unlink
    body->Tick();
    CHECK(body->GetSlot(moveSlot) == Value::Float(-1));
    CHECK(body->GetSlotMeta(moveSlot).source == kNone);
}

/// In channels and no source: the push tables are empty, and every tick
/// writes each channel's default.
void
TestNoSources()
{
    Builder b;
    const uint32_t a = b.Slot(Value::Float(0));
    const uint32_t e = b.Slot(Value::Event(false));
    const uint32_t out = b.Slot(Value::Float(0));
    const uint32_t chA = b.Channel(a, Value::Float(2.5f));
    b.Channel(e, Value::Event(false));
    b.Write(W(b.Op("math.add", {S(a), CF(1)})), out);
    b.OutChannel(out, "out");
    auto brain = Make(b.Done(), nullptr);
    CHECK(!brain->PushInput(chA, 0, Value::Float(1)));
    const std::vector<uint8_t> start = Snap(*brain);
    for (uint64_t t = 1; t <= 3; ++t) {
        brain->Tick();
        CHECK(brain->GetSlot(a) == Value::Float(2.5f));
        CHECK(brain->GetSlotMeta(a).tick == t);
        CHECK(brain->GetSlotMeta(a).source == kNone);
        CHECK(brain->GetSlot(e) == Value::Event(false));
        CHECK(brain->GetSlot(out) == Value::Float(3.5f));
    }
    const std::vector<uint8_t> after = Snap(*brain);
    CHECK(brain->Restore(start.data(), start.size()));
    CHECK(brain->GetTick() == 0);
    CHECK(brain->Restore(after.data(), after.size()));
    CHECK(brain->GetTick() == 3);

    // No channels either, and nothing else: an empty program ticks.
    Builder empty;
    auto nothing = Make(empty.Done(), nullptr);
    nothing->Tick();
    CHECK(nothing->GetTick() == 1);
    CHECK(nothing->Restore(Snap(*nothing).data(), Snap(*nothing).size()));
}

uint32_t
AddTap(Builder &b, uint32_t slot, float confidence = 1)
{
    TapDef t;
    t.rigOpOutput = uint32_t(b.p.taps.size());
    t.slot = slot;
    t.confidence = confidence;
    b.p.taps.push_back(t);
    return uint32_t(b.p.taps.size() - 1);
}

bool
AnswerFive(uint64_t, uint32_t, Value *result, float *confidence)
{
    *result = Value::Float(5);
    *confidence = 0.25f;
    return true;
}

/// A slot's merge rule combines every writer of one tick, whatever the
/// writers are: channels, taps, sensor answers, slot writes and the manip
/// held flag, in that order. The first writer of the tick assigns.
void
TestMergeAcrossWriters()
{
    // Two taps into one Bool slot with Or.
    {
        Builder b;
        const uint32_t grounded = b.Slot(Value::Bool(false), MergeRule::Or);
        const uint32_t left = AddTap(b, grounded, 0.9f);
        const uint32_t right = AddTap(b, grounded, 0.4f);
        auto brain = Make(b.Done(), nullptr);
        const bool feeds[4][2] = {{false, true}, {true, false}, {false, false},
                                  {true, true}};
        for (uint64_t t = 1; t <= 4; ++t) {
            CHECK(brain->FeedTap(left, Value::Bool(feeds[t - 1][0])));
            CHECK(brain->FeedTap(right, Value::Bool(feeds[t - 1][1])));
            brain->Tick();
            CHECK_MSG(brain->GetSlot(grounded) ==
                          Value::Bool(feeds[t - 1][0] || feeds[t - 1][1]),
                      "tick %d", int(t));
            // The smaller confidence of the two writers.
            CHECK(brain->GetSlotMeta(grounded).confidence == 0.4f);
            CHECK(brain->GetSlotMeta(grounded).tick == t);
        }
        // One tap alone assigns: its value and its confidence.
        CHECK(brain->FeedTap(left, Value::Bool(false)));
        brain->Tick();
        CHECK(brain->GetSlot(grounded) == Value::Bool(false));
        CHECK(brain->GetSlotMeta(grounded).confidence == 0.9f);
        // Nobody fed: the slot and its meta stay.
        brain->Tick();
        CHECK(brain->GetSlotMeta(grounded).tick == 5);
    }
    // A channel and a slot write into one Float slot with Sum.
    {
        Builder b;
        const uint32_t total = b.Slot(Value::Float(100), MergeRule::Sum);
        const uint32_t seen = b.Slot(Value::Float(0));
        const uint32_t src = b.Source(0);
        const uint32_t ch = b.Channel(total, Value::Float(1));
        b.Write(CF(4), total);
        // What the ops read: the channel's value, before the write lands.
        b.Write(W(b.Op("math.add", {S(total), CF(0)})), seen);
        auto brain = Make(b.Done(), nullptr);
        CHECK(brain->PushInput(ch, src, Value::Float(3)));
        brain->Tick();
        CHECK(brain->GetSlot(total) == Value::Float(7));
        CHECK(brain->GetSlot(seen) == Value::Float(3));
        // Two writers of different kinds: no single source.
        CHECK(brain->GetSlotMeta(total).source == kNone);
        CHECK(brain->GetSlotMeta(total).confidence == 1);
        // Unpushed, the channel still writes first, with its default: the
        // sum starts over from it and never accumulates across ticks.
        for (int t = 0; t < 3; ++t) {
            brain->Tick();
            CHECK(brain->GetSlot(total) == Value::Float(5));
            CHECK(brain->GetSlot(seen) == Value::Float(1));
        }
    }
    // Two channels into one Max slot keep the source when both name it.
    {
        Builder b;
        const uint32_t peak = b.Slot(Value::Float(0), MergeRule::Max);
        const uint32_t low = b.Source(0);
        const uint32_t high = b.Source(1);
        const uint32_t chA = b.Channel(peak, Value::Float(-1));
        const uint32_t chB = b.Channel(peak, Value::Float(-2));
        auto brain = Make(b.Done(), nullptr);
        CHECK(brain->PushInput(chA, high, Value::Float(2)));
        CHECK(brain->PushInput(chB, high, Value::Float(6)));
        brain->Tick();
        CHECK(brain->GetSlot(peak) == Value::Float(6));
        CHECK(brain->GetSlotMeta(peak).source == high);
        CHECK(brain->PushInput(chA, high, Value::Float(2)));
        CHECK(brain->PushInput(chB, low, Value::Float(1)));
        brain->Tick();
        CHECK(brain->GetSlot(peak) == Value::Float(2));
        CHECK(brain->GetSlotMeta(peak).source == kNone);
        // Both defaults.
        brain->Tick();
        CHECK(brain->GetSlot(peak) == Value::Float(-1));
        CHECK(brain->GetSlotMeta(peak).source == kNone);
    }
    // A tap, a sensor answer and a slot write into one Sum slot.
    {
        Builder b;
        const uint32_t total = b.Slot(Value::Float(0), MergeRule::Sum);
        const uint32_t tap = AddTap(b, total, 0.5f);
        SensorDef s;
        s.periodTicks = 1;
        s.resultSlot = total;
        b.p.sensors.push_back(s);
        b.Write(CF(100), total);
        MockHost host;
        host.answer = AnswerFive;
        auto brain = Make(b.Done(), &host);
        brain->Tick(); // the write alone; the first query goes out
        CHECK(brain->GetSlot(total) == Value::Float(100));
        CHECK(brain->GetSlotMeta(total).confidence == 1);
        CHECK(brain->FeedTap(tap, Value::Float(20)));
        brain->Tick(); // tap 20, the answer 5, the write 100
        CHECK(brain->GetSlot(total) == Value::Float(125));
        CHECK(brain->GetSlotMeta(total).confidence == 0.25f);
        brain->Tick(); // the answer and the write
        CHECK(brain->GetSlot(total) == Value::Float(105));
    }
    // The manip held flag is the last writer of its slot.
    {
        Builder b;
        const uint32_t busy = b.Slot(Value::Bool(false), MergeRule::Or);
        const uint32_t src = b.Source(0);
        const uint32_t ch = b.Channel(busy, Value::Bool(false));
        b.p.manipHeldSlot = busy;
        b.Binding(CF(1), 0, 0);
        auto brain = Make(b.Done(), nullptr);
        brain->Tick();
        CHECK(brain->GetSlot(busy) == Value::Bool(false));
        CHECK(brain->PushDrag(0, Value::Float(2), true));
        brain->Tick();
        CHECK(brain->GetSlot(busy) == Value::Bool(true));
        CHECK(brain->PushDrag(0, Value(), false));
        CHECK(brain->PushInput(ch, src, Value::Bool(true)));
        brain->Tick();
        CHECK(brain->GetSlot(busy) == Value::Bool(true));
        brain->Tick();
        CHECK(brain->GetSlot(busy) == Value::Bool(false));
    }
}

bool
AnswerNonFinite(uint64_t now, uint32_t, Value *result, float *confidence)
{
    const float inf = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    *confidence = 1;
    switch (now) {
    case 1: *result = Value::Float3(1, nan, 3); break;
    case 2: *result = Value::Float3(inf, 2, 3); break;
    case 3: *result = Value::Float3(1, 2, 3); *confidence = nan; break;
    case 4: *result = Value::Float3(1, 2, 3); *confidence = inf; break;
    default: *result = Value::Float3(7, 8, 9); break;
    }
    return true;
}

/// A value from outside with a NaN or infinite component is refused and
/// changes nothing; a sensor answer with one is dropped.
void
TestNonFinite()
{
    const float inf = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Builder b;
    const uint32_t f = b.Slot(Value::Float(0));
    const uint32_t v3 = b.Slot(Value::Float3(0, 0, 0));
    const uint32_t q = b.Slot(Value::Quatf(0, 0, 0, 1));
    const uint32_t i = b.Slot(Value::Int(0));
    const uint32_t tapped = b.Slot(Value::Float2(0, 0));
    const uint32_t seen = b.Slot(Value::Float3(0, 0, 0));
    const uint32_t src = b.Source(0);
    const uint32_t chF = b.Channel(f, Value::Float(0));
    const uint32_t chV3 = b.Channel(v3, Value::Float3(0, 0, 0));
    const uint32_t chQ = b.Channel(q, Value::Quatf(0, 0, 0, 1));
    const uint32_t chI = b.Channel(i, Value::Int(0));
    const uint32_t tap = AddTap(b, tapped);
    SensorDef s;
    s.periodTicks = 1;
    s.resultSlot = seen;
    b.p.sensors.push_back(s);
    b.Binding(CF(1), 0, 0);
    MockHost host;
    host.answer = AnswerNonFinite;
    auto brain = Make(b.Done(), &host);
    brain->SetRecording(true);

    const std::vector<uint8_t> before = Snap(*brain);
    CHECK(!brain->PushInput(chF, src, Value::Float(nan)));
    CHECK(!brain->PushInput(chF, src, Value::Float(inf)));
    CHECK(!brain->PushInput(chF, src, Value::Float(-inf)));
    CHECK(!brain->PushInput(chV3, src, Value::Float3(0, 0, nan)));
    CHECK(!brain->PushInput(chQ, src, Value::Quatf(0, 0, 0, inf)));
    CHECK(!brain->FeedTap(tap, Value::Float2(nan, 0)));
    CHECK(!brain->FeedTap(tap, Value::Float2(0, -inf)));
    CHECK(!brain->PushDrag(0, Value::Float(nan), true));
    CHECK(!brain->PushDrag(5, Value::Float3(0, inf, 0), true)); // drag-only
    CHECK(Snap(*brain) == before);
    CHECK(brain->GetRecording().empty());

    // A component the type does not use is not looked at, and an integer
    // carries no float.
    Value stray = Value::Float(4);
    stray.f[3] = nan;
    CHECK(brain->PushInput(chF, src, stray));
    Value count = Value::Int(3);
    count.f[0] = inf;
    CHECK(brain->PushInput(chI, src, count));
    // A good push before a refused one stays.
    CHECK(brain->PushInput(chV3, src, Value::Float3(1, 2, 3)));
    CHECK(!brain->PushInput(chV3, src, Value::Float3(nan, 2, 3)));
    CHECK(brain->FeedTap(tap, Value::Float2(1, 2)));
    CHECK(!brain->FeedTap(tap, Value::Float2(nan, nan)));
    // A release carries no value and is not checked.
    CHECK(brain->PushDrag(0, Value::Float(2), true));
    host.now = 1;
    brain->Tick();
    CHECK(brain->GetSlot(f) == Value::Float(4));
    CHECK(brain->GetSlot(i) == Value::Int(3));
    CHECK(brain->GetSlot(v3) == Value::Float3(1, 2, 3));
    CHECK(brain->GetSlot(tapped) == Value::Float2(1, 2));
    CHECK(brain->PushDrag(0, Value::Float(nan), false));

    // Sensor answers of ticks 1..4 are not finite and never land; the
    // answer of tick 5 lands on tick 6.
    for (uint64_t t = 2; t <= 6; ++t) {
        CHECK(brain->GetSlot(seen) == Value::Float3(0, 0, 0));
        CHECK(brain->GetSlotMeta(seen).tick == 0);
        host.now = t;
        brain->Tick();
    }
    CHECK(brain->GetSlot(seen) == Value::Float3(7, 8, 9));
    CHECK(brain->GetSlotMeta(seen).tick == 6);
    size_t answers = 0;
    for (const InputEvent &e : brain->GetRecording())
        answers += e.kind == InputEvent::Kind::SensorAnswer;
    CHECK(answers == 2); // ticks 5 and 6

    // A replayed answer that is not finite is not injected.
    auto replay = Make(b.Done(), nullptr);
    InputEvent bad;
    bad.kind = InputEvent::Kind::SensorAnswer;
    bad.tick = 1;
    bad.index = 0;
    bad.value = Value::Float3(1, nan, 3);
    const std::vector<uint8_t> fresh = Snap(*replay);
    replay->ReplayNextTick({bad});
    CHECK(Snap(*replay) == fresh);
    bad.value = Value::Float3(1, 2, 3);
    bad.confidence = nan;
    replay->ReplayNextTick({bad});
    CHECK(Snap(*replay) == fresh);
}

/// GetOutChannel gives a value of the channel's type.
void
TestOutChannelType()
{
    Builder b;
    const uint32_t flag = b.Slot(Value::Bool(false));
    const uint32_t pulse = b.Slot(Value::Event(false));
    const uint32_t level = b.Slot(Value::Float(1.5f));
    const uint32_t src = b.Source(0);
    const uint32_t in = b.Channel(flag, Value::Bool(false));
    const uint32_t inPulse = b.Channel(pulse, Value::Event(false));
    const uint32_t outBool = b.OutChannel(flag, "flag");
    const uint32_t outEvent = b.OutChannel(flag, "flagEvent");
    b.p.channels[outEvent].type = ValueType::Event; // over the Bool slot
    b.p.channels[outEvent].defaultValue = Value::Event(false);
    const uint32_t outPulse = b.OutChannel(pulse, "pulse");
    const uint32_t outLevel = b.OutChannel(level, "level");
    auto brain = Make(b.Done(), nullptr);
    for (int t = 0; t < 4; ++t) {
        const bool on = t % 2 == 1;
        if (on) {
            CHECK(brain->PushInput(in, src, Value::Bool(true)));
            CHECK(brain->PushInput(inPulse, src, Value::Event(true)));
        }
        brain->Tick();
        Value v;
        CHECK(brain->GetOutChannel(outBool, &v) && v == Value::Bool(on));
        CHECK(brain->GetOutChannel(outEvent, &v) && v == Value::Event(on));
        CHECK(brain->GetOutChannel(outPulse, &v) && v == Value::Event(on));
        CHECK(brain->GetOutChannel(outLevel, &v) && v == Value::Float(1.5f));
        // The slot itself keeps its own type.
        CHECK(brain->GetSlot(flag) == Value::Bool(on));
    }
    Value v;
    CHECK(!brain->GetOutChannel(in, &v));
    CHECK(!brain->GetOutChannel(99, &v));
    CHECK(brain->GetOutChannel(outEvent, nullptr));
}

/// fresh.* on a slot nothing ever wrote is false whatever the limit, and
/// true on a channel slot, which every tick writes.
void
TestFreshNeverWritten()
{
    const float inf = std::numeric_limits<float>::infinity();
    Builder b;
    const uint32_t never = b.Slot(Value::Float(0));
    const uint32_t channelSlot = b.Slot(Value::Float(0));
    const uint32_t tapSlot = b.Slot(Value::Float(0));
    const uint32_t neverFresh = b.Slot(Value::Bool(true));
    const uint32_t neverFreshHuge = b.Slot(Value::Bool(true));
    const uint32_t neverFreshInf = b.Slot(Value::Bool(true));
    const uint32_t channelFresh = b.Slot(Value::Bool(false));
    const uint32_t tapFresh = b.Slot(Value::Bool(true));
    const uint32_t constFresh = b.Slot(Value::Bool(false));
    b.Channel(channelSlot, Value::Float(0)); // no source: never pushed
    const uint32_t tap = AddTap(b, tapSlot);
    b.Write(W(b.Op("fresh.float", {S(never), CF(1)})), neverFresh);
    b.Write(W(b.Op("fresh.float", {S(never), CF(3.0e38f)})), neverFreshHuge);
    b.Write(W(b.Op("fresh.float", {S(never), CF(inf)})), neverFreshInf);
    b.Write(W(b.Op("fresh.float", {S(channelSlot), CF(0)})), channelFresh);
    b.Write(W(b.Op("fresh.float", {S(tapSlot), CF(inf)})), tapFresh);
    b.Write(W(b.Op("fresh.float", {CF(0), CF(0)})), constFresh);
    auto brain = Make(b.Done(), nullptr);
    for (uint64_t t = 1; t <= 6; ++t) {
        if (t == 3)
            CHECK(brain->FeedTap(tap, Value::Float(1)));
        brain->Tick();
        CHECK(brain->GetSlot(neverFresh) == Value::Bool(false));
        CHECK(brain->GetSlot(neverFreshHuge) == Value::Bool(false));
        CHECK(brain->GetSlot(neverFreshInf) == Value::Bool(false));
        CHECK(brain->GetSlot(channelFresh) == Value::Bool(true));
        // Once written, an infinite limit keeps it fresh for good.
        CHECK(brain->GetSlot(tapFresh) == Value::Bool(t >= 3));
        CHECK(brain->GetSlot(constFresh) == Value::Bool(true));
    }
}

/// IntentSource brain:enabled at run time: SourceDef::enabled is where a
/// source starts, SetSourceEnabled moves it, and the next tick samples
/// with the new setting.
void
TestSourceEnabled()
{
    Builder m;
    const uint32_t count = m.Slot(Value::Float(100));
    m.OutChannel(count, "move");
    auto mind = Make(m.Done(), nullptr);

    Builder b;
    const uint32_t moveSlot = b.Slot(Value::Float(0));
    const uint32_t player = b.Source(1);
    const uint32_t ai = b.Source(5);
    const uint32_t spare = b.Source(9, Arbitration::Override, false); // authored off
    const uint32_t link = b.Source(7, Arbitration::Override, true, true);
    const uint32_t move = b.Channel(moveSlot, Value::Float(-1), "move");
    const auto program = b.Done();
    auto brain = Make(program, nullptr);
    auto value = [&] { return brain->GetSlot(moveSlot).f[0]; };

    CHECK(brain->GetSourceEnabled(player) && brain->GetSourceEnabled(ai));
    CHECK(!brain->GetSourceEnabled(spare));
    CHECK(!brain->GetSourceEnabled(99) && !brain->SetSourceEnabled(99, true));
    CHECK(!brain->PushInput(move, spare, Value::Float(9)));

    CHECK(brain->PushInput(move, player, Value::Float(1)));
    CHECK(brain->PushInput(move, ai, Value::Float(5)));
    brain->Tick();
    CHECK(value() == 5 && brain->GetSlotMeta(moveSlot).source == ai);

    // Off: its pushes are refused, and the player is the top source.
    CHECK(brain->SetSourceEnabled(ai, false));
    CHECK(!brain->GetSourceEnabled(ai));
    CHECK(!brain->PushInput(move, ai, Value::Float(5)));
    CHECK(brain->PushInput(move, player, Value::Float(1)));
    brain->Tick();
    CHECK(value() == 1 && brain->GetSlotMeta(moveSlot).source == player);
    brain->Tick();
    CHECK(value() == -1); // nobody pushed: the default

    // A push accepted while the source was on is dropped when the source
    // goes off before the tick, and does not come back with it.
    CHECK(brain->SetSourceEnabled(ai, true));
    CHECK(brain->PushInput(move, ai, Value::Float(5)));
    CHECK(brain->SetSourceEnabled(ai, false));
    CHECK(brain->SetSourceEnabled(ai, true));
    CHECK(brain->SetSourceEnabled(ai, true)); // setting what is set is fine
    brain->Tick();
    CHECK(value() == -1);

    // A source authored off can be switched on.
    CHECK(brain->SetSourceEnabled(spare, true));
    CHECK(brain->PushInput(move, spare, Value::Float(9)));
    CHECK(brain->PushInput(move, ai, Value::Float(5)));
    brain->Tick();
    CHECK(value() == 9 && brain->GetSlotMeta(moveSlot).source == spare);

    // An upstream link is read only while its source is on.
    std::string error;
    CHECK(brain->SetUpstream(link, mind.get(), &error));
    CHECK(brain->SetSourceEnabled(spare, false));
    brain->Tick();
    CHECK(value() == 100 && brain->GetSlotMeta(moveSlot).source == link);
    CHECK(brain->SetSourceEnabled(link, false));
    brain->Tick();
    CHECK(value() == -1);
    CHECK(brain->SetSourceEnabled(link, true));
    brain->Tick();
    CHECK(value() == 100);
    CHECK(brain->SetUpstream(link, nullptr, &error));

    // The setting is instance state: a snapshot carries it.
    CHECK(brain->SetSourceEnabled(ai, false));
    const std::vector<uint8_t> aiOff = Snap(*brain);
    CHECK(brain->SetSourceEnabled(ai, true));
    CHECK(Snap(*brain) != aiOff);
    CHECK(brain->Restore(aiOff.data(), aiOff.size()));
    CHECK(!brain->GetSourceEnabled(ai) && !brain->GetSourceEnabled(spare));
    CHECK(!brain->PushInput(move, ai, Value::Float(5)));
    // A fresh instance starts as authored again.
    CHECK(!Make(program, nullptr)->GetSourceEnabled(spare));

    // Recorded and replayed: a run that toggles sources replays exactly.
    auto recorded = Make(program, nullptr);
    recorded->SetRecording(true);
    std::vector<std::vector<uint8_t>> snaps;
    for (uint64_t t = 1; t <= 60; ++t) {
        Rng r(t);
        if (r.Chance(0.2f))
            recorded->SetSourceEnabled(ai, r.Chance(0.5f));
        if (r.Chance(0.2f))
            recorded->SetSourceEnabled(spare, r.Chance(0.5f));
        recorded->PushInput(move, player, Value::Float(float(t)));
        recorded->PushInput(move, ai, Value::Float(float(t) + 0.25f));
        if (r.Chance(0.3f))
            recorded->SetSourceEnabled(ai, r.Chance(0.5f));
        recorded->PushInput(move, spare, Value::Float(float(t) + 0.5f));
        recorded->Tick();
        snaps.push_back(Snap(*recorded));
    }
    size_t toggles = 0;
    for (const InputEvent &e : recorded->GetRecording()) {
        if (e.kind != InputEvent::Kind::SourceEnabled)
            continue;
        ++toggles;
        CHECK((e.index == ai || e.index == spare) && e.source <= 1);
        CHECK(e.tick >= 1 && e.tick <= 60);
    }
    CHECK(toggles > 5);
    auto replayed = Make(program, nullptr);
    for (uint64_t t = 1; t <= 60; ++t) {
        replayed->ReplayNextTick(recorded->GetRecording());
        replayed->Tick();
        if (Snap(*replayed) != snaps[t - 1]) {
            CHECK_MSG(false, "the replay diverges on tick %d", int(t));
            break;
        }
    }
}

} // namespace

int
main()
{
    TestOverrideAndDefault();
    TestMaxAndBlend();
    TestRangeAndEvents();
    TestTaps();
    TestSensors();
    TestUpstream();
    TestNoSources();
    TestMergeAcrossWriters();
    TestNonFinite();
    TestOutChannelType();
    TestFreshNeverWritten();
    TestSourceEnabled();
    return Finish("brainRuntimeInputs");
}
