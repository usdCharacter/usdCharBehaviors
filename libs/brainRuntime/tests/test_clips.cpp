/// Blended animation and release reporting: clip time and its loop
/// modes, sync groups and their leader, the clip weight and parameter
/// inputs, inertialize pulses, Host::OnDragReleased and the
/// pause-while-held option, with snapshot, restore and replay over all of
/// it. Expected values are literals or come from plain integer code
/// written here, never from the runtime.

#include "testUtil.h"

#include "brainBinary/hostKinds.h"

#include <cinttypes>
#include <cstring>
#include <limits>

using namespace brain;
using namespace brainTest;

namespace {

const double kRate = 60;
const uint64_t kUnit = kClipUnitsPerTick; // clip units per tick, 2^32
const double kUnitsPerSecond = 4294967296.0 * kRate;

// Rig inputs the test programs use.
enum : uint32_t {
    kLayerA = 1,
    kTimeA = 2,
    kWeightA = 3,
    kLayerB = 4,
    kTimeB = 5,
    kWeightB = 6,
    kParamX = 7,
    kParamY = 8,
    kTrigger = 10,
    kDuration = 11,
    kTrigger2 = 12,
    kDuration2 = 13,
    kControl = 20,
};

/// What the rig holds, with the exact doubles and ints it was sent.
class RigHost : public Host {
public:
    struct Held {
        uint8_t kind = 0;
        double number = 0; // double, float (widened) or int
    };
    std::map<uint32_t, Held> rig;
    std::vector<std::string> log; // this tick's calls
    std::vector<std::string> all; // every call, with "tick" lines

    void Note(const std::string &line)
    {
        log.push_back(line);
        all.push_back(line);
    }
    bool SetRigInput(uint32_t input, uint8_t hostKind, const void *data) override
    {
        Held h;
        h.kind = hostKind;
        uint64_t bits = 0;
        switch (hostKind) {
        case kHostKindDouble:
            h.number = *static_cast<const double *>(data);
            std::memcpy(&bits, data, 8);
            break;
        case kHostKindFloat:
            h.number = double(*static_cast<const float *>(data));
            std::memcpy(&bits, data, 4);
            break;
        case kHostKindInt:
            h.number = *static_cast<const int32_t *>(data);
            std::memcpy(&bits, data, 4);
            break;
        default:
            break;
        }
        rig[input] = h;
        char text[96];
        std::snprintf(text, sizeof(text), "set %u k%u %016" PRIx64, input,
                      unsigned(hostKind), bits);
        Note(text);
        return true;
    }
    bool ResetRigInput(uint32_t input) override
    {
        rig.erase(input);
        Note("reset " + std::to_string(input));
        return true;
    }
    void CommitRigInputs() override { Note("commit"); }
    bool QuerySensor(uint32_t, Value *, float *) override { return false; }
    void EmitEvent(uint32_t output, EventPhase, const Value *, size_t) override
    {
        Note("event " + std::to_string(output));
    }
    void MoveCapsule(const float[3], float) override {}
    void OnDragReleased(uint32_t rigInput, const Value &value,
                        ManipCommit commit) override
    {
        char text[96];
        uint32_t bits;
        std::memcpy(&bits, &value.f[0], 4);
        std::snprintf(text, sizeof(text), "released %u t%u %08x %d commit %u",
                      rigInput, unsigned(uint8_t(value.type)), bits, value.i,
                      unsigned(uint8_t(commit)));
        Note(text);
    }

