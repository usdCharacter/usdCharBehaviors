// The whole USD-free pipeline on the spec's jump/land example:
// BrainDesc -> Compile -> WriteProgram -> ReadProgram -> Brain::Create
// with a logging host -> a scripted run. Then the same .brainexec bytes
// and the same script through the C API, which must produce the same
// host calls and the same snapshot bytes on every tick, and a rollback
// through the C API.
#include "cRunner.h"
#include "e2eSupport.h"
#include "exampleBrain.h"
#include "programCompare.h"

#include "brainBinary/binary.h"

#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

using namespace e2e;

namespace {

const uint64_t kLastTick = 90;

/// The script: what is pushed and fed before tick \p tick runs.
///   ticks 3..60   the player holds Move (tick 3 pushes it out of range)
///   ticks 20..25  the Ai source pushes Move too, at a lower priority
///   tick 5        Jump; airborne (no foot contact) for ticks 6..15,
///                 rising until tick 11, then falling
///   tick 50       Jump again without leaving the ground, falling at once
/// The foot contact position moves a little every tick.
void
Feed(const ExampleBrain &e, Runner *runner, uint64_t tick)
{
    if (tick >= 3 && tick <= 60)
        CHECK(runner->Push(e.chMove, e.player,
                           Value::Float2(tick == 3 ? 2.0f : 1.0f, 0)));
    if (tick >= 20 && tick <= 25)
        CHECK(runner->Push(e.chMove, e.ai, Value::Float2(0, 1)));
    if (tick == 5 || tick == 50)
        CHECK(runner->Push(e.chJump, e.player, Value::Event(true)));
    if (tick >= 6 && tick <= 11)
        CHECK(runner->Push(e.chVerticalSpeed, e.ai, Value::Float(3)));
    if (tick >= 12 && tick <= 17)
        CHECK(runner->Push(e.chVerticalSpeed, e.ai, Value::Float(-2)));
    if (tick >= 51 && tick <= 62)
        CHECK(runner->Push(e.chVerticalSpeed, e.ai, Value::Float(-1)));
    const bool contact = !(tick >= 6 && tick <= 15);
    CHECK(runner->Tap(e.tapFootL, Value::Bool(contact)));
    CHECK(runner->Tap(e.tapFootR, Value::Bool(contact)));
    CHECK(runner->Tap(e.tapContactPos, Value::Float3(0.25f, 0, float(tick) * 0.125f)));
}

Value
ContactPosAt(uint64_t tick)
{
    return Value::Float3(0.25f, 0, float(tick) * 0.125f);
}

/// What the run recorded after each tick; index 0 is unused.
struct Trace {
    std::vector<std::vector<uint8_t>> snapshots;
    std::vector<std::vector<std::string>> lines;
    std::vector<uint32_t> states;
};

void
RunScript(const ExampleBrain &e, Runner *runner, uint64_t first, uint64_t last,
          Trace *trace)
{
    trace->snapshots.resize(last + 1);
    trace->lines.resize(last + 1);
    trace->states.resize(last + 1);
    for (uint64_t tick = first; tick <= last; ++tick) {
        Feed(e, runner, tick);
        runner->Tick();
        CHECK(runner->GetTick() == tick);
        trace->snapshots[tick] = runner->Snapshot();
        trace->lines[tick] = runner->LastTickLines();
        trace->states[tick] = runner->GetActiveState(e.machine);
    }
}

size_t
CountPrefix(const std::vector<std::string> &lines, const char *prefix)
{
    size_t count = 0;
    for (const std::string &line : lines)
        count += line.compare(0, std::strlen(prefix), prefix) == 0;
    return count;
}

bool
HasLine(const std::vector<std::string> &lines, const std::string &line)
{
    for (const std::string &l : lines)
        if (l == line)
            return true;
    return false;
}

/// True when \p a and \p b hold the same ticks; prints the first that
/// differs.
bool
SameTraces(const Trace &a, const Trace &b, uint64_t first, uint64_t last,
           const char *what)
{
    for (uint64_t tick = first; tick <= last; ++tick) {
        if (a.lines[tick] != b.lines[tick]) {
            std::printf("%s: host calls differ on tick %llu\n", what,
                        (unsigned long long)tick);
            for (const std::string &line : a.lines[tick])
                std::printf("    a: %s\n", line.c_str());
            for (const std::string &line : b.lines[tick])
                std::printf("    b: %s\n", line.c_str());
            return false;
        }
        if (a.snapshots[tick] != b.snapshots[tick]) {
            std::printf("%s: snapshots differ on tick %llu\n", what,
                        (unsigned long long)tick);
            return false;
        }
        if (a.states[tick] != b.states[tick]) {
            std::printf("%s: states differ on tick %llu\n", what,
                        (unsigned long long)tick);
            return false;
        }
    }
    return true;
}

float
Smoothstep(float t)
{
    return t * t * (3.0f - 2.0f * t);
}

/// The expectations of runtime.h and the spec, checked against what the
/// C++ run logged.
void
CheckExampleRun(const ExampleBrain &e, const Program &program,
                const Trace &trace)
{
    // Ground -> Jump on the tick that samples the Jump push; Jump holds
    // for its minimum 0.15 s (9 ticks); -> Land on the tick the Landed
    // guard reads true (the first tick after the contact tap was fed
    // true while falling); Land -> Ground one tick later (always guard).
    // The second jump never leaves the ground, so only the minimum
    // duration holds it: entered on tick 50, left on tick 59.
    for (uint64_t tick = 1; tick <= kLastTick; ++tick) {
        uint32_t want = e.ground;
        if ((tick >= 5 && tick <= 15) || (tick >= 50 && tick <= 58))
            want = e.jumpState;
        else if (tick == 16 || tick == 59)
            want = e.land;
        CHECK_MSG(trace.states[tick] == want, "tick %llu: state %u, expected %u",
                  (unsigned long long)tick, trace.states[tick], want);
    }
    CHECK(program.states[e.jumpState].minTicks == 9);
    CHECK(program.outputs[e.crouch].fadeTicks == 5);
    CHECK(program.transitions[e.toGround].blendTicks == 15);

    const float dt = float(1.0 / 60.0);
    float velocity = 0; // along x; the script never moves in z
    float level = 0;    // CrouchLayer's level on its last active tick
    for (uint64_t tick = 1; tick <= kLastTick; ++tick) {
        const std::vector<std::string> &lines = trace.lines[tick];

        // Capsule locomotion on every tick: Move (clamped to the channel
        // range, so tick 3's push of 2 counts as 1) times maxSpeed 5,
        // approached by at most maxAccel 10 * dt per tick.
        const float want = tick >= 3 && tick <= 60 ? 5.0f : 0.0f;
        const float dv = want - velocity;
        const float dist = std::sqrt(dv * dv);
        const float step = 10.0f * dt;
        if (dist > step)
            velocity = velocity + dv * (step / dist);
        else
            velocity = want;
        const float capsule[3] = {velocity, 0, 0};
        CHECK(CountPrefix(lines, "capsule ") == 1);
        CHECK_MSG(HasLine(lines, "capsule " + Hex(capsule, sizeof(capsule)) +
                                     " " + Hex(&dt, sizeof(dt))),
                  "tick %llu: capsule velocity is not %.9g",
                  (unsigned long long)tick, double(velocity));

        // Land's onEnter outputs. Land is entered on tick L through a
        // 12-tick cross-fade, so on L itself its outputs weigh 0 and
        // nothing is written. On L + 1 Land -> Ground replaces that
        // fade: Land now fades out from 1 over 15 ticks. PlantFootL
        // writes the contact position (unscaled) while its weight is
        // above 0, ticks L + 1 .. L + 15, and is reset on L + 16.
        // CrouchLayer's level is 0.6 * weight while Land weighs anything,
        // and its 5-tick fade scales that by 1/5, 2/5 .. 5/5 on ticks
        // L + 1 .. L + 5. From L + 16 it is inactive: the fade runs back
        // 4/5 .. 1/5 over the level tick L + 15 left, and tick L + 20
        // resets the layer input.
        const uint64_t landed = tick >= 59 ? 59 : 16;
        const bool active = tick > landed && tick <= landed + 15;
        const bool fading = tick > landed + 15 && tick < landed + 20;
        const bool resets = tick == landed + 16 || tick == landed + 20;
        if (active || fading) {
            float influence = 0;
            if (active) {
                const float progress = float(tick - landed - 1) / 15.0f;
                level = 0.6f * (1.0f * (1.0f - Smoothstep(progress)));
                const uint64_t step = tick - landed;
                influence = step >= 5 ? level : level * (float(step) / 5.0f);
            } else {
                influence = level * (float(landed + 20 - tick) / 5.0f);
            }
            const double crouch = double(influence);
            CHECK_MSG(HasLine(lines, "set 0 kind 0 " + Hex(&crouch, sizeof(crouch))),
                      "tick %llu: crouch is not %.9g", (unsigned long long)tick,
                      crouch);
            if (active) {
                const Value pos = ContactPosAt(tick);
                const double plant[3] = {double(pos.f[0]), double(pos.f[1]),
                                         double(pos.f[2])};
                CHECK_MSG(HasLine(lines, "set 1 kind 6 " + Hex(plant, sizeof(plant))),
                          "tick %llu: the foot goal is not the contact position",
                          (unsigned long long)tick);
            }
            CHECK(CountPrefix(lines, "set ") == (active ? 2u : 1u));
            CHECK(CountPrefix(lines, "reset ") == (tick == landed + 16 ? 1u : 0u));
            if (tick == landed + 16)
                CHECK(HasLine(lines, "reset 1"));
            // Pinned: 0.6 at full weight through one fifth of the fade,
            // and the whole of 0.6 * weight once the fade has run.
            if (tick == landed + 1)
                CHECK(influence == 0.6f * (1.0f / 5.0f));
            if (tick == landed + 5)
                CHECK(influence == level && influence > 0.45f && influence < 0.5f);
        } else if (tick == landed + 20) {
            CHECK(HasLine(lines, "reset 0"));
            CHECK(CountPrefix(lines, "reset ") == 1);
            CHECK(CountPrefix(lines, "set ") == 0);
        } else {
            CHECK_MSG(CountPrefix(lines, "set ") == 0 &&
                          CountPrefix(lines, "reset ") == 0,
                      "tick %llu: an unexpected rig write",
                      (unsigned long long)tick);
        }
        // One commit on a tick that touched the rig, none otherwise, and
        // it follows the writes.
        CHECK(CountPrefix(lines, "commit") ==
              (active || fading || resets ? 1u : 0u));
        if (active || fading || resets) {
            size_t commitAt = 0, lastWrite = 0;
            for (size_t i = 0; i < lines.size(); ++i) {
                if (lines[i] == "commit")
                    commitAt = i;
                else if (lines[i].compare(0, 4, "set ") == 0 ||
                         lines[i].compare(0, 6, "reset ") == 0)
                    lastWrite = i;
            }
            CHECK(commitAt > lastWrite);
        }

        // The Landed event: a rising edge of the Landed node, with the
        // contact position and vertical speed slots as payload.
        if (tick == 16 || tick == 51) {
            const std::string line =
                "event " + std::to_string(e.landedEvent) + " " +
                ValueText(ContactPosAt(tick)) + " " +
                ValueText(Value::Float(tick == 16 ? -2.0f : -1.0f));
            CHECK_MSG(HasLine(lines, line), "tick %llu: no Landed event",
                      (unsigned long long)tick);
        } else {
            CHECK(CountPrefix(lines, "event ") == 0);
        }
        CHECK(CountPrefix(lines, "query ") == 0);
    }
}

/// Details only the C++ interface shows, on a fresh run.
void
CheckCppDetails(const ExampleBrain &e,
                const std::shared_ptr<const Program> &program)
{
    auto runner = CppRunner::Create(program, program->seed);
    CHECK(runner);
    if (!runner)
        return;
    Brain &brain = runner->GetBrain();
    CHECK(brain.GetActiveState(e.machine) == e.ground);
    CHECK(brain.GetDt() == float(1.0 / 60.0));
    for (uint64_t tick = 1; tick <= 40; ++tick) {
        Feed(e, runner.get(), tick);
        runner->Tick();
        const std::vector<uint32_t> &fired = brain.GetFiredTransitions();
        if (tick == 5)
            CHECK(fired == std::vector<uint32_t>{e.toJump});
        else if (tick == 16)
            CHECK(fired == std::vector<uint32_t>{e.toLand});
        else if (tick == 17)
            CHECK(fired == std::vector<uint32_t>{e.toGround});
        else
            CHECK(fired.empty());
        // The Jump event is true for exactly the tick after its push.
        CHECK(brain.GetSlot(e.jump) == Value::Bool(tick == 5));
        // The channel range clamps tick 3's push; the lower-priority Ai
        // push of ticks 20..25 loses to the player.
        CHECK(brain.GetSlot(e.move) ==
              Value::Float2(tick >= 3 ? 1.0f : 0.0f, 0));
        if (tick >= 3)
            CHECK(brain.GetSlotMeta(e.move).source == e.player);
        // Taps land on the tick after they were fed.
        CHECK(brain.GetSlot(e.contactPos) == ContactPosAt(tick));
        CHECK(brain.GetSlot(e.footL) == Value::Bool(!(tick >= 6 && tick <= 15)));
        // The cross-fades: ToJump is Inertialize and switches at once,
        // ToLand's fade is replaced by ToGround's 15 ticks.
        CHECK(brain.IsBlending(e.machine) == (tick >= 16 && tick <= 31));
        Value written;
        const bool wrote = brain.GetLastRigWrite(ExampleBrain::kFootGoalInput,
                                                 &written);
        CHECK(wrote == (tick >= 17 && tick <= 31));
        if (wrote)
            CHECK(written == ContactPosAt(tick));
    }
}

/// The table lookups, rig pin and argument checks of the C API.
void
CheckCApiTables(const ExampleBrain &e, const Program &program,
                const std::vector<uint8_t> &bytes)
{
    CHECK(brain_api_version() == BRAIN_C_API_VERSION);
    CHECK(brain_format_version() == kBrainFormatVersion);

    char *error = nullptr;
    brain_program *p = brain_load(bytes.data(), bytes.size(), &error);
    CHECK(p && !error);
    if (!p)
        return;
    CHECK(brain_program_rig_hash(p) == 0x1234abcdull);
    CHECK(brain_program_rigexec_format(p) == 3);
    CHECK(brain_program_registry_abi(p) == 7);
    CHECK(brain_program_tick_rate(p) == 60.0);
    CHECK(brain_program_seed(p) == 42);

    CHECK(brain_program_channel_count(p) == program.channels.size());
    CHECK(brain_program_find_channel(p, "Move") == e.chMove);
    CHECK(brain_program_find_channel(p, "Jump") == e.chJump);
    CHECK(brain_program_find_channel(p, "VerticalSpeed") == e.chVerticalSpeed);
    CHECK(brain_program_find_channel(p, "Nope") == BRAIN_NONE);
    CHECK(brain_program_find_channel(p, nullptr) == BRAIN_NONE);
    CHECK(std::string(brain_program_channel_label(p, e.chJump)) == "Jump");
    CHECK(brain_program_channel_label(p, 99) == nullptr);
    CHECK(brain_program_channel_type(p, e.chMove) == BRAIN_FLOAT2);
    CHECK(brain_program_channel_type(p, e.chJump) == BRAIN_EVENT);
    CHECK(brain_program_channel_type(p, 99) == 0xff);
    CHECK(!brain_program_channel_is_out(p, e.chMove));
    CHECK(!brain_program_channel_is_out(p, 99));
    CHECK(brain_program_source_count(p) == 2);
    CHECK(brain_program_find_source(p, "Player") == e.player);
    CHECK(brain_program_find_source(p, "Ai") == e.ai);
    CHECK(brain_program_find_source(p, "ai") == BRAIN_NONE);
    CHECK(brain_program_tap_count(p) == 3);
    CHECK(brain_program_tap_rig_output(p, e.tapFootL) == 0);
    CHECK(brain_program_tap_rig_output(p, e.tapFootR) == 1);
    CHECK(brain_program_tap_rig_output(p, e.tapContactPos) == 2);
    CHECK(brain_program_tap_rig_output(p, 3) == BRAIN_NONE);
    CHECK(brain_program_tap_type(p, e.tapFootL) == BRAIN_BOOL);
    CHECK(brain_program_tap_type(p, e.tapContactPos) == BRAIN_FLOAT3);
    CHECK(brain_program_tap_type(p, 3) == 0xff);
    CHECK(brain_program_output_count(p) == 4);
    CHECK(std::string(brain_program_output_label(p, e.crouch)) == "CrouchLayer");
    CHECK(std::string(brain_program_output_label(p, e.landedEvent)) == "Landed");
    CHECK(brain_program_output_label(p, 4) == nullptr);
    CHECK(brain_program_sensor_count(p) == 0);
    CHECK(brain_program_slot_count(p) == program.slots.size());
    CHECK(brain_program_find_slot(p, "verticalSpeed") == e.verticalSpeed);
    CHECK(brain_program_find_slot(p, "footL:contactPos") == e.contactPos);
    CHECK(brain_program_find_slot(p, "") == BRAIN_NONE);

    // The rig pin: the three comparisons of brain::CheckRigPin, each
    // refusal saying to recompile.
    CHECK(brain_program_check_rig(p, 0x1234abcdull, 3, 7, &error) == 1);
    CHECK(error == nullptr);
    struct Case {
        uint64_t hash;
        uint32_t format, abi;
        const char *reason;
    };
    const Case cases[] = {
        {0x1234abcdull, 4, 7, ".rigexec format 3, this rig is 4"},
        {0x1234abcdull, 3, 8, "op registry ABI 7, this host has 8"},
        {0x1234abceull, 3, 7, "tables differ"},
        {0, 3, 7, "none is bound"},
    };
    for (const Case &c : cases) {
        error = nullptr;
        CHECK(brain_program_check_rig(p, c.hash, c.format, c.abi, &error) == 0);
        CHECK(error && Contains(error, c.reason) && Contains(error, "recompile"));
        // The message is the C++ checker's.
        Program pinned = program;
        RigTable table;
        std::string cppError;
        if (c.hash == 0) {
            CHECK(!CheckRigPin(pinned, nullptr, c.format, c.abi, &cppError));
        } else {
            // Any table stands in for one that hashes to the wanted value.
            pinned.rig.tableHash =
                c.hash == 0x1234abcdull ? HashRigTable(table) : 5;
            CHECK(!CheckRigPin(pinned, &table, c.format, c.abi, &cppError));
        }
        CHECK(error && cppError == error);
        brain_free_string(error);
    }
    error = nullptr;
    CHECK(brain_program_check_rig(p, 1, 3, 7, nullptr) == 0);
    CHECK(brain_program_check_rig(nullptr, 1, 3, 7, &error) == 0);
    CHECK(error != nullptr);
    brain_free_string(error);

    // brain_hash_rig_table is HashRigTable.
    {
        const char *const inputs[] = {"/Rig/Controls/Move.avars:tx",
                                      "/Rig/Layers/Crouch.weight", ""};
        const uint8_t kinds[] = {0, 1, 6};
        const char *const outputs[] = {"footL", "footR"};
        RigTable table;
        for (int i = 0; i < 3; ++i)
            table.inputs.push_back({inputs[i], kinds[i]});
        table.opOutputs = {"footL", "footR"};
        CHECK(brain_hash_rig_table(inputs, kinds, 3, outputs, 2) ==
              HashRigTable(table));
        CHECK(brain_hash_rig_table(nullptr, nullptr, 0, nullptr, 0) ==
              HashRigTable(RigTable()));
        CHECK(brain_hash_rig_table(nullptr, nullptr, 0, nullptr, 0) != 0);
        CHECK(brain_hash_rig_table(inputs, kinds, 3, outputs, 1) !=
              brain_hash_rig_table(inputs, kinds, 3, outputs, 2));
        CHECK(brain_hash_rig_table(nullptr, kinds, 3, outputs, 2) == 0);
        CHECK(brain_hash_rig_table(inputs, nullptr, 3, outputs, 2) == 0);
        CHECK(brain_hash_rig_table(inputs, kinds, 3, nullptr, 2) == 0);
        // A program pinned to that table passes with its hash.
        Program pinned = program;
        pinned.rig.tableHash = HashRigTable(table);
        std::vector<uint8_t> pinnedBytes;
        std::string why;
        CHECK(WriteProgram(pinned, &pinnedBytes, &why));
        brain_program *q = brain_load(pinnedBytes.data(), pinnedBytes.size(),
                                      nullptr);
        CHECK(q);
        CHECK(brain_program_check_rig(
                  q, brain_hash_rig_table(inputs, kinds, 3, outputs, 2), 3, 7,
                  nullptr) == 1);
        brain_program_free(q);
    }

    // Refused images come back as a message, never a crash.
    {
        error = nullptr;
        CHECK(brain_load(nullptr, 0, &error) == nullptr);
        CHECK(error != nullptr);
        brain_free_string(error);
        error = nullptr;
        CHECK(brain_load(bytes.data(), bytes.size() / 2, &error) == nullptr);
        CHECK(error != nullptr && std::strlen(error) > 0);
        brain_free_string(error);
        std::vector<uint8_t> foreign(64, 0x5a);
        CHECK(brain_load(foreign.data(), foreign.size(), nullptr) == nullptr);
        brain_free_string(nullptr);
    }

    // An instance: argument checks and value canonicalisation.
    brain_instance *a = brain_create(p, nullptr, 42, &error);
    brain_instance *b = brain_create(p, nullptr, 42, nullptr);
    CHECK(a && b && !error);
    if (a && b) {
        brain_value v;
        std::memset(&v, 0, sizeof(v));
        // An unknown type, a wrong type, an Out or missing channel, a
        // missing source are refused.
        v.type = 7;
        CHECK(!brain_push_input(a, e.chMove, &v));
        CHECK(!brain_feed_tap(a, e.tapFootL, &v));
        CHECK(!brain_push_drag(a, 1, &v, 1));
        v.type = BRAIN_FLOAT;
        CHECK(!brain_push_input(a, e.chMove, &v));
        CHECK(!brain_push_input(a, 99, &v));
        CHECK(!brain_push_input_from(a, e.chVerticalSpeed, 2, &v));
        CHECK(!brain_push_input(a, e.chMove, nullptr));
        CHECK(!brain_feed_tap(a, 99, &v));
        CHECK(!brain_feed_tap(a, e.tapFootL, &v));
        CHECK(!brain_feed_tap(a, e.tapFootL, nullptr));
        // A release of a drag nobody holds on an input nothing writes.
        CHECK(!brain_push_drag(a, 3, nullptr, 0));
        CHECK(!brain_push_drag(a, 3, nullptr, 1));
        // Nothing above changed the instance. A snapshot's size depends
        // on the state (pending inputs are stored only when present), so
        // it is asked for every time.
        const auto snapshotOf = [](const brain_instance *brain) {
            std::vector<uint8_t> bytes(brain_snapshot(brain, nullptr, 0));
            CHECK(brain_snapshot(brain, bytes.data(), bytes.size()) ==
                  bytes.size());
            return bytes;
        };
        std::vector<uint8_t> sa = snapshotOf(a);
        std::vector<uint8_t> sb = snapshotOf(b);
        CHECK(!sa.empty() && sa == sb);
        // A buffer too small is left alone, and so is a null one.
        std::vector<uint8_t> small(sa.size() - 1, 0xee);
        CHECK(brain_snapshot(a, small.data(), small.size()) == sa.size());
        CHECK(small == std::vector<uint8_t>(sa.size() - 1, 0xee));
        CHECK(brain_snapshot(a, nullptr, sa.size()) == sa.size());

        // Values are canonicalised on the way in: an event of 5 with
        // stray floats is the event 1, a float2 keeps two components.
        brain_value messy;
        std::memset(&messy, 0xff, sizeof(messy));
        messy.type = BRAIN_EVENT;
        messy.i = 5;
        brain_value clean;
        std::memset(&clean, 0, sizeof(clean));
        clean.type = BRAIN_EVENT;
        clean.i = 1;
        CHECK(brain_push_input(a, e.chJump, &messy));
        CHECK(brain_push_input(b, e.chJump, &clean));
        brain_value messyMove;
        std::memset(&messyMove, 0, sizeof(messyMove));
        messyMove.type = BRAIN_FLOAT2;
        messyMove.i = 77;
        messyMove.f[0] = 0.5f;
        messyMove.f[1] = -0.5f;
        messyMove.f[2] = 9;
        messyMove.f[3] = 9;
        brain_value cleanMove = messyMove;
        cleanMove.i = 0;
        cleanMove.f[2] = cleanMove.f[3] = 0;
        CHECK(brain_push_input(a, e.chMove, &messyMove));
        CHECK(brain_push_input(b, e.chMove, &cleanMove));
        brain_value messyTap = messy;
        messyTap.type = BRAIN_BOOL;
        messyTap.i = -3;
        brain_value cleanTap = clean;
        cleanTap.type = BRAIN_BOOL;
        CHECK(brain_feed_tap(a, e.tapFootL, &messyTap));
        CHECK(brain_feed_tap(b, e.tapFootL, &cleanTap));
        sa = snapshotOf(a);
        sb = snapshotOf(b);
        CHECK(sa == sb);
        brain_tick(a);
        brain_tick(b);
        CHECK(brain_tick_count(a) == 1);
        sa = snapshotOf(a);
        sb = snapshotOf(b);
        CHECK(sa == sb);
        CHECK(brain_get_active_state(a, e.machine) == e.jumpState);
        CHECK(brain_get_active_state(a, 9) == BRAIN_NONE);
        brain_value got, expect;
        std::memset(&expect, 0, sizeof(expect));
        expect.type = BRAIN_FLOAT2;
        expect.f[0] = 0.5f;
        expect.f[1] = -0.5f;
        CHECK(brain_get_slot(a, e.move, &got));
        // Every byte of a returned value is defined.
        CHECK(std::memcmp(&got, &expect, sizeof(got)) == 0);
        CHECK(brain_get_slot(a, e.jump, &got) && got.type == BRAIN_BOOL &&
              got.i == 1);
        CHECK(!brain_get_slot(a, 99, &got));
        CHECK(!brain_get_slot(a, e.move, nullptr));
        // The example has no out channel and no upstream source.
        CHECK(!brain_get_out_channel(a, e.chMove, &got));
        CHECK(!brain_get_out_channel(a, 99, &got));
        error = nullptr;
        CHECK(!brain_set_upstream(a, e.ai, b, &error));
        CHECK(error && Contains(error, "not an upstream source"));
        brain_free_string(error);
        error = nullptr;
        CHECK(!brain_set_upstream(a, 99, b, &error));
        CHECK(error != nullptr);
        brain_free_string(error);
        CHECK(!brain_set_upstream(a, e.ai, a, nullptr));

        // Restore refuses damaged, truncated and foreign bytes and
        // leaves the instance as it was.
        std::vector<uint8_t> damaged = sa;
        damaged[damaged.size() / 2] ^= 0x40;
        CHECK(!brain_restore(a, damaged.data(), damaged.size()));
        CHECK(!brain_restore(a, sa.data(), sa.size() - 1));
        CHECK(!brain_restore(a, nullptr, sa.size()));
        CHECK(!brain_restore(a, sa.data(), 0));
        CHECK(snapshotOf(a) == sa);
        CHECK(brain_restore(a, sa.data(), sa.size()));
        CHECK(snapshotOf(a) == sa);
        // A snapshot of another seed is another instance's.
        brain_instance *c = brain_create(p, nullptr, 43, nullptr);
        CHECK(c);
        CHECK(!brain_restore(c, sa.data(), sa.size()));
        brain_destroy(c);
    }
    brain_destroy(a);
    brain_destroy(b);

    // Every entry point takes null handles.
    {
        brain_value v;
        std::memset(&v, 0, sizeof(v));
        uint8_t buffer[8];
        brain_program_free(nullptr);
        brain_destroy(nullptr);
        brain_tick(nullptr);
        CHECK(brain_program_rig_hash(nullptr) == 0);
        CHECK(brain_program_rigexec_format(nullptr) == 0);
        CHECK(brain_program_registry_abi(nullptr) == 0);
        CHECK(brain_program_tick_rate(nullptr) == 0.0);
        CHECK(brain_program_seed(nullptr) == 0);
        CHECK(brain_program_channel_count(nullptr) == 0);
        CHECK(brain_program_find_channel(nullptr, "Move") == BRAIN_NONE);
        CHECK(brain_program_channel_label(nullptr, 0) == nullptr);
        CHECK(brain_program_channel_type(nullptr, 0) == 0xff);
        CHECK(brain_program_channel_is_out(nullptr, 0) == 0);
        CHECK(brain_program_source_count(nullptr) == 0);
        CHECK(brain_program_find_source(nullptr, "Player") == BRAIN_NONE);
        CHECK(brain_program_tap_count(nullptr) == 0);
        CHECK(brain_program_tap_rig_output(nullptr, 0) == BRAIN_NONE);
        CHECK(brain_program_output_count(nullptr) == 0);
        CHECK(brain_program_output_label(nullptr, 0) == nullptr);
        CHECK(brain_program_sensor_count(nullptr) == 0);
        CHECK(brain_program_slot_count(nullptr) == 0);
        CHECK(brain_program_find_slot(nullptr, "move") == BRAIN_NONE);
        error = nullptr;
        CHECK(brain_create(nullptr, nullptr, 0, &error) == nullptr);
        CHECK(error != nullptr);
        brain_free_string(error);
        CHECK(brain_create(nullptr, nullptr, 0, nullptr) == nullptr);
        CHECK(!brain_push_input(nullptr, 0, &v));
        CHECK(!brain_push_input_from(nullptr, 0, 0, &v));
        CHECK(!brain_push_drag(nullptr, 0, &v, 1));
        CHECK(!brain_feed_tap(nullptr, 0, &v));
        error = nullptr;
        CHECK(!brain_set_upstream(nullptr, 0, nullptr, &error));
        brain_free_string(error);
        CHECK(brain_tick_count(nullptr) == 0);
        CHECK(!brain_get_slot(nullptr, 0, &v));
        CHECK(!brain_get_out_channel(nullptr, 0, &v));
        CHECK(brain_get_active_state(nullptr, 0) == BRAIN_NONE);
        CHECK(brain_snapshot(nullptr, buffer, sizeof(buffer)) == 0);
        CHECK(!brain_restore(nullptr, buffer, sizeof(buffer)));
    }

    // A host with only some callbacks: the others are dropped.
    {
        HostLog log;
        brain_host host;
        std::memset(&host, 0, sizeof(host));
        host.struct_size = sizeof(host);
        host.ctx = &log;
        host.commit_rig_inputs = cHost::CommitRigInputs;
        brain_instance *partial = brain_create(p, &host, 42, nullptr);
        CHECK(partial);
        // The host struct is copied: clearing ours changes nothing.
        std::memset(&host, 0, sizeof(host));
        if (partial) {
            // The instance outlives the program handle it came from.
            brain_program_free(p);
            p = nullptr;
            const brain_value pos = ToC(Value::Float3(1, 2, 3));
            const brain_value on = ToC(Value::Bool(true));
            CHECK(brain_push_drag(partial, ExampleBrain::kFootGoalInput, &pos, 1));
            CHECK(brain_feed_tap(partial, e.tapFootL, &on));
            brain_tick(partial);
            // The drag touched the rig: one commit, and no other call
            // reached a null callback.
            CHECK(log.lines == std::vector<std::string>{"commit"});
            brain_destroy(partial);
        }
    }
    brain_program_free(p);
}

} // namespace

