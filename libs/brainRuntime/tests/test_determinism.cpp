/// The determinism contract: identical runs are byte-identical, a restored
/// snapshot continues exactly as the original did (rollback), a recording
/// replays to the same state, and Restore refuses foreign or damaged bytes.

#include "testUtil.h"

#include <algorithm>

using namespace brainTest;

namespace {

std::vector<std::string>
Texts(const MockHost &host)
{
    std::vector<std::string> out;
    for (const MockHost::Call &c : host.calls)
        out.push_back(c.text);
    return out;
}

void
TestTwoInstances()
{
    MockHost hostA, hostB;
    hostA.answer = hostB.answer = Sink::Answer;
    auto a = Make(Sink::Build(), &hostA);
    auto b = Make(Sink::Build(), &hostB);
    CHECK(Snap(*a) == Snap(*b));
    size_t transitions = 0;
    for (uint64_t t = 1; t <= 2000; ++t) {
        Sink::Feed(*a, t);
        Sink::Feed(*b, t);
        hostA.now = hostB.now = t;
        a->Tick();
        b->Tick();
        transitions += a->GetFiredTransitions().size();
        if (Snap(*a) != Snap(*b)) {
            CHECK_MSG(false, "snapshots differ at tick %d", int(t));
            return;
        }
    }
    CHECK(Texts(hostA) == Texts(hostB));
    // The script really exercised the program.
    CHECK(transitions > 50);
    bool sawEvent = false, sawReset = false, sawCapsule = false, sawQuery = false;
    for (const MockHost::Call &c : hostA.calls) {
        sawEvent |= c.text.rfind("event", 0) == 0;
        sawReset |= c.text.rfind("reset", 0) == 0;
        sawCapsule |= c.text.rfind("capsule", 0) == 0;
        sawQuery |= c.text.rfind("query", 0) == 0;
    }
    CHECK(sawEvent && sawReset && sawCapsule && sawQuery);
}

void
TestRollback()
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
    run(1, 500);
    // Inputs already pushed for tick 501 are part of the state.
    Sink::Feed(*brain, 501);
    const std::vector<uint8_t> at500 = Snap(*brain);
    const std::string rigAt500 = host.Rig();
    host.calls.clear();
    host.now = 501;
    brain->Tick();
    const std::vector<std::string> first = Texts(host);
    const std::string rigAt501 = host.Rig();
    host.calls.clear();
    run(502, 1000);
    const std::vector<uint8_t> at1000 = Snap(*brain);
    const std::vector<std::string> log = Texts(host);
    const std::string rigAt1000 = host.Rig();
    CHECK(at500 != at1000);
    CHECK(rigAt500 != rigAt1000); // the rollback has rig inputs to undo

    host.calls.clear();
    CHECK(brain->Restore(at500.data(), at500.size()));
    CHECK(brain->GetTick() == 500);
    CHECK(Snap(*brain) == at500);
    // Restore calls nothing: the rig is still as tick 1000 left it, and
    // the inputs to hand back are queued.
    CHECK(host.calls.empty() && host.Rig() == rigAt1000);
    const std::vector<uint32_t> pending = brain->GetPendingRigResets();
    host.calls.clear();
    host.now = 501;
    brain->Tick(); // tick 501's inputs came back with the snapshot
    CHECK(brain->GetPendingRigResets().empty());
    // The first tick's calls are tick 501's plus one reset per queued
    // input (and the commit they need); the rig ends up as tick 501
    // left it the first time.
    std::vector<std::string> again = Texts(host), firstNoCommit = first;
    for (uint32_t input : pending) {
        const std::string reset = "reset " + std::to_string(input);
        CHECK(std::count(again.begin(), again.end(), reset) == 1);
        CHECK(std::count(first.begin(), first.end(), reset) == 0);
        again.erase(std::remove(again.begin(), again.end(), reset), again.end());
    }
    const std::string commit = "commit";
    again.erase(std::remove(again.begin(), again.end(), commit), again.end());
    firstNoCommit.erase(
        std::remove(firstNoCommit.begin(), firstNoCommit.end(), commit),
        firstNoCommit.end());
    CHECK(again == firstNoCommit);
    CHECK(host.Rig() == rigAt501);
    host.calls.clear();
    run(502, 1000);
    CHECK(Snap(*brain) == at1000);
    CHECK(Texts(host) == log);
    CHECK(host.Rig() == rigAt1000);