    bool Has(uint32_t input) const { return rig.count(input) != 0; }
    double Get(uint32_t input) const
    {
        auto it = rig.find(input);
        return it == rig.end() ? -12345.0 : it->second.number;
    }
};

void
Step(Brain &brain, RigHost &host)
{
    host.log.clear();
    host.all.push_back("tick " + std::to_string(brain.GetTick() + 1));
    brain.Tick();
}

bool
Logged(const RigHost &host, const std::string &line)
{
    for (const std::string &l : host.log)
        if (l == line)
            return true;
    return false;
}

/// A clip drive on (kTimeA, kWeightA), always on unless a state names it.
OutputDef
ClipDrive(double length, LoopMode loop, uint32_t timeInput = kTimeA,
          uint32_t weightInput = kWeightA)
{
    OutputDef o;
    o.kind = OutputKind::LayerDrive;
    o.clipTimeInput = timeInput;
    o.clipTimeHostKind = kHostKindDouble;
    o.clipWeightInput = weightInput;
    o.clipWeightHostKind = kHostKindFloat;
    o.clipLength = length;
    o.loop = loop;
    return o;
}

/// k ticks of rate 1 as seconds, the way a host input receives them.
double
Ticks(int64_t k)
{
    return double(k) / kRate;
}

void
TestLoopModes()
{
    // Loop: 1 s at 60 Hz. Tick 1 writes 0, tick 1 + k writes k / 60, and
    // the 61st tick is back at 0.
    {
        Builder b;
        b.p.tickRate = kRate;
        const uint32_t clip = b.Output(ClipDrive(1.0, LoopMode::Loop));
        RigHost host;
        auto brain = Make(b.Done(), &host);
        double seconds = -1;
        CHECK(!brain->GetClipTime(clip, &seconds)); // not playing yet
        for (int tick = 1; tick <= 200; ++tick) {
            Step(*brain, host);
            const double want = Ticks((tick - 1) % 60);
            CHECK_MSG(host.Get(kTimeA) == want, "tick %d: %.17g", tick,
                      host.Get(kTimeA));
            CHECK(brain->GetClipTime(clip, &seconds) && seconds == want);
            CHECK(host.Get(kWeightA) == 1.0); // the influence, no fade
        }
        CHECK(host.Get(kTimeA) == 19.0 / 60.0); // tick 200: (200 - 1) % 60
        CHECK(!brain->GetClipTime(clip + 1, &seconds));
    }
    // Once: 0.25 s (15 ticks) at rate 2 stops at its length on the 9th
    // tick and stays there.
    {
        Builder b;
        b.p.tickRate = kRate;
        OutputDef o = ClipDrive(0.25, LoopMode::Once);
        o.rateValue = 2;
        b.Output(o);
        RigHost host;
        auto brain = Make(b.Done(), &host);
        const double want[] = {0,         2 / 60.0,  4 / 60.0,  6 / 60.0, 8 / 60.0,
                               10 / 60.0, 12 / 60.0, 14 / 60.0, 0.25,     0.25,
                               0.25};
        for (double w : want) {
            Step(*brain, host);
            CHECK(host.Get(kTimeA) == w);
        }
        for (int k = 0; k < 500; ++k)
            Step(*brain, host);
        CHECK(host.Get(kTimeA) == 0.25);
    }
    // PingPong: 0.1 s (6 ticks) goes 0 .. 6 and back, a cycle of 12.
    {
        Builder b;
        b.p.tickRate = kRate;
        b.Output(ClipDrive(0.1, LoopMode::PingPong));
        RigHost host;
        auto brain = Make(b.Done(), &host);
        const int want[] = {0, 1, 2, 3, 4, 5, 6, 5, 4, 3, 2, 1, 0, 1, 2, 3,
                            4, 5, 6, 5, 4, 3, 2, 1, 0, 1};
        for (int w : want) {
            Step(*brain, host);
            CHECK_MSG(host.Get(kTimeA) == Ticks(w), "want %d", w);
        }
    }
    // A float time input gets the float nearest the brain's double.
    {
        Builder b;
        b.p.tickRate = kRate;
        OutputDef o = ClipDrive(1.0, LoopMode::Loop);
        o.clipTimeHostKind = kHostKindFloat;
        const uint32_t clip = b.Output(o);
        RigHost host;
        auto brain = Make(b.Done(), &host);
        for (int tick = 1; tick <= 8; ++tick)
            Step(*brain, host);
        CHECK(host.rig[kTimeA].kind == kHostKindFloat);
        CHECK(host.Get(kTimeA) == double(float(7.0 / 60.0)));
        double seconds = 0;
        CHECK(brain->GetClipTime(clip, &seconds) && seconds == 7.0 / 60.0);
        Value last;
        CHECK(brain->GetLastRigWrite(kTimeA, &last) &&
              last == Value::Float(float(7.0 / 60.0)));
    }
}

/// The rate from a slot: fractions, reverse play, the clamp, and a NaN.
void
TestRate()
{
    Builder b;
    b.p.tickRate = kRate;
    const uint32_t rateSlot = b.Slot(Value::Float(0));
    const uint32_t source = b.Source(0);
    const uint32_t channel = b.Channel(rateSlot, Value::Float(1));
    // A second clip whose rate is 0 / 0 when its channel is 0.
    const uint32_t zero = b.Slot(Value::Float(0));
    const uint32_t zeroChannel = b.Channel(zero, Value::Float(0));
    const uint32_t nan = b.Op("math.div", {S(zero), S(zero)});
    OutputDef o = ClipDrive(1.0, LoopMode::Loop);
    o.rate = S(rateSlot);
    const uint32_t clip = b.Output(o);
    OutputDef n = ClipDrive(1.0, LoopMode::Loop, kTimeB, kWeightB);
    n.rate = W(nan);
    const uint32_t nanClip = b.Output(n);
    RigHost host;
    auto brain = Make(b.Done(), &host);

    // The oracle: positions in clip units, by integers.
    const int64_t length = 60 * int64_t(kUnit);
    const int64_t one = int64_t(1) << 32;
    int64_t pos = 0;
    // 0.37f is 12415140 / 2^25, so times 2^32 it is the integer
    // 12415140 * 128; a rate under 2^-32 truncates to nothing.
    const struct {
        float rate;
        int ticks;
        int64_t advance; // clip units per tick, truncated toward zero
    } script[] = {
        {1.0f, 5, one},          {0.5f, 7, one / 2},
        {-1.0f, 20, -one},       {0.37f, 50, int64_t(12415140) * 128},
        {-0.37f, 30, -int64_t(12415140) * 128},
        {5000.0f, 3, 1024 * one}, {-5000.0f, 2, -1024 * one},
        {0.0f, 4, 0},            {1.0f / 4294967296.0f, 3, 1},
        {0.9f / 4294967296.0f, 3, 0},
    };
    Step(*brain, host); // the clip starts: position 0
    CHECK(host.Get(kTimeA) == 0);
    for (const auto &s : script) {
        // The literal is right: the rate, clamped to 1024 either way.
        const float clamped =
            s.rate > 1024 ? 1024.0f : s.rate < -1024 ? -1024.0f : s.rate;
        CHECK(int64_t(clamped * 4294967296.0f) == s.advance);
        for (int k = 0; k < s.ticks; ++k) {
            CHECK(brain->PushInput(channel, source, Value::Float(s.rate)));
            Step(*brain, host);
            pos = ((pos + s.advance) % length + length) % length;
            const double want = double(pos) / kUnitsPerSecond;
            CHECK_MSG(host.Get(kTimeA) == want, "rate %g: %.17g, want %.17g",
                      double(s.rate), host.Get(kTimeA), want);
        }
    }
    double seconds = -1;
    CHECK(brain->GetClipTime(clip, &seconds));
    // The NaN-rate clip plays and never moves.
    CHECK(brain->GetClipTime(nanClip, &seconds) && seconds == 0);
    CHECK(host.Get(kTimeB) == 0);
    // With its channel at 1 the rate is 1 / 1 and it moves.
    CHECK(brain->PushInput(zeroChannel, source, Value::Float(1)));
    Step(*brain, host);
    CHECK(host.Get(kTimeB) == Ticks(1));
}

/// A million ticks at an awkward rate land exactly where integers say.
void
TestNoDrift()
{
    Builder b;
    b.p.tickRate = kRate;
    OutputDef o = ClipDrive(0.7, LoopMode::Loop);
    o.rateValue = 0.37f;
    const uint32_t clip = b.Output(o);
    auto brain = Make(b.Done(), nullptr);
    // 0.7 s is 42 ticks of 2^32 units (the product 0.7 * 60 * 2^32 rounds
    // to it); 0.37f is 12415140 / 2^25.
    const uint64_t length = uint64_t(42) << 32;
    const uint64_t advance = uint64_t(12415140) * 128;
    brain->Tick();
    for (uint64_t k = 1; k <= 1000000; ++k) {
        brain->Tick();
        if (k % 99991 != 0 && k != 1000000)
            continue;
        const uint64_t pos = (k * advance) % length;
        double seconds = -1;
        CHECK(brain->GetClipTime(clip, &seconds));
        CHECK_MSG(seconds == double(pos) / kUnitsPerSecond,
                  "after %" PRIu64 " ticks: %.17g", k, seconds);
    }
}

/// Starting, fading out, stopping and starting again.
void
TestStartStop()
{
    Builder b;
    b.p.tickRate = kRate;
    const uint32_t on = b.Slot(Value::Bool(false));
    const uint32_t source = b.Source(0);
    const uint32_t channel = b.Channel(on, Value::Bool(false));
    const uint32_t notOn = b.Op("bool.not", {S(on)});
    const uint32_t m = b.Machine();
    const uint32_t idle = b.State(m, "Idle"), play = b.State(m, "Play");
    b.Transition(idle, play, S(on));
    b.Transition(play, idle, W(notOn));
    OutputDef o = ClipDrive(1.0, LoopMode::Loop);
    o.rigInput = kLayerA;
    o.hostKind = kHostKindDouble;
    o.fadeTicks = 4;
    o.value = 0.8f;
    const uint32_t clip = b.Output(o);
    b.OnEnter(play, clip);
    RigHost host;
    auto brain = Make(b.Done(), &host);
    const auto tick = [&](bool want) {
        CHECK(brain->PushInput(channel, source, Value::Bool(want)));
        Step(*brain, host);
    };

    tick(false);
    CHECK(host.rig.empty() && host.log.empty());
    // Enters Play: time 0, the layer and the clip weight both get the
    // fading influence, 0.8 * 1/4.
    tick(true);
    CHECK(host.Get(kTimeA) == 0);
    CHECK(host.Get(kLayerA) == double(0.8f * 0.25f));
    CHECK(host.Get(kWeightA) == double(0.8f * 0.25f));
    tick(true);
    tick(true);
    tick(true);
    CHECK(host.Get(kTimeA) == Ticks(3) && host.Get(kWeightA) == double(0.8f));
    // Leaves: the clip keeps playing while its drive fades out (steps 3,
    // 2, 1), and the tick the fade ends resets all three inputs.
    tick(false);
    CHECK(host.Get(kTimeA) == Ticks(4));
    CHECK(host.Get(kWeightA) == double(0.8f * 0.75f));
    tick(false);
    tick(false);
    CHECK(host.Get(kTimeA) == Ticks(6));
    CHECK(host.Get(kWeightA) == double(0.8f * 0.25f));
    tick(false);
    CHECK(host.rig.empty());
    CHECK(Logged(host, "reset 1") && Logged(host, "reset 2") &&
          Logged(host, "reset 3") && host.log.back() == "commit");
    double seconds;
    CHECK(!brain->GetClipTime(clip, &seconds));
    tick(false);
    CHECK(host.log.empty());
    // Starts again from 0.
    tick(true);
    CHECK(host.Get(kTimeA) == 0);
    tick(true);
    tick(true);
    CHECK(host.Get(kTimeA) == Ticks(2));
    // Left and entered again before the fade is over: it never stopped
    // playing, so its time runs on.
    tick(false);
    CHECK(host.Get(kTimeA) == Ticks(3));
    tick(true);
    CHECK(host.Get(kTimeA) == Ticks(4));
    tick(true);
    CHECK(host.Get(kTimeA) == Ticks(5));
}

#ifdef __SIZEOF_INT128__
/// The oracle's arithmetic, in 128 bits (the runtime works in 64-bit
/// pieces): the phase step of an advance over a cycle, and a phase times
/// a cycle.
uint64_t
PhaseStep(uint64_t size, uint64_t cycle)
{
    return uint64_t(((unsigned __int128)(size % cycle) << 64) / cycle);
}

uint64_t
PhaseTimes(uint64_t phase, uint64_t cycle)
{
    return uint64_t(((unsigned __int128)phase * cycle) >> 64);
}
#endif

struct SyncRig {
    std::shared_ptr<const Program> program;
    uint32_t source = 0, chA = 0, chB = 0, chRateA = 0, chRateB = 0;
    uint32_t a = 0, b = 0;
};

/// Two clips in one group: A is 1 s (cycle 60 ticks), B 0.5 s (30 ticks).
/// Their weights and rates come from channels; a weight of 0 stops one.
SyncRig
BuildSync(SyncRole roleA, SyncRole roleB, LoopMode loopB = LoopMode::Loop)
{
    SyncRig r;
    Builder b;
    b.p.tickRate = kRate;
    const uint32_t wA = b.Slot(Value::Float(0)), wB = b.Slot(Value::Float(0));
    const uint32_t rA = b.Slot(Value::Float(1)), rB = b.Slot(Value::Float(1));
    r.source = b.Source(0);
    r.chA = b.Channel(wA, Value::Float(0));
    r.chB = b.Channel(wB, Value::Float(0));
    r.chRateA = b.Channel(rA, Value::Float(1));
    r.chRateB = b.Channel(rB, Value::Float(1));
    const uint32_t onA = b.Op("compare.greater", {S(wA), CF(0)});
    const uint32_t onB = b.Op("compare.greater", {S(wB), CF(0)});
    const uint32_t offA = b.Op("bool.not", {W(onA)});
    const uint32_t offB = b.Op("bool.not", {W(onB)});
    OutputDef a = ClipDrive(1.0, LoopMode::Loop, kTimeA, kWeightA);
    a.source = S(wA);
    a.rate = S(rA);
    a.syncGroup = 0;
    a.syncRole = roleA;
    OutputDef c = ClipDrive(0.5, loopB, kTimeB, kWeightB);
    c.source = S(wB);
    c.rate = S(rB);
    c.syncGroup = 0;
    c.syncRole = roleB;
    r.a = b.Output(a);
    r.b = b.Output(c);
    // Each clip under its own machine nested in an always-active state, so
    // that either can be off: one entry machine, two parallel children are
    // not possible, so B hangs under A's two states alike.
    const uint32_t m = b.Machine();
    const uint32_t aOff = b.State(m, "AOff"), aOn = b.State(m, "AOn");
    b.Transition(aOff, aOn, W(onA));
    b.Transition(aOn, aOff, W(offA));
    b.OnEnter(aOn, r.a);
    b.p.states[aOff].resetOnEnter = false;
    b.p.states[aOn].resetOnEnter = false;
    const uint32_t m1 = b.Machine(aOff);
    const uint32_t bOff1 = b.State(m1, "BOff1"), bOn1 = b.State(m1, "BOn1");
    b.Transition(bOff1, bOn1, W(onB));
    b.Transition(bOn1, bOff1, W(offB));
    b.OnEnter(bOn1, r.b);
    const uint32_t m2 = b.Machine(aOn);
    const uint32_t bOff2 = b.State(m2, "BOff2"), bOn2 = b.State(m2, "BOn2");
    b.Transition(bOff2, bOn2, W(onB));
    b.Transition(bOn2, bOff2, W(offB));
    b.OnEnter(bOn2, r.b);
    r.program = b.Done();
    return r;
}

void
TestSync()
{
    const uint64_t cycleA = 60 * kUnit, cycleB = 30 * kUnit;
#ifdef __SIZEOF_INT128__
    const auto seconds = [](uint64_t units) {
        return double(units) / kUnitsPerSecond;
    };
#endif
    // Auto and auto: the heavier leads, and the phase is shared.
    {
        const SyncRig r = BuildSync(SyncRole::Auto, SyncRole::Auto);
        RigHost host;
        auto brain = Make(r.program, &host);
        uint64_t phase = 0;
        bool playing = false;
        const auto tick = [&](float wA, float wB, float rateA, float rateB) {
            CHECK(brain->PushInput(r.chA, r.source, Value::Float(wA)));
            CHECK(brain->PushInput(r.chB, r.source, Value::Float(wB)));
            CHECK(brain->PushInput(r.chRateA, r.source, Value::Float(rateA)));
            CHECK(brain->PushInput(r.chRateB, r.source, Value::Float(rateB)));
            Step(*brain, host);
            // The oracle. A clip plays when its weight is above 0; the
            // heavier leads, A on a tie.
            const bool a = wA > 0, b = wB > 0;
#ifdef __SIZEOF_INT128__
            if (!a && !b) {
                playing = false;
                phase = 0;
                CHECK(!host.Has(kTimeA) && !host.Has(kTimeB));
                return;
            }
            if (!playing) {
                playing = true;
                phase = 0;
            } else {
                const bool leadA = a && (!b || wA >= wB);
                const int64_t advance =
                    int64_t((leadA ? rateA : rateB) * 4294967296.0f);
                const uint64_t size = uint64_t(advance < 0 ? -advance : advance);
                const uint64_t step = PhaseStep(size, leadA ? cycleA : cycleB);
                phase = advance < 0 ? phase - step : phase + step;
            }
            if (a)
                CHECK_MSG(host.Get(kTimeA) == seconds(PhaseTimes(phase, cycleA)),
                          "A at tick %" PRIu64, brain->GetTick());
            else
                CHECK(!host.Has(kTimeA));
            if (b)
                CHECK_MSG(host.Get(kTimeB) == seconds(PhaseTimes(phase, cycleB)),
                          "B at tick %" PRIu64, brain->GetTick());
            else
                CHECK(!host.Has(kTimeB));
#else
            (void)phase;
            (void)playing;
            CHECK(host.Has(kTimeA) == a && host.Has(kTimeB) == b);
#endif
            // In step: the two times are one fraction of their lengths, to
            // within a clip unit each.
            if (a && b)
                CHECK_NEAR(host.Get(kTimeA) / 1.0, host.Get(kTimeB) / 0.5,
                           3.0 / kUnitsPerSecond);
        };
        tick(0, 0, 1, 1);
        // A alone, at rate 1: after 15 ticks it is a quarter through.
        for (int k = 0; k < 16; ++k)
            tick(1, 0, 1, 1);
        CHECK_NEAR(host.Get(kTimeA), 0.25, 1e-6);
        // B joins at the group's phase, not at 0: a quarter of 0.5 s.
        tick(1, 0.2f, 1, 1);
        CHECK_NEAR(host.Get(kTimeB), 0.125 + 0.5 / 60, 1e-6);
        CHECK_NEAR(host.Get(kTimeA), 0.25 + 1.0 / 60, 1e-6);
        // A leads (heavier): one tick is 1/60 of A's cycle for both.
        const double before = host.Get(kTimeB);
        tick(1, 0.2f, 1, 1);
        CHECK_NEAR(host.Get(kTimeB) - before, 0.5 / 60, 1e-6);
        // The weights cross and B leads: one tick is now 1/30 of a cycle
        // for both, and nothing jumped on the tick of the change.
        const double a0 = host.Get(kTimeA);
        tick(0.4f, 0.6f, 1, 1);
        CHECK_NEAR(host.Get(kTimeA) - a0, 1.0 / 30, 1e-6);
        tick(0.4f, 0.6f, 1, 2);
        CHECK_NEAR(host.Get(kTimeA) - a0, 1.0 / 30 + 2.0 / 30, 1e-6);
        // A tie goes to the lower output, A.
        const double a1 = host.Get(kTimeA);
        tick(0.5f, 0.5f, 1, 2);
        CHECK_NEAR(host.Get(kTimeA) - a1, 1.0 / 60, 1e-6);
        // Around the cycle several times, forwards and backwards.
        for (int k = 0; k < 150; ++k)
            tick(0.3f, 0.7f, 1, 0.75f);
        for (int k = 0; k < 90; ++k)
            tick(0.9f, 0.7f, -1.5f, 1);
        // A stops; B carries the phase on alone.
        for (int k = 0; k < 10; ++k)
            tick(0, 0.7f, 1, 1);
        // Both stop: the phase is dropped, and the next start is at 0.
        tick(0, 0, 1, 1);
        tick(0, 0, 1, 1);
        tick(0, 0.5f, 1, 1);
        CHECK(host.Get(kTimeB) == 0);
        tick(1, 0.5f, 1, 1);
    }
    // An explicit leader leads whatever the weights; a follower never.
    {
        const SyncRig r = BuildSync(SyncRole::Follower, SyncRole::Leader);
        RigHost host;
        auto brain = Make(r.program, &host);
        const auto tick = [&](float wA, float wB) {
            CHECK(brain->PushInput(r.chA, r.source, Value::Float(wA)));
            CHECK(brain->PushInput(r.chB, r.source, Value::Float(wB)));
            Step(*brain, host);
        };
        tick(1, 0.1f);
        tick(1, 0.1f);
        tick(1, 0.1f);
        // B, a tenth of A's weight, leads: 2 ticks of B's 30-tick cycle.
        CHECK_NEAR(host.Get(kTimeB), 2.0 / 60, 1e-6);
        CHECK_NEAR(host.Get(kTimeA), 2.0 / 30, 1e-6);
        // Only the follower plays: the phase stands still.
        tick(1, 0);
        const double held = host.Get(kTimeA);
        for (int k = 0; k < 5; ++k)
            tick(1, 0);
        CHECK(host.Get(kTimeA) == held && !host.Has(kTimeB));
        // The leader is back and the phase moves on from where it stood.
        tick(1, 0.1f);
        tick(1, 0.1f);
        CHECK_NEAR(host.Get(kTimeA) - held, 2.0 / 30, 1e-6);
    }
    // A PingPong member's cycle is there and back.
    {
        const SyncRig r =
            BuildSync(SyncRole::Leader, SyncRole::Follower, LoopMode::PingPong);
        RigHost host;
        auto brain = Make(r.program, &host);
        for (int k = 0; k <= 45; ++k) {
            CHECK(brain->PushInput(r.chA, r.source, Value::Float(1)));
            CHECK(brain->PushInput(r.chB, r.source, Value::Float(1)));
            Step(*brain, host);
            // A is k / 60 of its cycle; B's cycle is 1 s: 0.5 s out, 0.5 back.
            const double phase = double(k) / 60;
            const double want = phase <= 0.5 ? phase : 1.0 - phase;
            CHECK_NEAR(host.Get(kTimeB), want, 1e-6);
        }
    }
}

void
TestParam()
{
    Builder b;
    b.p.tickRate = kRate;
    const uint32_t one = b.Slot(Value::Float(0));
    const uint32_t two = b.Slot(Value::Float2(0, 0));
    const uint32_t source = b.Source(0);
    const uint32_t chOne = b.Channel(one, Value::Float(0));
    const uint32_t chTwo = b.Channel(two, Value::Float2(0, 0));
    OutputDef a = ClipDrive(1.0, LoopMode::Loop);
    a.param = S(one);
    a.clipParamInput = kParamX;
    a.clipParamHostKind = kHostKindDouble;
    b.Output(a);
    OutputDef c = ClipDrive(1.0, LoopMode::Loop, kTimeB, kNone);
    c.param = S(two);
    c.clipParamInput = kLayerB;
    c.clipParamHostKind = kHostKindFloat;
    c.clipParamInputY = kParamY;
    c.clipParamYHostKind = kHostKindDouble;
    b.Output(c);
    RigHost host;
    auto brain = Make(b.Done(), &host);
    CHECK(brain->PushInput(chOne, source, Value::Float(0.625f)));
    CHECK(brain->PushInput(chTwo, source, Value::Float2(-1.5f, 0.25f)));
    Step(*brain, host);
    CHECK(host.Get(kParamX) == 0.625 && host.rig[kParamX].kind == kHostKindDouble);
    CHECK(host.Get(kLayerB) == -1.5 && host.rig[kLayerB].kind == kHostKindFloat);
    CHECK(host.Get(kParamY) == 0.25);
    CHECK(!host.Has(kWeightB)); // no weight input named
    // Ascending input order, one commit.
    const std::vector<std::string> order = host.log;
    CHECK(order.size() == 7 && order[0].compare(0, 6, "set 2 ") == 0 &&
          order[1].compare(0, 6, "set 3 ") == 0 &&
          order[2].compare(0, 6, "set 4 ") == 0 &&
          order[3].compare(0, 6, "set 5 ") == 0 &&
          order[4].compare(0, 6, "set 7 ") == 0 &&
          order[5].compare(0, 6, "set 8 ") == 0 && order[6] == "commit");
    Step(*brain, host); // channels back at their defaults
    CHECK(host.Get(kParamX) == 0 && host.Get(kParamY) == 0);
}

struct InertRig {
    std::shared_ptr<const Program> program;
    uint32_t source = 0, channel = 0, layer = 0;
    uint32_t machine = 0, a = 0, b = 0;
};

InertRig
BuildInert(uint32_t blendTicks, uint8_t durationKind = kHostKindDouble)
{
    InertRig r;
    Builder b;
    b.p.tickRate = kRate;
    const uint32_t go = b.Slot(Value::Bool(false));
    r.source = b.Source(0);
    r.channel = b.Channel(go, Value::Bool(false));
    const uint32_t stay = b.Op("bool.not", {S(go)});
    InertializeDef body;
    body.triggerInput = kTrigger;
    body.triggerHostKind = kHostKindInt;
    body.durationInput = kDuration;
    body.durationHostKind = durationKind;
    body.label = "body";
    b.p.inertializers.push_back(body);
    InertializeDef face = body;
    face.triggerInput = kTrigger2;
    face.durationInput = kDuration2;
    face.label = "face";
    b.p.inertializers.push_back(face);
    r.machine = b.Machine();
    r.a = b.State(r.machine, "A");
    r.b = b.State(r.machine, "B");
    const uint32_t ab = b.Transition(r.a, r.b, S(go), blendTicks);
    b.p.transitions[ab].mode = BlendMode::Inertialize;
    b.p.transitions[ab].inertializers = {0};
    const uint32_t ba = b.Transition(r.b, r.a, W(stay), 3);
    b.p.transitions[ba].mode = BlendMode::Inertialize;
    b.p.transitions[ba].inertializers = {0, 1};
    r.layer = b.Layer(1, 0, kLayerA, kHostKindDouble);
    b.OnEnter(r.b, r.layer);
    r.program = b.Done();
    return r;
}

void
TestInertialize()
{
    const InertRig r = BuildInert(6);
    RigHost host;
    auto brain = Make(r.program, &host);
    const auto tick = [&](bool go) {
        CHECK(brain->PushInput(r.channel, r.source, Value::Bool(go)));
        Step(*brain, host);
    };
    tick(false);
    CHECK(host.log.empty());
    // A -> B on this tick: B's layer is at full weight at once, and the
    // body inertializer gets pulse 1 with 6 ticks = 0.1 s.
    tick(true);
    CHECK(brain->GetActiveState(r.machine) == r.b && !brain->IsBlending(r.machine));
    CHECK(host.Get(kLayerA) == 1.0);
    CHECK(host.Get(kTrigger) == 1 && host.rig[kTrigger].kind == kHostKindInt);
    CHECK(host.Get(kDuration) == 6.0 / 60.0);
    CHECK(!host.Has(kTrigger2));
    // Held, unchanged, for the 6 ticks of the blend, then reset.
    for (int k = 0; k < 5; ++k) {
        tick(true);
        CHECK(host.Get(kTrigger) == 1 && host.Get(kDuration) == 6.0 / 60.0);
    }
    tick(true);
    CHECK(!host.Has(kTrigger) && !host.Has(kDuration));
    CHECK(Logged(host, "reset 10") && Logged(host, "reset 11"));
    tick(true);
    CHECK(!Logged(host, "reset 10"));
    // B -> A: both inertializers; body is at pulse 2, face at pulse 1,
    // with 3 ticks = 0.05 s.
    tick(false);
    CHECK(brain->GetActiveState(r.machine) == r.a);
    CHECK(host.Get(kTrigger) == 2 && host.Get(kTrigger2) == 1);
    CHECK(host.Get(kDuration) == 3.0 / 60.0 && host.Get(kDuration2) == 3.0 / 60.0);
    // A new pulse while one is held replaces it: number 3, a fresh hold.
    tick(true);
    CHECK(host.Get(kTrigger) == 3 && host.Get(kDuration) == 6.0 / 60.0);
    CHECK(host.Get(kTrigger2) == 1 && host.Get(kDuration2) == 3.0 / 60.0);
    tick(true);
    tick(true);
    CHECK(!host.Has(kTrigger2) && host.Get(kTrigger) == 3);
    for (int k = 0; k < 3; ++k)
        tick(true);
    CHECK(host.Get(kTrigger) == 3);
    tick(true);
    CHECK(!host.Has(kTrigger));

    // A blend of 0 ticks still pulses, for one tick, with duration 0; a
    // float duration input gets a float.
    const InertRig z = BuildInert(0, kHostKindFloat);
    RigHost zhost;
    auto zero = Make(z.program, &zhost);
    CHECK(zero->PushInput(z.channel, z.source, Value::Bool(true)));
    Step(*zero, zhost);
    CHECK(zhost.Get(kTrigger) == 1 && zhost.Get(kDuration) == 0 &&
          zhost.rig[kDuration].kind == kHostKindFloat);
    CHECK(zero->PushInput(z.channel, z.source, Value::Bool(true)));
    Step(*zero, zhost);
    CHECK(!zhost.Has(kTrigger) && !zhost.Has(kDuration));
}

struct DragRig {
    std::shared_ptr<const Program> program;
    uint32_t source = 0, channel = 0;
};

/// A smoothed binding on kControl following a channel, a faded layer on
/// kLayerA, and an event that fires every tick.
DragRig
BuildDrag(ManipCommit commit, uint32_t releaseTicks, bool pause)
{
    DragRig r;
    Builder b;
    b.p.tickRate = kRate;
    b.p.manipCommit = commit;
    if (commit == ManipCommit::Layer)
        b.p.manipLayerInput = kLayerA;
    b.p.manipReleaseBlendTicks = releaseTicks;
    b.p.manipPauseWhileHeld = pause;
    const uint32_t target = b.Slot(Value::Float(0));
    r.source = b.Source(0);
    r.channel = b.Channel(target, Value::Float(0));
    const uint32_t binding = b.Binding(S(target), kControl, kHostKindDouble);
    b.p.outputs[binding].smoothing = 0.5f;
    b.Layer(1, 10, kLayerA, kHostKindDouble);
    b.Event(CB(true), EventEdge::Level);
    r.program = b.Done();
    return r;
}

void
TestDragRelease()
{
    // The call, its place in the tick, its value and its commit mode.
    for (const ManipCommit commit :
         {ManipCommit::None, ManipCommit::Animation, ManipCommit::Default,
          ManipCommit::Layer}) {
        const DragRig r = BuildDrag(commit, 3, false);
        RigHost host;
        auto brain = Make(r.program, &host);
        Step(*brain, host);
        CHECK(brain->PushDrag(kControl, Value::Float(0.25f), true));
        CHECK(brain->PushDrag(40, Value::Float3(1, 2, 3), true)); // drag-only
        Step(*brain, host);
        for (const std::string &line : host.log)
            CHECK(line.compare(0, 8, "released") != 0);
        CHECK(brain->PushDrag(kControl, Value::Float(0.75f), true));
        Step(*brain, host);
        // Both released before one tick: reported in ascending input
        // order, after the commit and before the event, each with the
        // last value it held.
        CHECK(brain->PushDrag(40, Value(), false));
        CHECK(brain->PushDrag(kControl, Value(), false));
        Step(*brain, host);
        const std::string c = std::to_string(unsigned(uint8_t(commit)));
        const size_t n = host.log.size();
        CHECK(n >= 4);
        if (n >= 4) {
            CHECK(host.log[n - 4] == "commit");
            CHECK_MSG(host.log[n - 3] ==
                          "released 20 t2 3f400000 0 commit " + c,
                      "%s", host.log[n - 3].c_str());
            CHECK_MSG(host.log[n - 2] ==
                          "released 40 t4 3f800000 0 commit " + c,
                      "%s", host.log[n - 2].c_str());
            CHECK(host.log[n - 1] == "event 2");
        }
        // Once: the ticks of the release blend report nothing.
        for (int k = 0; k < 6; ++k) {
            Step(*brain, host);
            for (const std::string &line : host.log)
                CHECK(line.compare(0, 8, "released") != 0);
        }
        // A release with nothing held reports nothing.
        CHECK(brain->PushDrag(kControl, Value(), false));
        Step(*brain, host);
        for (const std::string &line : host.log)
            CHECK(line.compare(0, 8, "released") != 0);
        // Held and released between two ticks: the last sample wins, so
        // there was no hold and there is no release.
        CHECK(brain->PushDrag(kControl, Value::Float(0.5f), true));
        CHECK(brain->PushDrag(kControl, Value(), false));
        Step(*brain, host);
        for (const std::string &line : host.log)
            CHECK(line.compare(0, 8, "released") != 0);
    }
    // With no release blend the report still carries the dragged value,
    // and with a null host nothing is called and the state is the same.
    {
        const DragRig r = BuildDrag(ManipCommit::Default, 0, false);
        RigHost host;
        auto brain = Make(r.program, &host);
        auto quiet = Make(r.program, nullptr);
        for (Brain *each : {brain.get(), quiet.get()})
            CHECK(each->PushDrag(kControl, Value::Float(-2), true));
        Step(*brain, host);
        quiet->Tick();
        for (Brain *each : {brain.get(), quiet.get()})
            CHECK(each->PushDrag(kControl, Value(), false));
        Step(*brain, host);
        quiet->Tick();
        CHECK(Logged(host, "released 20 t2 c0000000 0 commit 2"));
        CHECK(Snap(*brain) == Snap(*quiet));
    }
}

/// manipPauseWhileHeld: the outputs of a held input stand still.
void
TestPauseWhileHeld()
{
    double atRelease[2] = {0, 0};
    double layerAtRelease[2] = {0, 0};
    for (int pause = 0; pause < 2; ++pause) {
        const DragRig r = BuildDrag(ManipCommit::None, 0, pause != 0);
        RigHost host;
        auto brain = Make(r.program, &host);
        const auto tick = [&](float target) {
            CHECK(brain->PushInput(r.channel, r.source, Value::Float(target)));
            Step(*brain, host);
        };
        tick(0);
        tick(0);
        CHECK(host.Get(kControl) == 0);
        CHECK(host.Get(kLayerA) == double(float(2) / float(10)));
        // Held for 30 ticks on both inputs while the binding's source
        // jumps to 1.
        for (int k = 0; k < 30; ++k) {
            CHECK(brain->PushDrag(kControl, Value::Float(5), true));
            CHECK(brain->PushDrag(kLayerA, Value::Float(0.5f), true));
            tick(1);
            CHECK(host.Get(kControl) == 5 && host.Get(kLayerA) == 0.5);
        }
        CHECK(brain->PushDrag(kControl, Value(), false));
        CHECK(brain->PushDrag(kLayerA, Value(), false));
        tick(1);
        atRelease[pause] = host.Get(kControl);
        layerAtRelease[pause] = host.Get(kLayerA);
    }
    // Default: the brain kept running under the drag. The spring had 31
    // ticks towards 1 (critically damped, omega 4: about 0.6 after half a
    // second), and the fade is done.
    CHECK(atRelease[0] > 0.5 && atRelease[0] < 0.7);
    CHECK(layerAtRelease[0] == 1.0);
    // Paused: both resume where they stood: the spring makes its first
    // step from 0, and the fade its third.
    CHECK(atRelease[1] > 0 && atRelease[1] < 0.01);
    CHECK(layerAtRelease[1] == double(float(3) / float(10)));
}

/// One program with all of it, driven by a fixed script.
struct Everything {
    std::shared_ptr<const Program> program;
    uint32_t source = 0, chGo = 0, chWeight = 0, chRate = 0, chParam = 0;
};

Everything
BuildEverything()
{
    Everything e;
    Builder b;
    b.p.tickRate = kRate;
    b.p.manipReleaseBlendTicks = 4;
    b.p.manipCommit = ManipCommit::Animation;
    const uint32_t go = b.Slot(Value::Bool(false));
    const uint32_t weight = b.Slot(Value::Float(0));
    const uint32_t rate = b.Slot(Value::Float(1));
    const uint32_t param = b.Slot(Value::Float2(0, 0));
    e.source = b.Source(0);
    e.chGo = b.Channel(go, Value::Bool(false));
    e.chWeight = b.Channel(weight, Value::Float(0.5f));
    e.chRate = b.Channel(rate, Value::Float(1));
    e.chParam = b.Channel(param, Value::Float2(0, 0));
    const uint32_t stay = b.Op("bool.not", {S(go)});
    const uint32_t inverse = b.Op("math.sub", {CF(1), S(weight)});
    InertializeDef body;
    body.triggerInput = kTrigger;
    body.triggerHostKind = kHostKindInt;
    body.durationInput = kDuration;
    body.durationHostKind = kHostKindFloat;
    b.p.inertializers.push_back(body);
    const uint32_t m = b.Machine();
    const uint32_t idle = b.State(m, "Idle"), move = b.State(m, "Move");
    const uint32_t in = b.Transition(idle, move, S(go), 5);
    b.p.transitions[in].mode = BlendMode::Inertialize;
    b.p.transitions[in].inertializers = {0};
    b.Transition(move, idle, W(stay), 6, BlendCurve::Smoothstep);
    OutputDef walk = ClipDrive(1.1, LoopMode::Loop, kTimeA, kWeightA);
    walk.rigInput = kLayerA;
    walk.hostKind = kHostKindDouble;
    walk.source = W(inverse);
    walk.rate = S(rate);
    walk.fadeTicks = 3;
    walk.syncGroup = 0;
    OutputDef run = ClipDrive(0.6, LoopMode::PingPong, kTimeB, kWeightB);
    run.source = S(weight);
    run.fadeTicks = 2;
    run.syncGroup = 0;
    run.param = S(param);
    run.clipParamInput = kParamX;
    run.clipParamHostKind = kHostKindFloat;
    run.clipParamInputY = kParamY;
    run.clipParamYHostKind = kHostKindDouble;
    OutputDef wave = ClipDrive(0.4, LoopMode::Once, kLayerB, kNone);
    wave.rateValue = 0.5f;
    b.OnEnter(move, b.Output(walk));
    b.OnEnter(move, b.Output(run));
    b.OnEnter(idle, b.Output(wave));
    b.Binding(S(weight), kControl, kHostKindDouble);
    e.program = b.Done();
    return e;
}

void
Feed(const Everything &e, Brain &brain, uint64_t tick)
{
    Rng r(tick * 7919);
    const bool go = (tick / 23) % 2 == 1;
    brain.PushInput(e.chGo, e.source, Value::Bool(go));
    if (r.Chance(0.8f))
        brain.PushInput(e.chWeight, e.source, Value::Float(r.Unit()));
    if (r.Chance(0.5f))
        brain.PushInput(e.chRate, e.source, Value::Float(r.Range(-2, 3)));
    brain.PushInput(e.chParam, e.source,
                    Value::Float2(r.Range(-1, 1), r.Range(-1, 1)));
    const uint32_t inputs[] = {kControl, kTimeA, kWeightB, 33};
    const uint32_t input = inputs[tick % 4];
    if (tick % 13 == 2)
        brain.PushDrag(input, Value::Float(r.Unit()), true);
    if (tick % 13 == 6)
        brain.PushDrag(inputs[(tick - 4) % 4], Value(), false);
}

void
TestRollbackAndReplay()
{
    const Everything e = BuildEverything();
    RigHost host;
    auto brain = Make(e.program, &host);
    brain->SetRecording(true);
    std::vector<uint8_t> at60, at100;
    size_t logAt60 = 0;
    for (uint64_t tick = 1; tick <= 200; ++tick) {
        Feed(e, *brain, tick);
        Step(*brain, host);
        if (tick == 60) {
            at60 = Snap(*brain);
            logAt60 = host.all.size();
        }
        if (tick == 100)
            at100 = Snap(*brain);
    }
    const std::vector<uint8_t> at200 = Snap(*brain);
    const std::vector<std::string> first = host.all;
    // The script reached everything: clip sets, a pulse, releases.
    size_t pulses = 0, releases = 0, times = 0;
    for (const std::string &line : first) {
        pulses += line.compare(0, 7, "set 10 ") == 0;
        releases += line.compare(0, 9, "released ") == 0;
        times += line.compare(0, 6, "set 2 ") == 0 ||
                 line.compare(0, 6, "set 5 ") == 0;
    }
    CHECK(pulses > 10 && releases > 5 && times > 100);

    // Rollback to tick 60 and run the same inputs: the same host calls,
    // release reports included, and the same state at 100 and 200.
    CHECK(brain->Restore(at60.data(), at60.size()));
    host.all.resize(logAt60);
    for (uint64_t tick = 61; tick <= 200; ++tick) {
        Feed(e, *brain, tick);
        Step(*brain, host);
        if (tick == 100)
            CHECK(Snap(*brain) == at100);
    }
    CHECK(Snap(*brain) == at200);
    // The first tick after the restore may differ in resets only: compare
    // from tick 62 on.
    const auto from = [](const std::vector<std::string> &log) {
        size_t at = 0;
        while (at < log.size() && log[at] != "tick 62")
            ++at;
        return std::vector<std::string>(log.begin() + long(at), log.end());
    };
    CHECK(from(host.all) == from(first));

    // Replay of the recording into a fresh brain: the same calls from the
    // first tick, and the same final state.
    const std::vector<InputEvent> recording = brain->GetRecording();
    RigHost replayHost;
    auto replay = Make(e.program, &replayHost);
    for (uint64_t tick = 1; tick <= 200; ++tick) {
        replay->ReplayNextTick(recording);
        Step(*replay, replayHost);
    }
    CHECK(replayHost.all == first);
    CHECK(Snap(*replay) == at200);

    // A snapshot with one bit changed (and its trailing hash made right
    // again) is refused or gives a state the brain can tick from; it is
    // never a crash. Some of them must be refused: the clip, sync and
    // inertializer fields are checked against the program.
    size_t refused = 0, taken = 0;
    for (size_t at = 16; at + 8 < at100.size(); ++at) {
        for (int bit = 0; bit < 8; bit += 3) {
            std::vector<uint8_t> bad = at100;
            bad[at] ^= uint8_t(1u << bit);
            uint64_t hash = 0xcbf29ce484222325ull;
            for (size_t k = 0; k + 8 < bad.size(); ++k)
                hash = (hash ^ bad[k]) * 0x100000001b3ull;
            for (int k = 0; k < 8; ++k)
                bad[bad.size() - 8 + size_t(k)] = uint8_t(hash >> (8 * k));
            auto victim = Make(e.program, nullptr);
            if (!victim->Restore(bad.data(), bad.size())) {
                ++refused;
                continue;
            }
            ++taken;
            for (uint64_t tick = 101; tick <= 110; ++tick) {
                Feed(e, *victim, tick);
                victim->Tick();
            }
        }
    }
    CHECK(refused > 100 && taken > 100);
}

/// What ValidateProgram and Create refuse of the new fields.
void
TestRefusals()
{
    const auto refused = [](const Program &p, const char *part) {
        std::string error;
        const bool ok = ValidateProgram(p, &error);
        CHECK_MSG(!ok && error.find(part) != std::string::npos, "'%s' in: %s",
                  part, error.c_str());
        std::string createError;
        CHECK(!Brain::Create(std::make_shared<const Program>(p), nullptr,
                             &createError));
    };
    Builder base;
    base.p.tickRate = kRate;
    const uint32_t f2 = base.Slot(Value::Float2(0, 0));
    const uint32_t clip = base.Output(ClipDrive(1.0, LoopMode::Loop));
    base.Binding(CF(1), kControl, kHostKindDouble);
    InertializeDef in;
    in.triggerInput = kTrigger;
    in.triggerHostKind = kHostKindInt;
    in.durationInput = kDuration;
    in.durationHostKind = kHostKindFloat;
    in.label = "body";
    base.p.inertializers.push_back(in);
    base.Done(); // valid as it stands

    Program p = base.p;
    p.outputs[clip].clipLength = 0;
    refused(p, "clip length");
    p = base.p;
    p.outputs[clip].clipLength = double(kMaxClipTicks) / kRate * 1.0001;
    refused(p, "clip length");
    p = base.p;
    p.outputs[clip].clipLength = double(kMaxClipTicks) / kRate; // the limit
    CHECK(ValidateProgram(p, nullptr));
    p = base.p;
    p.outputs[clip].clipLength = 1e-13; // under half a clip unit
    refused(p, "clip length");
    p = base.p;
    p.outputs[clip].clipTimeHostKind = kHostKindInt;
    refused(p, "clip time input is of kind");
    p = base.p;
    p.outputs[clip].clipWeightHostKind = kHostKindVec3d;
    refused(p, "clip weight input is of kind");
    p = base.p;
    p.outputs[clip].rate = CB(true);
    refused(p, "rate");
    p = base.p;
    p.outputs[clip].rateValue = std::nanf("");
    refused(p, "rate is not finite");
    p = base.p;
    p.outputs[clip].param = S(f2);
    p.outputs[clip].clipParamInput = kParamX;
    refused(p, "do not match");
    p.outputs[clip].clipParamInputY = kParamY;
    p.outputs[clip].clipParamHostKind = kHostKindDouble;
    p.outputs[clip].clipParamYHostKind = kHostKindDouble;
    CHECK(ValidateProgram(p, nullptr));
    p.outputs[clip].param = CF(1);
    refused(p, "do not match");
    p = base.p;
    p.outputs[clip].clipParamInput = kParamX;
    refused(p, "has no param");
    p = base.p;
    p.outputs[clip].param = CB(false);
    refused(p, "param must be float or float2");
    p = base.p;
    p.outputs[clip].syncGroup = 0;
    p.outputs[clip].loop = LoopMode::Once;
    refused(p, "plays once and cannot be in a sync group");
    p = base.p;
    p.outputs[clip].syncGroup = kMaxOutputs;
    refused(p, "sync group");
    p = base.p;
    p.outputs[clip].loop = LoopMode(3);
    refused(p, "unknown loop mode");
    // Clip fields on something that is no clip drive.
    p = base.p;
    p.outputs[1].clipLength = 1;
    refused(p, "has clip fields");
    p = base.p;
    p.outputs[clip].clipTimeInput = kNone; // the drive has no layer either
    refused(p, "has no layer");
    // One writer per clip and inertializer input.
    p = base.p;
    p.outputs[1].rigInput = kTimeA;
    refused(p, "takes one writer");
    p = base.p;
    p.outputs[clip].clipWeightInput = kTimeA;
    refused(p, "takes one writer");
    p = base.p;
    p.inertializers[0].durationInput = kWeightA;
    refused(p, "takes one writer");
    p = base.p;
    p.inertializers.push_back(p.inertializers[0]);
    refused(p, "takes one writer");
    p = base.p;
    p.inertializers[0].triggerHostKind = kHostKindFloat;
    refused(p, "it must be int");
    p = base.p;
    p.inertializers[0].durationHostKind = kHostKindInt;
    refused(p, "it must be double or float");
    p = base.p;
    p.inertializers[0].triggerInput = kNone;
    refused(p, "needs a trigger and a duration input");
    // Transitions and their inertializers.
    Builder t;
    t.p = base.p;
    const uint32_t m = t.Machine();
    const uint32_t a = t.State(m, "A"), s = t.State(m, "B");
    const uint32_t tr = t.Transition(a, s);
    p = t.p;
    p.transitions[tr].inertializers = {0};
    refused(p, "blend mode is not inertialize");
    p.transitions[tr].mode = BlendMode::Inertialize;
    CHECK(ValidateProgram(p, nullptr));
    p.transitions[tr].inertializers = {1};
    refused(p, "inertializer index");
    p.transitions[tr].inertializers = {0, 0};
    refused(p, "not ascending and distinct");
    // Manip and the inner rate.
    p = base.p;
    p.manipCommit = ManipCommit::Layer;
    refused(p, "exactly when a manip layer input is named");
    p = base.p;
    p.manipLayerInput = 3;
    refused(p, "exactly when a manip layer input is named");
    p = base.p;
    p.manipCommit = ManipCommit(4);
    refused(p, "manip commit is unknown");
    p = base.p;
    p.innerRate = -1;
    refused(p, "inner rate");
    // The stage conventions.
    p = base.p;
    p.upAxis = UpAxis(2);
    refused(p, "up axis is unknown");
    p = base.p;
    p.metersPerUnit = 0;
    refused(p, "metersPerUnit must be finite and above 0");
    p = base.p;
    p.metersPerUnit = std::numeric_limits<double>::quiet_NaN();
    refused(p, "metersPerUnit must be finite and above 0");
}

} // namespace

int
main()
{
    TestLoopModes();
    TestRate();
    TestNoDrift();
    TestStartStop();
    TestSync();
    TestParam();
    TestInertialize();
    TestDragRelease();
    TestPauseWhileHeld();
    TestRollbackAndReplay();
    TestRefusals();
    return Finish("brainRuntimeClips");
}