int
main()
{
    const ExampleBrain e = BuildExampleBrain();

    // Compile: clean, no warnings.
    std::vector<Diagnostic> diagnostics;
    const std::shared_ptr<const Program> compiled =
        CompileDesc(e.desc, &diagnostics);
    CHECK(compiled);
    if (!compiled)
        return Finish("brainE2EPipeline");
    // The one warning: ToJump is an inertialize transition and the
    // example binds no RigExecInertialize op.
    if (diagnostics.size() != 1)
        PrintDiagnostics(diagnostics);
    CHECK(diagnostics.size() == 1 &&
          HasDiagnostic(diagnostics, Diagnostic::Severity::Warning,
                        "no-inertializer"));

    // Write, read, write again: the bytes are a pure function of the
    // program and the reading loses nothing.
    std::string error;
    std::vector<uint8_t> bytes;
    CHECK(WriteProgram(*compiled, &bytes, &error));
    uint32_t version = 0;
    CHECK(PeekFormatVersion(bytes.data(), bytes.size(), &version) &&
          version == kBrainFormatVersion);
    auto loaded = std::make_shared<Program>();
    const bool read = ReadProgram(bytes.data(), bytes.size(), loaded.get(), &error);
    if (!read)
        std::printf("ReadProgram: %s\n", error.c_str());
    CHECK(read);
    if (!read)
        return Finish("brainE2EPipeline");
    std::string where;
    CHECK_MSG(SamePrograms(*compiled, *loaded, &where),
              "the program read back differs in its %s", where.c_str());
    std::vector<uint8_t> again;
    CHECK(WriteProgram(*loaded, &again, &error));
    CHECK(again == bytes);
    CHECK(loaded->seed == 42 && loaded->states.size() == 3);

    // The C++ run, from the program as read back.
    auto cpp = CppRunner::Create(loaded, loaded->seed);
    CHECK(cpp);
    if (!cpp)
        return Finish("brainE2EPipeline");
    Trace cppTrace;
    RunScript(e, cpp.get(), 1, kLastTick, &cppTrace);
    CheckExampleRun(e, *loaded, cppTrace);
    CheckCppDetails(e, loaded);

    // The program as compiled, never serialized, runs identically.
    {
        auto direct = CppRunner::Create(compiled, compiled->seed);
        CHECK(direct);
        if (direct) {
            Trace trace;
            RunScript(e, direct.get(), 1, kLastTick, &trace);
            CHECK(SameTraces(cppTrace, trace, 1, kLastTick,
                             "compiled against read-back"));
        }
    }

    // The C API on the same bytes: the same host calls and the same
    // snapshot bytes on every tick.
    CheckCApiTables(e, *loaded, bytes);
    auto c = CRunner::Create(bytes, *loaded, loaded->seed);
    CHECK(c);
    if (!c)
        return Finish("brainE2EPipeline");
    CHECK(brain_program_seed(c->GetProgram()) == loaded->seed);
    Trace cTrace;
    RunScript(e, c.get(), 1, kLastTick, &cTrace);
    CHECK(SameTraces(cppTrace, cTrace, 1, kLastTick, "C++ against C"));
    CHECK(cpp->log.lines == c->log.lines);
    CHECK(!cTrace.snapshots[1].empty());
    for (uint32_t slot = 0; slot < loaded->slots.size(); ++slot)
        CHECK(cpp->GetSlot(slot) == c->GetSlot(slot));

    // Rollback through the C API: back to tick 10, the same inputs
    // again, and every later tick repeats bit for bit.
    {
        CHECK(c->Restore(cTrace.snapshots[10]));
        CHECK(c->GetTick() == 10);
        CHECK(c->GetActiveState(e.machine) == e.jumpState);
        CHECK(c->Snapshot() == cTrace.snapshots[10]);
        Trace replay;
        RunScript(e, c.get(), 11, kLastTick, &replay);
        CHECK(SameTraces(cTrace, replay, 11, kLastTick, "C rollback"));
        // And from the middle of the Land fade, where blends, layer
        // influence and the held rig writes are all in flight.
        CHECK(c->Restore(cTrace.snapshots[20]));
        Trace second;
        RunScript(e, c.get(), 21, kLastTick, &second);
        CHECK(SameTraces(cTrace, second, 21, kLastTick, "C rollback from 20"));
        // A C++ snapshot restores into the C instance and back: the two
        // are one format.
        CHECK(c->Restore(cppTrace.snapshots[33]));
        CHECK(cpp->Restore(cTrace.snapshots[33]));
        CHECK(c->Snapshot() == cpp->Snapshot());
    }

    return Finish("brainE2EPipeline");
}
