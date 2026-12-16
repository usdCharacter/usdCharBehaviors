/// What a rollback leaves in the rig. Restore puts the brain's state back
/// but calls no host function, so the rig still holds what the abandoned
/// ticks wrote. These tests run a mispredicted future, restore, replay
/// the real inputs, and compare the rig's inputs (what a host that tracks
/// every Set and Reset ends up holding) with a run that never
/// mispredicted, tick by tick.

#include "testUtil.h"

#include "brainBinary/hostKinds.h"

#include <functional>

using namespace brainTest;

namespace {

using Feed = std::function<void(Brain &, uint64_t tick, bool mispredicted)>;

/// Runs \p program twice over ticks 1 .. last: straight, and with ticks
/// from + 1 .. from + wrong run on mispredicted inputs and then rolled
/// back to tick \p from. Checks that after every replayed tick the rig
/// holds exactly what the straight run's rig held, and that the brain's
/// own state agrees too. Returns the inputs the restore queued.
std::vector<uint32_t>
CheckRollback(const std::shared_ptr<const Program> &program, const Feed &feed,
              uint64_t from, uint64_t wrong, uint64_t last, const char *what)
{
    MockHost truthHost, rollHost;
    auto truth = Make(program, &truthHost);
    std::vector<std::string> rig(last + 1);
    std::vector<std::vector<uint8_t>> snaps(last + 1);
    snaps[0] = Snap(*truth);
    for (uint64_t t = 1; t <= last; ++t) {
        feed(*truth, t, false);
        truth->Tick();
        rig[t] = truthHost.Rig();
        snaps[t] = Snap(*truth);
    }

    auto roll = Make(program, &rollHost);
    for (uint64_t t = 1; t <= from; ++t) {
        feed(*roll, t, false);
        roll->Tick();
    }
    const std::vector<uint8_t> snap = Snap(*roll);
    CHECK_MSG(snap == snaps[from], "%s: the runs differ before the rollback", what);
    for (uint64_t t = from + 1; t <= from + wrong; ++t) {
        feed(*roll, t, true);
        roll->Tick();
    }
    const std::string abandoned = rollHost.Rig();
    rollHost.calls.clear();
    CHECK(roll->Restore(snap.data(), snap.size()));
    // Restore calls nothing: the rig is as the abandoned ticks left it.
    CHECK_MSG(rollHost.calls.empty() && rollHost.Rig() == abandoned,
              "%s: Restore touched the rig", what);
    const std::vector<uint32_t> pending = roll->GetPendingRigResets();
    for (uint64_t t = from + 1; t <= last; ++t) {
        feed(*roll, t, false);
        roll->Tick();
        CHECK_MSG(roll->GetPendingRigResets().empty(), "%s: tick %d left resets queued",
                  what, int(t));
        CHECK_MSG(rollHost.Rig() == rig[t],
                  "%s: tick %d: the rig holds '%s', the straight run's held '%s'",
                  what, int(t), rollHost.Rig().c_str(), rig[t].c_str());
        CHECK_MSG(Snap(*roll) == snaps[t], "%s: tick %d: the brain's state differs",
                  what, int(t));
        if (t == from + 1) {
            // No input is both set and reset, or touched twice, in a tick.
            std::map<uint32_t, int> touched;
            for (const MockHost::Call &c : rollHost.calls) {
                unsigned input = 0;
                if (std::sscanf(c.text.c_str(), "set %u", &input) == 1 ||
                    std::sscanf(c.text.c_str(), "reset %u", &input) == 1)
                    ++touched[input];
            }
            for (const auto &entry : touched)
                CHECK_MSG(entry.second == 1, "%s: input %d touched %d times", what,
                          int(entry.first), entry.second);
            for (uint32_t input : pending)
                CHECK_MSG(touched.count(input) == 1,
                          "%s: queued input %d was neither reset nor set", what,
                          int(input));
            // The commit follows the rig calls; only release reports and
            // events may come after it.
            if (!pending.empty()) {
                size_t last = rollHost.calls.size();
                while (last > 0 &&
                       (rollHost.calls[last - 1].text.compare(0, 9, "released ") == 0 ||
                        rollHost.calls[last - 1].text.compare(0, 6, "event ") == 0))
                    --last;
                CHECK(last > 0 && rollHost.calls[last - 1].text == "commit");
            }
        }
        rollHost.calls.clear();
    }
    return pending;
}

/// The reviewer's case: a binding active only in a state the mispredicted
/// input enters. The straight run never sets input 5; the rolled-back run
/// set it and must hand it back.
void
TestBindingSetByAbandonedTicks()
{
    Builder b;
    const uint32_t aim = b.Slot(Value::Bool(false));
    b.Source(0);
    b.Channel(aim, Value::Bool(false));
    const uint32_t notAim = b.Op("bool.not", {S(aim)});
    const uint32_t m = b.Machine();
    const uint32_t idle = b.State(m, "Idle"), aimState = b.State(m, "Aim");
    b.Transition(idle, aimState, S(aim));
    b.Transition(aimState, idle, W(notAim));
    const uint32_t out = b.Binding(CF(0.75f), 5, kHostKindDouble);
    b.OnEnter(aimState, out);
    const auto program = b.Done();
    const Feed feed = [](Brain &brain, uint64_t, bool mispredicted) {
        if (mispredicted)
            brain.PushInput(0, 0, Value::Bool(true));
    };
    const std::vector<uint32_t> pending =
        CheckRollback(program, feed, 10, 3, 20, "binding");
    CHECK(pending == std::vector<uint32_t>{5});

    // The same by hand, call by call.
    MockHost host;
    auto brain = Make(program, &host);
    for (int t = 1; t <= 10; ++t)
        brain->Tick();
    CHECK(host.Take().empty() && host.Rig().empty());
    const std::vector<uint8_t> snap = Snap(*brain);
    brain->PushInput(0, 0, Value::Bool(true));
    brain->Tick();
    CHECK(host.Take() == "set 5 d 0.75; commit");
    CHECK(brain->GetPendingRigResets().empty());
    CHECK(brain->Restore(snap.data(), snap.size()));
    CHECK(host.Take().empty());
    CHECK(brain->GetPendingRigResets() == std::vector<uint32_t>{5});
    Value v;
    CHECK(!brain->GetLastRigWrite(5, &v));
    // The queue is not instance state: the snapshot is the one taken.
    CHECK(Snap(*brain) == snap);
    brain->Tick();
    CHECK(host.Take() == "reset 5; commit");
    CHECK(host.Rig().empty() && brain->GetPendingRigResets().empty());
    brain->Tick();
    CHECK(host.Take().empty());

    // A tick that sets the queued input itself does not also reset it.
    brain->PushInput(0, 0, Value::Bool(true));
    brain->Tick();
    host.Take();
    CHECK(brain->Restore(snap.data(), snap.size()));
    CHECK(brain->GetPendingRigResets() == std::vector<uint32_t>{5});
    brain->PushInput(0, 0, Value::Bool(true));
    brain->Tick();
    CHECK(host.Take() == "set 5 d 0.75; commit");
    CHECK(brain->GetPendingRigResets().empty());

    // With no host the queue is kept and emptied all the same.
    auto quiet = Make(program, nullptr);
    const std::vector<uint8_t> start = Snap(*quiet);
    quiet->PushInput(0, 0, Value::Bool(true));
    quiet->Tick();
    CHECK(quiet->Restore(start.data(), start.size()));
    CHECK(quiet->GetPendingRigResets() == std::vector<uint32_t>{5});
    quiet->Tick();
    CHECK(quiet->GetPendingRigResets().empty());
}

/// Every way a rig input can be held: bindings held on exit, layer drives
/// in the middle of a fade, a drag being released, an input only a drag
/// targets, and a procedural root.
void
TestEveryTargetKind()
{
    Builder b;
    const uint32_t go = b.Slot(Value::Bool(false));
    const uint32_t level = b.Slot(Value::Float(0));
    b.Source(0);
    const uint32_t goCh = b.Channel(go, Value::Event(false));
    const uint32_t levelCh = b.Channel(level, Value::Float(0.25f));
    const uint32_t m = b.Machine();
    const uint32_t a = b.State(m, "A"), bs = b.State(m, "B"), c = b.State(m, "C");
    b.Transition(a, bs, S(go), 4, BlendCurve::Smoothstep);
    b.Transition(bs, c, S(go), 3, BlendCurve::Linear);
    b.Transition(c, a, S(go));
    const uint32_t held = b.Binding(S(level), 1, kHostKindDouble);
    b.p.outputs[held].holdOnExit = true;
    b.OnEnter(bs, held);
    const uint32_t plain = b.Binding(C(Value::Float3(1, 2, 3)), 2, kHostKindVec3d);
    b.OnUpdate(bs, plain);
    const uint32_t layer = b.Layer(0.8f, 6, 3, kHostKindFloat);
    b.OnEnter(c, layer);
    const uint32_t smooth = b.Binding(S(level), 4, kHostKindDouble);
    b.p.outputs[smooth].smoothing = 0.1f;
    b.OnUpdate(c, smooth);
    b.p.manipReleaseBlendTicks = 4;
    const auto program = b.Done();

    // The real inputs step the machine slowly; the mispredicted ones step
    // it on every tick and drag two inputs, one of them no output's.
    const Feed feed = [=](Brain &brain, uint64_t t, bool mispredicted) {
        brain.PushInput(levelCh, 0, Value::Float(float(t % 7) * 0.125f));
        if (mispredicted) {
            brain.PushInput(goCh, 0, Value::Event(true));
            if (t % 2 == 0)
                brain.PushDrag(4, Value::Float(9), true);
            else
                brain.PushDrag(4, Value(), false);
            brain.PushDrag(77, Value::Float3(float(t), 0, 0), true);
        } else {
            if (t % 9 == 0)
                brain.PushInput(goCh, 0, Value::Event(true));
            if (t == 30)
                brain.PushDrag(2, Value::Float3(5, 5, 5), true);
            if (t == 33)
                brain.PushDrag(2, Value(), false);
            if (t == 40)
                brain.PushDrag(88, Value::Float(1), true);
            if (t == 44)
                brain.PushDrag(88, Value(), false);
        }
    };
    // Roll back from every tick of a stretch that covers each state, the
    // cross-fades, the layer's fade in and out and both real drags, with
    // mispredictions of several lengths.
    size_t queued = 0;
    for (uint64_t from = 0; from <= 60; ++from)
        for (uint64_t wrong : {1, 2, 5, 9}) {
            const std::string what =
                "from " + std::to_string(from) + " wrong " + std::to_string(wrong);
            queued += CheckRollback(program, feed, from, wrong, from + 14, what.c_str())
                          .size();
        }
    CHECK(queued > 100); // the rollbacks really had inputs to undo
}

/// Two restores with no tick between them: the queue is the union, and
/// the one tick that follows settles the rig.
void
TestTwoRestoresBeforeATick()
{
    Builder b;
    const uint32_t x = b.Slot(Value::Bool(false)), y = b.Slot(Value::Bool(false));
    b.Source(0);
    const uint32_t xc = b.Channel(x, Value::Bool(false));
    const uint32_t yc = b.Channel(y, Value::Bool(false));
    // Input 6 follows x, input 9 follows y, input 3 is always written.
    const uint32_t mx = b.Machine();
    const uint32_t offX = b.State(mx, "offX"), onX = b.State(mx, "onX");
    b.Transition(offX, onX, S(x));
    b.Transition(onX, offX, W(b.Op("bool.not", {S(x)})));
    const uint32_t nest = b.Machine(offX);
    b.State(nest, "n");
    b.OnUpdate(onX, b.Binding(CF(1), 6, kHostKindDouble));
    OutputDef follow;
    follow.kind = OutputKind::LayerDrive;
    follow.source = W(b.Op("math.select", {S(y), CF(1), CF(0)}));
    follow.rigInput = 3;
    follow.hostKind = kHostKindDouble;
    b.Output(follow);
    const auto program = b.Done();
    (void)yc;

    MockHost host;
    auto brain = Make(program, &host);
    brain->Tick();
    const std::vector<uint8_t> clean = Snap(*brain); // 6 unset
    brain->PushInput(xc, 0, Value::Bool(true));
    brain->Tick();
    const std::vector<uint8_t> withSix = Snap(*brain); // 6 set
    brain->PushDrag(40, Value::Float(2), true);
    brain->PushInput(xc, 0, Value::Bool(true));
    brain->Tick(); // 6 and the drag-only 40 set
    CHECK(host.Rig() == "set 3 d 0; set 6 d 1; set 40 d 2");
    host.Take();

    CHECK(brain->Restore(withSix.data(), withSix.size()));
    CHECK(brain->GetPendingRigResets() == std::vector<uint32_t>{40});
    CHECK(brain->Restore(clean.data(), clean.size()));
    CHECK(brain->GetPendingRigResets() == (std::vector<uint32_t>{6, 40}));
    // Restoring forward again keeps both queued: the rig still holds 40,
    // and 6 is set by the tick, which then skips its reset.
    CHECK(brain->Restore(withSix.data(), withSix.size()));
    CHECK(brain->GetPendingRigResets() == (std::vector<uint32_t>{6, 40}));
    CHECK(brain->Restore(clean.data(), clean.size()));
    brain->Tick();
    // Ascending input order, the tick's own write of 3 in its place.
    CHECK(host.Take() == "set 3 d 0; reset 6; reset 40; commit");
    CHECK(host.Rig() == "set 3 d 0");
    CHECK(brain->GetPendingRigResets().empty());

    // A restore to the state the instance is in queues nothing.
    const std::vector<uint8_t> now = Snap(*brain);
    CHECK(brain->Restore(now.data(), now.size()));
    CHECK(brain->GetPendingRigResets().empty());
}

/// A snapshot taken between ticks holds what was pushed for the next
/// one: channel pushes, a drag sample, tap feeds, a source switched off.
/// Restored from a later state, the next tick consumes them again.
void
TestPendingInputsComeBack()
{
    MockHost host;
    host.answer = Sink::Answer;
    auto brain = Make(Sink::Build(), &host);
    auto run = [&](uint64_t from, uint64_t to) {
        for (uint64_t t = from; t <= to; ++t) {
            Sink::Feed(*brain, t);
            host.now = t;
            brain->Tick();
        }
    };
    run(1, 200);
    // Everything a host can queue, explicitly, on top of tick 201's script.
    Sink::Feed(*brain, 201);
    CHECK(brain->PushInput(Sink::kMove, 0, Value::Float2(0.5f, -0.5f)));
    CHECK(brain->PushInput(Sink::kJump, 0, Value::Event(true)));
    CHECK(brain->PushInput(Sink::kAim, 1, Value::Float(0.875f)));
    CHECK(brain->PushDrag(Sink::kFootInput, Value::Float3(3, 2, 1), true));
    CHECK(brain->PushDrag(Sink::kFreeInput, Value::Float(0.5f), true));
    CHECK(brain->FeedTap(Sink::kContact, Value::Bool(true)));
    CHECK(brain->FeedTap(Sink::kVspeed, Value::Float(-2)));
    CHECK(brain->SetSourceEnabled(2, false));
    const std::vector<uint8_t> pending = Snap(*brain);
    CHECK(pending != Snap(*Make(Sink::Build(), nullptr)));

    host.now = 201;
    host.calls.clear();
    brain->Tick();
    const std::vector<uint8_t> at201 = Snap(*brain);
    std::vector<std::string> calls201;
    for (const MockHost::Call &c : host.calls)
        calls201.push_back(c.text);
    const Value move201 = brain->GetSlot(0), aim201 = brain->GetSlot(2);
    CHECK(move201 == Value::Float2(0.5f, -0.5f)); // source 0 wins the channel
    // The pushes were consumed: one more snapshot round trip changes nothing.
    CHECK(at201 != pending);
    CHECK(brain->SetSourceEnabled(2, true));
    run(202, 320);
    const std::vector<uint8_t> at320 = Snap(*brain);

    // From the later state back to the snapshot with inputs pending.
    CHECK(brain->Restore(pending.data(), pending.size()));
    CHECK(brain->GetTick() == 200);
    CHECK(Snap(*brain) == pending);
    CHECK(!brain->GetSourceEnabled(2));
    CHECK(!brain->PushInput(Sink::kAim, 2, Value::Float(0.1f))); // still off
    host.now = 201;
    brain->Tick(); // nothing pushed again: the snapshot had it all
    CHECK(Snap(*brain) == at201);
    CHECK(brain->GetSlot(0) == move201 && brain->GetSlot(2) == aim201);
    // Both drags are held, with whatever the script already held.
    uint32_t heldInputs[8];
    const size_t heldCount = brain->GetHeldRigInputs(heldInputs, 8);
    CHECK(heldCount >= 2 && heldCount <= 3);
    bool foot = false, free = false;
    for (size_t k = 0; k < heldCount && k < 8; ++k) {
        foot |= heldInputs[k] == Sink::kFootInput;
        free |= heldInputs[k] == Sink::kFreeInput;
        CHECK(k == 0 || heldInputs[k - 1] < heldInputs[k]);
    }
    CHECK(foot && free);
    CHECK(brain->SetSourceEnabled(2, true));
    run(202, 320);
    CHECK(Snap(*brain) == at320);

    // A second instance that never saw those pushes gets them from the
    // bytes alone.
    MockHost other;
    other.answer = Sink::Answer;
    auto fresh = Make(Sink::Build(), &other);
    CHECK(fresh->Restore(pending.data(), pending.size()));
    other.now = 201;
    fresh->Tick();
    CHECK(Snap(*fresh) == at201);
    std::vector<std::string> freshCalls;
    for (const MockHost::Call &c : other.calls)
        freshCalls.push_back(c.text);
    CHECK(freshCalls == calls201);
}

/// GetSnapshotMaxSize is the size of a snapshot whose variable parts are
/// all at their largest: every transition a tick can take fired, a push
/// pending from every source on every In channel, and the drag-only
/// inputs dragged.
void
TestSnapshotMaxSize()
{
    Builder b;
    const uint32_t x = b.Slot(Value::Float(0)), y = b.Slot(Value::Float2(0, 0));
    const uint32_t out = b.Slot(Value::Float(0));
    b.Source(0);
    b.Source(1);
    b.Source(2);
    b.Channel(x, Value::Float(0));
    b.Channel(y, Value::Float2(0, 0));
    b.OutChannel(out, "Out");
    const uint32_t m = b.Machine(kNone, 2);
    const uint32_t s0 = b.State(m, "A"), s1 = b.State(m, "B"), s2 = b.State(m, "C");
    b.Transition(s0, s1);
    b.Transition(s1, s2);
    b.Transition(s2, s0);
    b.Binding(S(x), 5, kHostKindDouble);
    const auto program = b.Done();
    auto brain = Make(program, nullptr);
    CHECK(brain->GetSeed() == program->seed);
    std::string why;
    CHECK(Brain::Create(program, nullptr, 0x1234, &why)->GetSeed() == 0x1234);
    const size_t fresh = Snap(*brain).size();
    CHECK(fresh < brain->GetSnapshotMaxSize(0));
    CHECK(brain->GetSnapshotMaxSize(3) - brain->GetSnapshotMaxSize(0) == 3 * 79);
    brain->Tick(); // two always-true transitions fire, the machine's cap
    CHECK(brain->GetFiredTransitions().size() == 2);
    for (uint32_t source = 0; source < 3; ++source) {
        CHECK(brain->PushInput(0, source, Value::Float(1)));
        CHECK(brain->PushInput(1, source, Value::Float2(1, 2)));
    }
    for (uint32_t input = 100; input < 104; ++input)
        CHECK(brain->PushDrag(input, Value::Float(0.5f), true));
    CHECK(Snap(*brain).size() == brain->GetSnapshotMaxSize(4));
    CHECK(Snap(*brain).size() < brain->GetSnapshotMaxSize(5));
    // Saturates rather than wrapping.
    CHECK(brain->GetSnapshotMaxSize(~size_t(0)) == ~size_t(0));
}

} // namespace

int
main()
{
    TestSnapshotMaxSize();
    TestBindingSetByAbandonedTicks();
    TestEveryTargetKind();
    TestTwoRestoresBeforeATick();
    TestPendingInputsComeBack();
    return Finish("brainRuntimeRollback");
}
