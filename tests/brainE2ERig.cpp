// The full loop against a real rigExec program: usdRig's tutorial
// rolling ball, baked to .rigexec by the ovRig stack and opened with
// rigExec::RigExecRuntimeReader. A brain authored the way the scene walk
// would author it (host inputs resolved by name, the rig pin from the
// reader's tables) drives the ball's Move control and reads the rig back
// through taps:
//
//     push input -> brain.Tick()        writes tx, ty through brain::RigHost
//                -> reader.Execute()    the rig evaluates
//                -> TapReader           op outputs -> brain.FeedTap
//
// The brain's Idle <-> Rolling machine is guarded by a tap slot, so its
// state depends on what the rig computed, one tick later. The same loop
// then runs through the C API, as an engine plugin would run it, and
// must repeat the C++ run bit for bit.
#include "cRunner.h"
#include "e2eSupport.h"
#include "exampleBrain.h"
#include "rigSupport.h"

#include "brainBinary/binary.h"
#include "brainRig/rigBinding.h"
#include "rigExecBuiltins/builtins.h"
#include "rigExecRuntime/runtime.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace e2e;

namespace {

const char kTx[] = "/BallAsset/Rig/Controls/Move.avars:tx";
const char kTy[] = "/BallAsset/Rig/Controls/Move.avars:ty";
const char kRootJoint[] = "/BallAsset/Rig/Joints/Root";
const double kDegrees = 180.0 / 3.14159265358979323846;

// The op outputs the test publishes; in this order they are the reader's
// op outputs 0 and 1.
const Publish kPublished[] = {
    {"DoubleMath", 0, "out", "roll"},               // std:Double
    {"ComposeSlot", 0, "posedMatrix", "movePosed"}, // std:Mat4f
};
enum : uint32_t { kRoll, kMovePosed, kPublishedCount };

const uint64_t kLastTick = 30;
const uint32_t kReleaseBlendTicks = 6; // 0.1 s at 60 Hz

bool
Near(double a, double b, double tolerance = 1e-5)
{
    return std::fabs(a - b) <= tolerance;
}

std::unique_ptr<rigExec::RigExecRuntimeReader>
OpenReader(const std::vector<uint8_t> &bytes)
{
    std::string error;
    auto reader = rigExec::RigExecRuntimeReader::Open(
        bytes.data(), bytes.size(), rigExec::RigExecBuiltinRegistrations(),
        &error);
    if (!reader)
        std::printf("open: %s\n", error.c_str());
    return reader;
}

/// Indices of the rig brain's parts.
struct RigBrain {
    BrainDesc desc;
    uint32_t player = 0;
    uint32_t move = 0, ballPos = 0, roll = 0, held = 0; // slots
    uint32_t chMove = 0;
    uint32_t tapBallPos = 0, tapRoll = 0;
    uint32_t machine = 0, idle = 0, rolling = 0;
    uint32_t started = 0; // event output
    uint32_t tx = 0, ty = 0; // rig host inputs
};

/// Authors the brain against \p reader as the scene walk would: host
/// inputs by name, counts and pin from the reader's tables. Without
/// \p withTaps the brain only drives the rig (for a rig that publishes
/// no op outputs).
bool
AuthorRigBrain(const rigExec::RigExecRuntimeReader &reader, bool withTaps,
               RigBrain *out)
{
    RigBrain r;
    size_t tx = 0, ty = 0;
    if (!reader.FindHostInput(kTx, &tx) || !reader.FindHostInput(kTy, &ty)) {
        std::printf("the rig has no Move.avars:tx / ty host inputs\n");
        return false;
    }
    r.tx = uint32_t(tx);
    r.ty = uint32_t(ty);
    const uint8_t txKind = uint8_t(reader.GetHostInputInfo(tx).kind);
    const uint8_t tyKind = uint8_t(reader.GetHostInputInfo(ty).kind);
    CHECK(txKind == kHostKindDouble && tyKind == kHostKindDouble);

    DescBuilder b;
    b.d.label = "BallDriver";
    b.d.tickRate = 60;
    b.d.seed = 1;
    const RigTable table = MakeRigTable(reader);
    b.d.rig = MakeRigPin(table);
    b.d.rigInputCount = uint32_t(reader.GetHostInputCount());
    b.d.rigOpOutputCount = uint32_t(reader.GetOpOutputCount());
    b.d.manipReleaseBlend = 0.1;

    r.player = b.Source("Player", SourceKind::Player, 0);
    r.move = b.Slot("move", ValueType::Float2);
    r.held = b.Slot("manip:held", ValueType::Bool);
    b.d.manipHeldSlot = r.held;
    r.chMove = b.Channel("Move", ValueType::Float2, r.move);
    b.d.channels[r.chMove].semantic = ChannelSemantic::Move;

    const uint32_t split = b.Node("Split", "vec.break2", {DescRef::Slot(r.move)});
    const uint32_t bindTx =
        b.RigBinding("MoveTx", DescRef::Node(split, 0), r.tx, txKind);
    const uint32_t bindTy =
        b.RigBinding("MoveTy", DescRef::Node(split, 1), r.ty, tyKind);
    b.d.outputs[bindTx].targetKind = TargetKind::HostInput;
    b.d.outputs[bindTy].targetKind = TargetKind::HostInput;

    if (withTaps) {
        size_t rollOutput = 0, posedOutput = 0;
        if (!reader.FindOpOutput("roll", &rollOutput) ||
            !reader.FindOpOutput("movePosed", &posedOutput)) {
            std::printf("the rig does not publish roll / movePosed\n");
            return false;
        }
        r.ballPos = b.Slot("ball:pos", ValueType::Float3);
        r.roll = b.Slot("ball:roll", ValueType::Float);
        r.tapBallPos = b.Tap("BallPos", uint32_t(posedOutput), ValueType::Float3,
                             r.ballPos);
        r.tapRoll = b.Tap("BallRoll", uint32_t(rollOutput), ValueType::Float,
                          r.roll);
        const uint32_t distance =
            b.Node("Distance", "vec.length3", {DescRef::Slot(r.ballPos)});
        const uint32_t away =
            b.Node("Away", "compare.greater",
                   {DescRef::Node(distance), DescRef::Const(Value::Float(0.5f))});
        const uint32_t home = b.Node("Home", "bool.not", {DescRef::Node(away)});
        r.machine = b.Machine("Main");
        r.idle = b.State("Idle", r.machine);
        r.rolling = b.State("Rolling", r.machine);
        b.Transition("Start", r.idle, r.rolling, DescRef::Node(away));
        b.Transition("Stop", r.rolling, r.idle, DescRef::Node(home));
        r.started = b.Event("StartedRolling", DescRef::Node(away),
                            {r.ballPos, r.roll});
    }
    r.desc = b.d;
    *out = r;
    return true;
}

/// Compiles \p desc and takes it through the .brainexec format.
/// \p fileBytes, when given, receives the file.
std::shared_ptr<const Program>
BuildProgram(const BrainDesc &desc, std::vector<uint8_t> *fileBytes = nullptr)
{
    std::vector<Diagnostic> diagnostics;
    const std::shared_ptr<const Program> compiled =
        CompileDesc(desc, &diagnostics);
    CHECK(compiled);
    if (!compiled)
        return nullptr;
    if (HasDiagnostic(diagnostics, Diagnostic::Severity::Warning, "unused-slot"))
        PrintDiagnostics(diagnostics);
    std::string error;
    std::vector<uint8_t> bytes;
    CHECK(WriteProgram(*compiled, &bytes, &error));
    auto loaded = std::make_shared<Program>();
    const bool read =
        ReadProgram(bytes.data(), bytes.size(), loaded.get(), &error);
    if (!read)
        std::printf("ReadProgram: %s\n", error.c_str());
    CHECK(read);
    if (fileBytes)
        *fileBytes = bytes;
    return read ? loaded : nullptr;
}

/// The Move the player pushes before tick \p tick; false for none.
///   ticks 3..9    moving, a different value every tick
///   tick 10..11   back at the origin
///   ticks 12..    (1, 0.25) held, while a drag of tx comes and goes
bool
MoveAt(uint64_t tick, Value *move)
{
    if (tick >= 3 && tick <= 9)
        *move = Value::Float2(1.5f + 0.25f * float(tick), 0.125f * float(tick));
    else if (tick == 10 || tick == 11)
        *move = Value::Float2(0, 0);
    else if (tick >= 12)
        *move = Value::Float2(1, 0.25f);
    else
        return false;
    return true;
}

const uint64_t kDragFirst = 16, kDragLast = 19; // held before these ticks
const float kDragValue = 7;

/// What one tick of the loop left behind.
struct TickRecord {
    std::vector<uint8_t> snapshot;
    std::vector<uint8_t> joints; // every joint pose matrix, bit for bit
    std::vector<std::pair<uint32_t, Value>> fed;
    Value ballPosSlot, rollSlot;
    uint32_t state = kNone;
    bool held = false;
    double rigX = 0, rigY = 0; // the Root joint's translation
    Value writtenTx;
    size_t events = 0;
};

/// Runs the whole loop on a fresh reader and a fresh brain. With
/// \p check, asserts the behaviour tick by tick.
bool
RunLoop(const std::vector<uint8_t> &rigBytes, bool check,
        std::vector<TickRecord> *records)
{
    auto reader = OpenReader(rigBytes);
    CHECK(reader);
    if (!reader)
        return false;
    RigBrain r;
    if (!AuthorRigBrain(*reader, true, &r))
        return false;
    const std::shared_ptr<const Program> program = BuildProgram(r.desc);
    if (!program)
        return false;

    std::string error;
    const bool pinned = CheckRigPin(*program, *reader, &error);
    if (!pinned)
        std::printf("CheckRigPin: %s\n", error.c_str());
    CHECK(pinned);

    HostLog log;
    log.Bind(*program);
    LogHost other(&log);
    RigHost host(reader.get(), &other);
    auto brain = Brain::Create(program, &host, program->seed, &error);
    auto taps = TapReader::Create(*program, *reader, &error);
    if (!brain || !taps)
        std::printf("create: %s\n", error.c_str());
    CHECK(brain && taps);
    if (!brain || !taps)
        return false;
    CHECK(taps->GetTapCount() == 2);

    std::vector<std::pair<uint32_t, Value>> fed;
    const auto evaluate = [&]() {
        const bool ran = reader->Execute(&error);
        if (!ran)
            std::printf("Execute: %s\n", error.c_str());
        CHECK(ran);
        // One value per tap: both outputs are single values.
        CHECK(taps->Read(&fed) == 2);
        for (const auto &entry : fed)
            CHECK(brain->FeedTap(entry.first, entry.second));
    };
    const auto tapValue = [&](uint32_t tap) {
        for (const auto &entry : fed)
            if (entry.first == tap)
                return entry.second;
        return Value();
    };

    // The rig as baked, before the brain's first tick.
    evaluate();
    Value previousPos = tapValue(r.tapBallPos);
    Value previousRoll = tapValue(r.tapRoll);
    if (check) {
        CHECK(previousPos == Value::Float3(0, 0, 0));
        CHECK(Near(previousRoll.f[0], 0));
    }

    records->assign(kLastTick + 1, TickRecord());
    uint32_t previousState = r.idle;
    uint64_t firstMoved = 0, enteredRolling = 0;
    for (uint64_t tick = 1; tick <= kLastTick; ++tick) {
        Value move = Value::Zero(ValueType::Float2);
        const bool pushed = MoveAt(tick, &move);
        if (pushed)
            CHECK(brain->PushInput(r.chMove, r.player, move));
        if (tick >= kDragFirst && tick <= kDragLast)
            CHECK(brain->PushDrag(r.tx, Value::Float(kDragValue), true));
        if (tick == kDragLast + 1)
            CHECK(brain->PushDrag(r.tx, Value(), false));

        const size_t commits = host.GetCommitCount();
        brain->Tick();
        CHECK(host.GetFailureCount() == 0);
        if (host.GetFailureCount())
            std::printf("rig write: %s\n", host.GetLastError().c_str());
        // The bindings are always on: every tick commits once.
        CHECK(host.GetCommitCount() == commits + 1);

        TickRecord &record = (*records)[tick];
        record.ballPosSlot = brain->GetSlot(r.ballPos);
        record.rollSlot = brain->GetSlot(r.roll);
        record.state = brain->GetActiveState(r.machine);
        record.held = brain->GetSlot(r.held).i != 0;
        CHECK(brain->GetLastRigWrite(r.tx, &record.writtenTx));

        evaluate();
        record.fed = fed;
        record.snapshot.resize(brain->Snapshot(nullptr, 0));
        brain->Snapshot(record.snapshot.data(), record.snapshot.size());
        bool sawRoot = false;
        for (const auto &joint : reader->GetJointPoseMatrices()) {
            const uint8_t *bytes =
                reinterpret_cast<const uint8_t *>(&joint.matrix._mtx);
            record.joints.insert(record.joints.end(), bytes,
                                 bytes + sizeof(joint.matrix._mtx));
            if (joint.path == kRootJoint) {
                sawRoot = true;
                record.rigX = double(joint.matrix._mtx[3][0]);
                record.rigY = double(joint.matrix._mtx[3][1]);
            }
        }
        CHECK(sawRoot);
        record.events = log.lines.size();

        if (check) {
            // The tap slots hold the rig's PREVIOUS evaluation: what was
            // fed after the Execute that followed the last tick.
            CHECK_MSG(record.ballPosSlot == previousPos,
                      "tick %llu: the tap slot is not the previous evaluation",
                      (unsigned long long)tick);
            CHECK(record.rollSlot == previousRoll);

            // What the brain wrote this tick and what the rig made of it.
            const bool dragged = tick >= kDragFirst && tick <= kDragLast;
            float wantTx = move.f[0];
            if (dragged) {
                wantTx = kDragValue;
            } else if (tick > kDragLast &&
                       tick < kDragLast + 1 + kReleaseBlendTicks) {
                // Released before tick kDragLast + 1: that tick and the
                // next four write lerp(dragged, brain, k / 6); the sixth
                // writes the brain's own value.
                const uint32_t k = uint32_t(tick - kDragLast);
                wantTx = kDragValue + (move.f[0] - kDragValue) *
                                          (float(k) / float(kReleaseBlendTicks));
            }
            CHECK_MSG(record.writtenTx == Value::Float(wantTx),
                      "tick %llu: tx written %.9g, expected %.9g",
                      (unsigned long long)tick, double(record.writtenTx.f[0]),
                      double(wantTx));
            // The rig follows: the Root joint and the Move control's
            // posed matrix sit at the written translation, and the ball
            // has rolled by its travel (one radian per unit of radius,
            // published in degrees).
            CHECK_MSG(Near(record.rigX, wantTx) && Near(record.rigY, move.f[1]),
                      "tick %llu: the rig is at (%.9g, %.9g), expected "
                      "(%.9g, %.9g)", (unsigned long long)tick, record.rigX,
                      record.rigY, double(wantTx), double(move.f[1]));
            const Value pos = tapValue(r.tapBallPos);
            CHECK(pos.type == ValueType::Float3);
            CHECK(Near(pos.f[0], wantTx) && Near(pos.f[1], move.f[1]) &&
                  Near(pos.f[2], 0));
            CHECK(Near(tapValue(r.tapRoll).f[0], -double(wantTx) * kDegrees,
                       1e-3));
            // The brain sees only the held flag of a drag, at the end of
            // the tick that sampled it.
            CHECK(record.held == dragged);

            // The machine reads the tap slot, so it follows the rig one
            // tick late.
            const float seen = std::sqrt(previousPos.f[0] * previousPos.f[0] +
                                         previousPos.f[1] * previousPos.f[1] +
                                         previousPos.f[2] * previousPos.f[2]);
            CHECK_MSG(record.state == (seen > 0.5f ? r.rolling : r.idle),
                      "tick %llu: state %u", (unsigned long long)tick,
                      record.state);
            if (!firstMoved && (record.rigX != 0 || record.rigY != 0))
                firstMoved = tick;
            if (!enteredRolling && record.state == r.rolling)
                enteredRolling = tick;
            // The StartedRolling event goes through RigHost to the other
            // host, with the tap slots as payload.
            const bool starts =
                record.state == r.rolling && previousState == r.idle;
            const std::string eventLine =
                "event " + std::to_string(r.started) + " " +
                ValueText(record.ballPosSlot) + " " + ValueText(record.rollSlot);
            // Only events: a drag's release is logged too (RigHost
            // forwards it to the other host).
            const size_t before = (*records)[tick - 1].events;
            size_t events = 0;
            std::string lastEvent;
            for (size_t k = before; k < log.lines.size(); ++k)
                if (log.lines[k].compare(0, 6, "event ") == 0) {
                    ++events;
                    lastEvent = log.lines[k];
                }
            CHECK(events == (starts ? 1u : 0u));
            if (starts && events)
                CHECK(lastEvent == eventLine);
        }
        previousPos = tapValue(r.tapBallPos);
        previousRoll = tapValue(r.tapRoll);
        previousState = record.state;
    }
    if (check) {
        // The rig first moves on tick 3 (the first push); the brain's
        // machine enters Rolling exactly one tick later, and goes back
        // to Idle one tick after the rig is home again (tick 10).
        CHECK(firstMoved == 3);
        CHECK(enteredRolling == firstMoved + 1);
        CHECK((*records)[10].state == r.rolling && (*records)[10].rigX == 0);
        CHECK((*records)[11].state == r.idle);
        CHECK((*records)[13].state == r.rolling);
        // The drag: held, the rig is where the animator put it, not
        // where the brain wants it; released, it is back on the brain's
        // value after the release blend and stays there.
        CHECK(Near((*records)[kDragFirst].rigX, kDragValue));
        CHECK(Near((*records)[kDragLast].rigX, kDragValue));
        CHECK((*records)[kDragLast + 1].rigX < kDragValue &&
              (*records)[kDragLast + 1].rigX > 1);
        for (uint64_t tick = kDragLast + 2;
             tick <= kDragLast + kReleaseBlendTicks; ++tick)
            CHECK((*records)[tick].rigX < (*records)[tick - 1].rigX);
        for (uint64_t tick = kDragLast + kReleaseBlendTicks; tick <= kLastTick;
             ++tick)
            CHECK((*records)[tick].rigX == 1.0);
        CHECK(program->manipReleaseBlendTicks == kReleaseBlendTicks);
    }
    return true;
}

/// The joint pose matrices of \p reader as bytes.
std::vector<uint8_t>
JointBytes(const rigExec::RigExecRuntimeReader &reader)
{
    std::vector<uint8_t> all;
    for (const auto &joint : reader.GetJointPoseMatrices()) {
        const uint8_t *bytes =
            reinterpret_cast<const uint8_t *>(&joint.matrix._mtx);
        all.insert(all.end(), bytes, bytes + sizeof(joint.matrix._mtx));
    }
    return all;
}

/// The loop as an engine plugin runs it: the brain behind the C API,
/// its rig callbacks writing into the reader, the taps fed with
/// brain_feed_tap, the rig pin checked with the C functions. Fills
/// snapshots and joint poses only.
bool
RunLoopThroughC(const std::vector<uint8_t> &rigBytes,
                std::vector<TickRecord> *records)
{
    auto reader = OpenReader(rigBytes);
    CHECK(reader);
    if (!reader)
        return false;
    RigBrain r;
    if (!AuthorRigBrain(*reader, true, &r))
        return false;
    std::vector<uint8_t> brainBytes;
    const std::shared_ptr<const Program> program =
        BuildProgram(r.desc, &brainBytes);
    if (!program)
        return false;

    char *cError = nullptr;
    brain_program *cProgram =
        brain_load(brainBytes.data(), brainBytes.size(), &cError);
    CHECK(cProgram && !cError);
    if (!cProgram) {
        brain_free_string(cError);
        return false;
    }

    // The importer's check: the rig's tables hashed through the C API
    // must be the hash the program was pinned to by brainRig.
    {
        const RigTable table = MakeRigTable(*reader);
        std::vector<const char *> inputNames, outputNames;
        std::vector<uint8_t> inputKinds;
        for (const RigTable::Input &input : table.inputs) {
            inputNames.push_back(input.name.c_str());
            inputKinds.push_back(input.hostKind);
        }
        for (const std::string &name : table.opOutputs)
            outputNames.push_back(name.c_str());
        const uint64_t hash =
            brain_hash_rig_table(inputNames.data(), inputKinds.data(),
                                 inputNames.size(), outputNames.data(),
                                 outputNames.size());
        CHECK(hash == HashRigTable(table));
        CHECK(hash == brain_program_rig_hash(cProgram));
        const RigPin pin = MakeRigPin(table);
        CHECK(brain_program_rigexec_format(cProgram) == pin.rigexecFormatVersion);
        CHECK(brain_program_registry_abi(cProgram) == pin.registryAbiVersion);
        CHECK(brain_program_check_rig(cProgram, hash, pin.rigexecFormatVersion,
                                      pin.registryAbiVersion, &cError) == 1);
        CHECK(!cError);
        // One op output fewer is another rig.
        const uint64_t other =
            brain_hash_rig_table(inputNames.data(), inputKinds.data(),
                                 inputNames.size(), outputNames.data(),
                                 outputNames.size() - 1);
        CHECK(brain_program_check_rig(cProgram, other, pin.rigexecFormatVersion,
                                      pin.registryAbiVersion, &cError) == 0);
        CHECK(cError && Contains(cError, "recompile"));
        brain_free_string(cError);
        // The tap bridge binds by the indices the program lists.
        CHECK(brain_program_tap_count(cProgram) == 2);
        size_t posed = 0;
        CHECK(reader->FindOpOutput("movePosed", &posed));
        CHECK(brain_program_tap_rig_output(cProgram, r.tapBallPos) == posed);
        CHECK(brain_program_tap_type(cProgram, r.tapBallPos) == BRAIN_FLOAT3);
        CHECK(brain_program_tap_type(cProgram, r.tapRoll) == BRAIN_FLOAT);
    }

    // The engine's callbacks: rig writes go to the reader through
    // brainRig's RigHost, events to a log.
    struct Engine {
        RigHost *rig;
        HostLog *log;
    };
    HostLog log;
    log.Bind(*program);
    RigHost rigHost(reader.get());
    Engine engine{&rigHost, &log};
    brain_host host;
    std::memset(&host, 0, sizeof(host));
    host.struct_size = sizeof(host);
    host.ctx = &engine;
    host.set_rig_input = [](void *ctx, uint32_t input, uint8_t hostKind,
                            const void *value) -> int {
        return static_cast<Engine *>(ctx)->rig->SetRigInput(input, hostKind,
                                                            value);
    };
    host.reset_rig_input = [](void *ctx, uint32_t input) -> int {
        return static_cast<Engine *>(ctx)->rig->ResetRigInput(input);
    };
    host.commit_rig_inputs = [](void *ctx) {
        static_cast<Engine *>(ctx)->rig->CommitRigInputs();
    };
    host.emit_event = [](void *ctx, uint32_t event, uint8_t phase,
                         const brain_value *payload, size_t payloadCount) {
        cHost::EmitEvent(static_cast<Engine *>(ctx)->log, event, phase, payload,
                         payloadCount);
    };
    // RigHost forwards a drag's release to its other host: so does this.
    host.drag_released = [](void *ctx, uint32_t rigInput, const brain_value *value,
                            uint8_t commit) {
        cHost::DragReleased(static_cast<Engine *>(ctx)->log, rigInput, value, commit);
    };
    brain_instance *brain =
        brain_create(cProgram, &host, brain_program_seed(cProgram), &cError);
    std::string error;
    auto taps = TapReader::Create(*program, *reader, &error);
    CHECK(brain && taps);
    if (!brain || !taps) {
        brain_free_string(cError);
        brain_destroy(brain);
        brain_program_free(cProgram);
        return false;
    }

    const auto evaluate = [&]() {
        CHECK(reader->Execute(&error));
        taps->Visit([&](uint32_t tap, const Value &value) {
            const brain_value v = ToC(value);
            CHECK(brain_feed_tap(brain, tap, &v));
        });
    };
    evaluate();
    records->assign(kLastTick + 1, TickRecord());
    for (uint64_t tick = 1; tick <= kLastTick; ++tick) {
        Value move = Value::Zero(ValueType::Float2);
        if (MoveAt(tick, &move)) {
            const brain_value v = ToC(move);
            CHECK(brain_push_input_from(brain, r.chMove, r.player, &v));
        }
        if (tick >= kDragFirst && tick <= kDragLast) {
            const brain_value v = ToC(Value::Float(kDragValue));
            CHECK(brain_push_drag(brain, r.tx, &v, 1));
        }
        if (tick == kDragLast + 1)
            CHECK(brain_push_drag(brain, r.tx, nullptr, 0));
        brain_tick(brain);
        CHECK(rigHost.GetFailureCount() == 0);
        evaluate();
        TickRecord &record = (*records)[tick];
        record.snapshot.resize(brain_snapshot(brain, nullptr, 0));
        brain_snapshot(brain, record.snapshot.data(), record.snapshot.size());
        record.joints = JointBytes(*reader);
        record.state = brain_get_active_state(brain, r.machine);
        record.events = log.lines.size();
    }
    CHECK(rigHost.GetCommitCount() == kLastTick);
    brain_destroy(brain);
    brain_program_free(cProgram);
    return true;
}

/// Brain values written to a real rig input of every kind the rig has:
/// what brainRuntime sends for a host kind is what rigExec takes for it.
void
TestHostKinds(const std::vector<uint8_t> &rigBytes)
{
    auto reader = OpenReader(rigBytes);
    CHECK(reader);
    if (!reader)
        return;
    struct Use {
        uint8_t hostKind;
        Value value;
        const char *preferred; // an input known to take a free value
    };
    const Use uses[] = {
        {kHostKindDouble, Value::Float(1.25f),
         "/BallAsset/Rig/Controls/Move.avars:tx"},
        {kHostKindFloat, Value::Float(0.5f),
         "/BallAsset/Rig/Movers/RollFromTravelX.inputs:value"},
        {kHostKindBool, Value::Bool(false),
         "/BallAsset/Rig/Movers/RollFromTravelX.inputs:enabled"},
        {kHostKindMatrix4d, Value::Float3(1, 2, 3),
         "/BallAsset/Rig/Controls/Move.parent:space"},
        {kHostKindMatrix4d, Value::Quatf(0, 0, 0.70710678f, 0.70710678f),
         "/BallAsset/Rig/Controls/Move.default:space"},
        {kHostKindVec3d, Value::Float3(1, 1, -1),
         "/BallAsset/Rig/Controls/Move.avars:rotationSign"},
    };
    DescBuilder b;
    b.d.label = "HostKinds";
    b.d.rig = MakeRigPin(MakeRigTable(*reader));
    b.d.rigInputCount = uint32_t(reader->GetHostInputCount());
    b.d.rigOpOutputCount = uint32_t(reader->GetOpOutputCount());
    std::vector<uint32_t> inputs;
    for (const Use &use : uses) {
        size_t input = reader->GetHostInputCount();
        if (!reader->FindHostInput(use.preferred, &input) ||
            uint8_t(reader->GetHostInputInfo(input).kind) != use.hostKind) {
            // Another bake: the first input of the kind.
            for (input = 0; input < reader->GetHostInputCount(); ++input)
                if (uint8_t(reader->GetHostInputInfo(input).kind) == use.hostKind)
                    break;
        }
        if (input >= reader->GetHostInputCount()) {
            std::printf("the rig has no host input of kind %s\n",
                        HostKindName(use.hostKind));
            continue;
        }
        CHECK(CanWriteHostKind(use.value.type, use.hostKind));
        b.RigBinding(std::string("to:") + reader->GetHostInputInfo(input).name,
                     DescRef::Const(use.value), uint32_t(input), use.hostKind);
        inputs.push_back(uint32_t(input));
    }
    CHECK(inputs.size() >= 5);
    const std::shared_ptr<const Program> program = BuildProgram(b.d);
    if (!program)
        return;
    std::string error;
    CHECK(CheckRigPin(*program, *reader, &error));
    RigHost host(reader.get());
    auto brain = Brain::Create(program, &host, &error);
    CHECK(brain);
    if (!brain)
        return;
    for (int tick = 0; tick < 3; ++tick) {
        brain->Tick();
        if (host.GetFailureCount())
            std::printf("rig write refused: %s\n", host.GetLastError().c_str());
        CHECK(host.GetFailureCount() == 0);
        const bool ran = reader->Execute(&error);
        if (!ran)
            std::printf("Execute: %s\n", error.c_str());
        CHECK(ran);
    }
    CHECK(host.GetCommitCount() == 3);
    for (uint32_t input : inputs)
        CHECK(brain->GetLastRigWrite(input, nullptr));
}

/// A rollback against the real rig. The brain here writes ty only while
/// Rolling, so in a run that stays Idle the rig keeps its authored ty.
/// One run stays Idle throughout. The other mispredicts: for a few ticks
/// it is pushed far away, the rig moves, the taps report it, the machine
/// goes Rolling and ty is set; a drag grabs a third input too. Then it
/// restores the snapshot of the tick before the misprediction and
/// replays the real inputs. From the first replayed tick on, the joint
/// poses the reader computes must be the straight run's, bit for bit:
/// the inputs the abandoned ticks set are handed back to the rig.
void
TestRollbackAgainstTheRig(const std::vector<uint8_t> &rigBytes)
{
    const uint64_t kFrom = 8, kWrong = 6, kLast = 24;
    struct Loop {
        std::unique_ptr<rigExec::RigExecRuntimeReader> reader;
        RigBrain r;
        std::unique_ptr<RigHost> host;
        std::unique_ptr<Brain> brain;
        std::unique_ptr<TapReader> taps;
        uint32_t spare = kNone; // a double host input the brain never writes

        bool
        Open(const std::vector<uint8_t> &bytes)
        {
            reader = OpenReader(bytes);
            if (!reader || !AuthorRigBrain(*reader, true, &r))
                return false;
            // MoveTy (output 1) belongs to Rolling.
            r.desc.states[r.rolling].onUpdate.push_back(1);
            for (size_t i = 0; i < reader->GetHostInputCount(); ++i)
                if (uint32_t(i) != r.tx && uint32_t(i) != r.ty &&
                    uint8_t(reader->GetHostInputInfo(i).kind) == kHostKindDouble) {
                    spare = uint32_t(i);
                    break;
                }
            const std::shared_ptr<const Program> program = BuildProgram(r.desc);
            if (!program)
                return false;
            std::string error;
            host = std::make_unique<RigHost>(reader.get());
            brain = Brain::Create(program, host.get(), program->seed, &error);
            taps = TapReader::Create(*program, *reader, &error);
            if (!brain || !taps)
                std::printf("create: %s\n", error.c_str());
            return brain && taps && Evaluate();
        }

        /// The rig evaluates and its op outputs become tap feeds.
        bool
        Evaluate()
        {
            std::string error;
            if (!reader->Execute(&error)) {
                std::printf("Execute: %s\n", error.c_str());
                return false;
            }
            std::vector<std::pair<uint32_t, Value>> fed;
            taps->Read(&fed);
            for (const auto &entry : fed)
                brain->FeedTap(entry.first, entry.second);
            return true;
        }

        /// One step. The real input is a small nudge that never leaves
        /// the Idle radius; the mispredicted one runs far away and drags.
        void
        Step(uint64_t tick, bool mispredicted)
        {
            const Value move = mispredicted
                                   ? Value::Float2(3 + float(tick), 2)
                                   : Value::Float2(0.03125f * float(tick % 4), 0);
            CHECK(brain->PushInput(r.chMove, r.player, move));
            if (mispredicted && spare != kNone)
                CHECK(brain->PushDrag(spare, Value::Float(0.5f), true));
            brain->Tick();
            CHECK(host->GetFailureCount() == 0);
            CHECK(Evaluate());
        }

        std::vector<uint8_t>
        Snapshot() const
        {
            std::vector<uint8_t> bytes(brain->Snapshot(nullptr, 0));
            brain->Snapshot(bytes.data(), bytes.size());
            return bytes;
        }
    };

    Loop truth, roll;
    CHECK(truth.Open(rigBytes) && roll.Open(rigBytes));
    if (!truth.brain || !roll.brain)
        return;
    CHECK(truth.spare != kNone);

    std::vector<std::vector<uint8_t>> joints(kLast + 1), snapshots(kLast + 1);
    for (uint64_t tick = 1; tick <= kLast; ++tick) {
        truth.Step(tick, false);
        CHECK(truth.brain->GetActiveState(truth.r.machine) == truth.r.idle);
        CHECK(!truth.brain->GetLastRigWrite(truth.r.ty, nullptr));
        joints[tick] = JointBytes(*truth.reader);
        snapshots[tick] = truth.Snapshot();
    }

    for (uint64_t tick = 1; tick <= kFrom; ++tick)
        roll.Step(tick, false);
    const std::vector<uint8_t> snapshot = roll.Snapshot();
    CHECK(snapshot == snapshots[kFrom]);
    CHECK(JointBytes(*roll.reader) == joints[kFrom]);
    for (uint64_t tick = kFrom + 1; tick <= kFrom + kWrong; ++tick)
        roll.Step(tick, true);
    // The mispredicted future really went somewhere else.
    CHECK(roll.brain->GetActiveState(roll.r.machine) == roll.r.rolling);
    CHECK(roll.brain->GetLastRigWrite(roll.r.ty, nullptr));
    CHECK(roll.brain->GetLastRigWrite(roll.spare, nullptr));
    const std::vector<uint8_t> abandoned = JointBytes(*roll.reader);
    CHECK(abandoned != joints[kFrom] && abandoned != joints[kFrom + kWrong]);

    const size_t commits = roll.host->GetCommitCount();
    CHECK(roll.brain->Restore(snapshot.data(), snapshot.size()));
    // Restore writes nothing to the rig; it queues ty and the dragged
    // input, which the straight run never set. tx is set in both states
    // and is simply rewritten.
    CHECK(roll.host->GetCommitCount() == commits);
    std::vector<uint32_t> expected{roll.r.ty, roll.spare};
    std::sort(expected.begin(), expected.end());
    CHECK(roll.brain->GetPendingRigResets() == expected);

    for (uint64_t tick = kFrom + 1; tick <= kLast; ++tick) {
        roll.Step(tick, false);
        CHECK_MSG(JointBytes(*roll.reader) == joints[tick],
                  "tick %llu: the joint poses after the rollback are not the "
                  "straight run's", (unsigned long long)tick);
        CHECK_MSG(roll.Snapshot() == snapshots[tick],
                  "tick %llu: the brain's state after the rollback differs",
                  (unsigned long long)tick);
    }
    CHECK(roll.brain->GetPendingRigResets().empty());
    CHECK(roll.host->GetFailureCount() == 0);
    CHECK(roll.brain->GetActiveState(roll.r.machine) == roll.r.idle);

    // A host that evaluates the rig before its next tick hands the
    // queued inputs back itself, and gets the snapshot tick's poses.
    for (uint64_t tick = kLast + 1; tick <= kLast + kWrong; ++tick)
        roll.Step(tick, true);
    const std::vector<uint8_t> atLast = snapshots[kLast];
    CHECK(roll.brain->Restore(atLast.data(), atLast.size()));
    const std::vector<uint32_t> queued = roll.brain->GetPendingRigResets();
    CHECK(queued == expected);
    for (uint32_t input : queued)
        CHECK(roll.host->ResetRigInput(input));
    // tx is held by both states; the host re-sends what the brain holds.
    Value tx;
    CHECK(roll.brain->GetLastRigWrite(roll.r.tx, &tx));
    const double txValue = double(tx.f[0]);
    CHECK(roll.host->SetRigInput(roll.r.tx, kHostKindDouble, &txValue));
    roll.host->CommitRigInputs();
    std::string error;
    CHECK(roll.reader->Execute(&error));
    CHECK(JointBytes(*roll.reader) == joints[kLast]);
}

void
TestRigLoop(const std::vector<uint8_t> &baked)
{
    std::string error;
    std::vector<uint8_t> published = baked;
    const bool ok =
        PublishOpOutputs(&published, kPublished, kPublishedCount, &error);
    if (!ok)
        std::printf("publish: %s\n", error.c_str());
    CHECK(ok);
    if (!ok)
        return;

    std::vector<TickRecord> first, second;
    if (!RunLoop(published, true, &first))
        return;

    // Deterministic end to end: a second run from a fresh reader and a
    // fresh brain repeats every snapshot, every tap value and every
    // joint pose matrix bit for bit.
    CHECK(RunLoop(published, false, &second));
    CHECK(first.size() == second.size());
    for (uint64_t tick = 1; tick < first.size() && tick < second.size(); ++tick) {
        CHECK(!first[tick].snapshot.empty() && !first[tick].joints.empty());
        CHECK_MSG(first[tick].snapshot == second[tick].snapshot,
                  "tick %llu: snapshots differ between runs",
                  (unsigned long long)tick);
        CHECK_MSG(first[tick].joints == second[tick].joints,
                  "tick %llu: joint poses differ between runs",
                  (unsigned long long)tick);
        CHECK(first[tick].fed == second[tick].fed);
    }

    // The same loop with the brain behind the C API.
    std::vector<TickRecord> throughC;
    CHECK(RunLoopThroughC(published, &throughC));
    CHECK(first.size() == throughC.size());
    for (uint64_t tick = 1; tick < first.size() && tick < throughC.size();
         ++tick) {
        CHECK_MSG(first[tick].snapshot == throughC[tick].snapshot,
                  "tick %llu: the C API run's snapshot differs",
                  (unsigned long long)tick);
        CHECK_MSG(first[tick].joints == throughC[tick].joints,
                  "tick %llu: the C API run's joint poses differ",
                  (unsigned long long)tick);
        CHECK(first[tick].state == throughC[tick].state);
        CHECK(first[tick].events == throughC[tick].events);
    }

    TestHostKinds(published);
    TestRollbackAgainstTheRig(published);

    // A brain compiled against another rig table is refused. The file as
    // baked publishes no op outputs, so its table differs.
    {
        auto plain = OpenReader(baked);
        auto reader = OpenReader(published);
        CHECK(plain && reader);
        if (plain && reader) {
            CHECK(plain->GetOpOutputCount() == 0);
            CHECK(reader->GetOpOutputCount() == kPublishedCount);
            RigBrain driver;
            CHECK(AuthorRigBrain(*plain, false, &driver));
            const std::shared_ptr<const Program> program =
                BuildProgram(driver.desc);
            CHECK(program);
            if (program) {
                CHECK(CheckRigPin(*program, *plain, &error));
                error.clear();
                CHECK(!CheckRigPin(*program, *reader, &error));
                CHECK(Contains(error, "recompile"));
                // The pin is checked by hash: the brain_c form of the
                // check agrees with brainRig's.
                CHECK(program->rig.tableHash ==
                      HashRigTable(MakeRigTable(*plain)));
                CHECK(program->rig.tableHash !=
                      HashRigTable(MakeRigTable(*reader)));
            }
            // The other way round too, and a tap past the plain rig's
            // outputs cannot be bound.
            RigBrain full;
            CHECK(AuthorRigBrain(*reader, true, &full));
            const std::shared_ptr<const Program> fullProgram =
                BuildProgram(full.desc);
            CHECK(fullProgram);
            if (fullProgram) {
                CHECK(CheckRigPin(*fullProgram, *reader, &error));
                error.clear();
                CHECK(!CheckRigPin(*fullProgram, *plain, &error));
                CHECK(Contains(error, "recompile"));
                error.clear();
                CHECK(!TapReader::Create(*fullProgram, *plain, &error));
                CHECK(!error.empty());
            }
        }
    }
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc != 2) {
        std::printf("expected the tutorial_rolling_ball.rigexec fixture\n");
        return 2;
    }
    std::vector<uint8_t> bytes;
    if (!LoadFile(argv[1], &bytes))
        return 1;
    std::string error;
    if (!rigExec::RigExecEnsureBuiltinRegistry(&error)) {
        std::printf("op registry: %s\n", error.c_str());
        return 1;
    }
    TestRigLoop(bytes);
    return Finish("brainE2ERig");
}