    // A second instance takes the snapshot too and lands on the same bytes.
    MockHost other;
    other.answer = Sink::Answer;
    auto fresh = Make(Sink::Build(), &other);
    CHECK(fresh->Restore(at500.data(), at500.size()));
    CHECK(fresh->GetPendingRigResets().empty()); // it had written nothing
    other.now = 501;
    fresh->Tick();
    CHECK(Texts(other) == first);
    other.calls.clear();
    for (uint64_t t = 502; t <= 1000; ++t) {
        Sink::Feed(*fresh, t);
        other.now = t;
        fresh->Tick();
    }
    CHECK(Snap(*fresh) == at1000);
    CHECK(Texts(other) == log);
}

void
TestRecordReplay()
{
    MockHost host;
    host.answer = Sink::Answer;
    auto a = Make(Sink::Build(), &host);
    a->SetRecording(true);
    std::vector<std::vector<uint8_t>> snaps;
    for (uint64_t t = 1; t <= 600; ++t) {
        Sink::Feed(*a, t);
        host.now = t;
        a->Tick();
        snaps.push_back(Snap(*a));
    }
    const std::vector<InputEvent> &events = a->GetRecording();
    bool kinds[4] = {false, false, false, false};
    for (const InputEvent &e : events) {
        kinds[int(e.kind)] = true;
        CHECK(e.tick >= 1 && e.tick <= 600);
    }
    CHECK(kinds[0] && kinds[1] && kinds[2] && kinds[3]);

    // B sees only the recording: no script, and no host to answer sensors.
    auto b = Make(Sink::Build(), nullptr);
    for (uint64_t t = 1; t <= 600; ++t) {
        b->ReplayNextTick(events);
        b->Tick();
        if (Snap(*b) != snaps[t - 1]) {
            CHECK_MSG(false, "replay differs at tick %d", int(t));
            return;
        }
    }

    // With a host, a replayed answer is used and the host is not asked.
    MockHost quiet;
    auto c = Make(Sink::Build(), &quiet);
    size_t answered = 0;
    for (const InputEvent &e : events)
        answered += e.kind == InputEvent::Kind::SensorAnswer;
    for (uint64_t t = 1; t <= 600; ++t) {
        c->ReplayNextTick(events);
        quiet.now = t;
        c->Tick();
    }
    size_t queries = 0;
    for (const MockHost::Call &call : quiet.calls)
        queries += call.text.rfind("query", 0) == 0;
    CHECK(Snap(*c) == snaps.back());
    CHECK(answered == 60 && queries == 120 - answered);

    a->SetRecording(false);
    a->ClearRecording();
    Sink::Feed(*a, 601);
    a->Tick();
    CHECK(a->GetRecording().empty());
}

