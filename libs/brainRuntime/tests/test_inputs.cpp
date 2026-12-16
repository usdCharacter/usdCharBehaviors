/// Step 1 and 2 of the tick: channel arbitration, taps, sensors and the
/// upstream mind -> body link.

#include "testUtil.h"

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

    // Never written: the age is the tick number, the confidence is 1.
    const bool freshBefore[4] = {true, true, false, false};
    for (int t = 0; t < 4; ++t) {
        brain->Tick();
        CHECK_MSG(brain->GetSlot(isFresh).AsBool() == freshBefore[t], "tick %d", t + 1);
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
    return Finish("brainRuntimeInputs");
}