void
TestRestoreRefusals()
{
    auto brain = Make(Sink::Build(), nullptr);
    for (uint64_t t = 1; t <= 50; ++t) {
        Sink::Feed(*brain, t);
        brain->Tick();
    }
    const std::vector<uint8_t> good = Snap(*brain);
    for (uint64_t t = 51; t <= 60; ++t) {
        Sink::Feed(*brain, t);
        brain->Tick();
    }
    const std::vector<uint8_t> now = Snap(*brain);

    // Snapshot writes only into a buffer that is large enough.
    std::vector<uint8_t> small(now.size() - 1, 0xab);
    CHECK(brain->Snapshot(small.data(), small.size()) == now.size());
    for (uint8_t byte : small)
        if (byte != 0xab) {
            CHECK_MSG(false, "Snapshot wrote into a short buffer");
            break;
        }

    auto refuses = [&](const std::vector<uint8_t> &bytes, const char *what) {
        CHECK_MSG(!brain->Restore(bytes.data(), bytes.size()), "%s", what);
        CHECK_MSG(Snap(*brain) == now, "%s changed the state", what);
        CHECK(brain->GetTick() == 60);
    };
    CHECK(!brain->Restore(nullptr, 0));
    refuses({}, "empty");
    refuses(std::vector<uint8_t>(good.begin(), good.begin() + 10), "10 bytes");
    refuses(std::vector<uint8_t>(good.begin(), good.end() - 1), "one byte short");
    refuses(std::vector<uint8_t>(good.begin(), good.begin() + good.size() / 2), "half");
    {
        std::vector<uint8_t> longer = good;
        longer.push_back(0);
        refuses(longer, "one byte long");
    }
    // Any single damaged byte is caught, wherever it is.
    for (size_t at = 0; at < good.size(); at += 7) {
        std::vector<uint8_t> bad = good;
        bad[at] ^= 0x40;
        if (brain->Restore(bad.data(), bad.size()) || Snap(*brain) != now) {
            CHECK_MSG(false, "a damaged byte at %d was accepted", int(at));
            break;
        }
    }
    {
        // Another seed is another instance shape.
        auto other = Make(Sink::Build(8), nullptr);
        other->Tick();
        refuses(Snap(*other), "another seed");
        std::string error;
        auto reseeded = Brain::Create(Sink::Build(), nullptr, uint64_t(99), &error);
        CHECK(reseeded != nullptr);
        if (reseeded)
            refuses(Snap(*reseeded), "another instance seed");
    }
    {
        // Another program.
        Builder b;
        b.Slot(Value::Float(0));
        auto other = Make(b.Done(), nullptr);
        other->Tick();
        refuses(Snap(*other), "another program");
        const std::vector<uint8_t> before = Snap(*other);
        CHECK(!other->Restore(good.data(), good.size()));
        CHECK(Snap(*other) == before);
    }
    {
        // Another program whose tables have the very same shape: one
        // constant, one label or one stored-only field apart.
        const auto differs = [&](const char *what, void (*edit)(Program &)) {
            Program changed = *Sink::Build();
            edit(changed);
            std::string error;
            auto other = Brain::Create(std::make_shared<const Program>(changed),
                                       nullptr, &error);
            CHECK_MSG(other != nullptr, "%s: %s", what, error.c_str());
            if (!other)
                return;
            for (uint64_t t = 1; t <= 50; ++t) {
                Sink::Feed(*other, t);
                other->Tick();
            }
            const std::vector<uint8_t> theirs = Snap(*other);
            refuses(theirs, what);
            CHECK_MSG(!other->Restore(good.data(), good.size()), "%s", what);
            CHECK_MSG(Snap(*other) == theirs, "%s changed the state", what);
        };
        differs("another slot label",
                [](Program &p) { p.slots[0].label += "'"; });
        differs("another initial value", [](Program &p) {
            for (SlotDef &s : p.slots)
                if (s.type == ValueType::Float) {
                    s.initial.f[0] += 1;
                    return;
                }
        });
        differs("another turn rate", [](Program &p) {
            for (OutputDef &o : p.outputs)
                o.turnRate += 1;
        });
        differs("another tap confidence", [](Program &p) {
            for (TapDef &t : p.taps)
                t.confidence = 0.125f;
        });
        // The same program built again restores.
        auto twin = Make(Sink::Build(), nullptr);
        CHECK(twin->Restore(good.data(), good.size()));
        CHECK(Snap(*twin) == good);
    }
    // And the good bytes still restore.
    CHECK(brain->Restore(good.data(), good.size()));
    CHECK(brain->GetTick() == 50);
    CHECK(Snap(*brain) == good);
}

/// Bytes that are damaged but carry a matching trailing hash get past the
/// integrity check, so the field checks must keep them from doing harm:
/// whatever Restore accepts has to tick without touching memory it does
/// not own (the sanitizer build is what looks).
void
TestForgedSnapshots()
{
    auto brain = Make(Sink::Build(), nullptr);
    for (uint64_t t = 1; t <= 120; ++t) {
        Sink::Feed(*brain, t);
        brain->Tick();
    }
    const std::vector<uint8_t> good = Snap(*brain);
    Rng r(4242);
    int accepted = 0;
    for (int round = 0; round < 3000; ++round) {
        std::vector<uint8_t> bad = good;
        const int edits = 1 + int(r.Next() % 3);
        for (int k = 0; k < edits; ++k)
            bad[16 + r.Next() % (bad.size() - 24)] = uint8_t(r.Next());
        uint64_t hash = 0xcbf29ce484222325ull;
        for (size_t k = 0; k + 8 < bad.size(); ++k)
            hash = (hash ^ bad[k]) * 0x100000001b3ull;
        for (int k = 0; k < 8; ++k)
            bad[bad.size() - 8 + k] = uint8_t(hash >> (8 * k));
        if (!brain->Restore(bad.data(), bad.size())) {
            continue;
        }
        ++accepted;
        const uint64_t base = brain->GetTick();
        for (uint64_t t = 1; t <= 40; ++t) {
            Sink::Feed(*brain, base + t);
            brain->Tick();
        }
        Snap(*brain);
    }
    CHECK(accepted > 100); // plain value bytes are accepted as they are
    CHECK(brain->Restore(good.data(), good.size()));
    CHECK(Snap(*brain) == good);
}

} // namespace

int
main()
{
    TestTwoInstances();
    TestRollback();
    TestRecordReplay();
    TestRestoreRefusals();
    TestForgedSnapshots();
    return Finish("brainRuntimeDeterminism");
}
