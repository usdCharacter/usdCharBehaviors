// A real rig driven the way a brain drives it. The fixture is usdRig's
// tutorial rolling ball, baked to .rigexec by the ovRig stack: 269 host
// inputs, 282 op nodes, no published op outputs. The bake publishes none,
// so this test publishes outputs of op nodes the file already runs by
// adding OpGraph.outputs entries through the USD-free wire API
// (RigExecFormatOpen, RigExecFormatWrite); the nodes, their inputs and the
// schedule are untouched. Then, with rigExec::RigExecRuntimeReader:
//
//   - the reader's host inputs and op outputs become a RigTable, and its
//     pin passes CheckRigPin while any other pin is refused;
//   - RigHost::SetRigInput + CommitRigInputs write the Move control's
//     avars, reader.Execute() evaluates, and TapReader reads op outputs
//     that reflect what was written (the roll the rig derives from the
//     travel, the control's posed matrix, joint frames, the extent);
//   - every conversion the fixture's types allow, and the refusals;
//   - a tick's writes and tap reads allocate nothing.
#include "brainRig/rigBinding.h"

#include "brainBinary/binary.h"
#include "rigExec/api/registry.h"
#include "rigExecBinary/format.h"
#include "rigExecBuiltins/builtins.h"
#include "rigExecRuntime/runtime.h"
#include "rigExecStdTypes/stdTypes.h"

#include "rigTestSupport.h"

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <new>
#include <string>
#include <vector>

using namespace brain;
using brainRigTest::AddTap;
using brainRigTest::Contains;
using brainRigTest::Near;

// Counts heap allocations, for the no-allocation checks. Over-aligned
// allocations keep the default operators.
static std::atomic<size_t> allocations{0};

void *
operator new(size_t size)
{
    ++allocations;
    if (void *p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}

void *
operator new[](size_t size)
{
    return operator new(size);
}

void *
operator new(size_t size, const std::nothrow_t &) noexcept
{
    ++allocations;
    return std::malloc(size ? size : 1);
}

void *
operator new[](size_t size, const std::nothrow_t &) noexcept
{
    ++allocations;
    return std::malloc(size ? size : 1);
}

void
operator delete(void *p) noexcept
{
    std::free(p);
}

void
operator delete(void *p, const std::nothrow_t &) noexcept
{
    std::free(p);
}

void
operator delete[](void *p, const std::nothrow_t &) noexcept
{
    std::free(p);
}

void
operator delete[](void *p) noexcept
{
    std::free(p);
}

void
operator delete(void *p, size_t) noexcept
{
    std::free(p);
}

void
operator delete[](void *p, size_t) noexcept
{
    std::free(p);
}

namespace {

const char kTx[] = "/BallAsset/Rig/Controls/Move.avars:tx";
const char kTy[] = "/BallAsset/Rig/Controls/Move.avars:ty";
const char kRootJoint[] = "/BallAsset/Rig/Joints/Root";
const double kDegrees = 180.0 / 3.14159265358979323846;

/// An op node output to publish: the \p occurrence-th node of op \p op,
/// its output port \p port, under \p name.
struct Publish {
    const char *op;
    int occurrence;
    const char *port;
    const char *name;
};

// In this order they are the reader's op outputs 0 to 8.
const Publish kPublished[] = {
    {"DoubleMath", 0, "out", "roll"},                    // std:Double
    {"ComposeSlot", 0, "posedMatrix", "movePosed"},      // std:Mat4f
    {"ComposeSlot", 0, "base", "moveBase"},              // rig:PointFrame
    {"ComposeSlot", 2, "posedMatrix", "rollPosed"},      // std:Mat4f
    {"FkChain", 0, "out", "jointFrames"},                // rig:PointFrameArray
    {"RecomputeExtent", 0, "out", "extent"},             // std:Vec3fArray
    {"ProviderSelect", 0, "selected", "selected"},       // std:Int
    {"ProviderSelect", 0, "authoritativeOut", "authoritative"}, // std:Bool
    {"StaticWeights", 0, "out", "weights"},              // rig:PointWeights
};
enum : uint32_t {
    kRoll,
    kMovePosed,
    kMoveBase,
    kRollPosed,
    kJointFrames,
    kExtent,
    kSelected,
    kAuthoritative,
    kWeights,
    kPublishedCount
};

/// Rewrites \p bytes so the file publishes \p publish. False with the
/// reason when the file has no such node or port.
bool
PublishOpOutputs(std::vector<uint8_t> *bytes, const Publish *publish,
                 size_t count, std::string *error)
{
    using namespace rigExec;
    std::unique_ptr<fb::RigExecWireFile> file;
    if (!RigExecFormatOpen(bytes->data(), bytes->size(), &file, error))
        return false;
    if (!file->opGraph || !file->manifest) {
        *error = "the file has no op graph";
        return false;
    }
    const RigExecRegistry &registry = RigExecRegistry::Get();
    fb::RigExecWireOpGraph &graph = *file->opGraph;
    fb::RigExecWireManifest &manifest = *file->manifest;
    // The registered op a file's core op entry names.
    const auto registered =
        [&](const fb::RigExecWireManifestEntry &entry) -> const RigExecRegisteredOp * {
        for (size_t i = 0; i < registry.OpCount(); ++i) {
            const RigExecOpDesc &desc = *registry.OpAt(uint32_t(i)).desc;
            if (entry.name == desc.name && entry.nameSpace == desc.nameSpace)
                return &registry.OpAt(uint32_t(i));
        }
        return nullptr;
    };
    // The file's core type index of a registered type, added when the
    // file does not list it yet.
    const auto coreType = [&](uint32_t type) {
        const RigExecTypeDesc &desc = *registry.TypeAt(type).desc;
        for (size_t i = 0; i < manifest.coreTypes.size(); ++i)
            if (manifest.coreTypes[i]->name == desc.name &&
                manifest.coreTypes[i]->nameSpace == desc.nameSpace)
                return uint32_t(i);
        auto entry = std::make_unique<fb::RigExecWireManifestEntry>();
        entry->nameSpace = desc.nameSpace;
        entry->name = desc.name;
        entry->version = desc.major;
        manifest.coreTypes.push_back(std::move(entry));
        return uint32_t(manifest.coreTypes.size() - 1);
    };
    for (size_t k = 0; k < count; ++k) {
        const Publish &want = publish[k];
        bool found = false;
        int seen = 0;
        for (size_t n = 0; n < graph.nodes.size() && !found; ++n) {
            const auto &entry = *manifest.coreOps[graph.nodes[n]->op];
            if (entry.name != want.op || seen++ != want.occurrence)
                continue;
            const RigExecRegisteredOp *op = registered(entry);
            if (!op)
                break;
            for (size_t p = 0; p < op->portTypes.size(); ++p) {
                const RigExecPortDesc &port = op->desc->ports[p];
                if (!(port.flags & kRigExecPortOutput) ||
                    std::string(port.name) != want.port)
                    continue;
                auto output = std::make_unique<fb::RigExecWireOpGraphOutput>();
                output->node = uint32_t(n);
                output->port = uint32_t(p);
                output->type = coreType(op->portTypes[p]);
                output->name = want.name;
                graph.outputs.push_back(std::move(output));
                found = true;
            }
        }
        if (!found) {
            *error = std::string("the file has no ") + want.op + " node " +
                     std::to_string(want.occurrence) + " with output " +
                     want.port;
            return false;
        }
    }
    return RigExecFormatWrite(*file, bytes, error);
}

using Fed = std::vector<std::pair<uint32_t, Value>>;

/// The values \p fed holds for tap \p tap, in feed order.
std::vector<Value>
Of(const Fed &fed, uint32_t tap)
{
    std::vector<Value> values;
    for (const auto &entry : fed)
        if (entry.first == tap)
            values.push_back(entry.second);
    return values;
}

bool
IsFloat3(const Value &v, double x, double y, double z, double tolerance = 1e-5)
{
    return v.type == ValueType::Float3 && Near(v.f[0], x, tolerance) &&
           Near(v.f[1], y, tolerance) && Near(v.f[2], z, tolerance) &&
           v.f[3] == 0 && v.i == 0;
}

/// One write the way the brain runtime makes it: a double host input.
bool
WriteDouble(RigHost *host, size_t input, double value)
{
    return host->SetRigInput(uint32_t(input), 0, &value);
}

void
CountFeed(void *context, uint32_t, const Value &)
{
    ++*static_cast<size_t *>(context);
}

void
TestDrive(const std::vector<uint8_t> &baked)
{
    std::string error;
    std::vector<uint8_t> bytes = baked;
    const bool published =
        PublishOpOutputs(&bytes, kPublished, kPublishedCount, &error);
    if (!published)
        std::printf("publish: %s\n", error.c_str());
    CHECK(published);
    if (!published)
        return;
    const auto reader = rigExec::RigExecRuntimeReader::Open(
        bytes.data(), bytes.size(), rigExec::RigExecBuiltinRegistrations(),
        &error);
    if (!reader)
        std::printf("open: %s\n", error.c_str());
    CHECK(reader);
    if (!reader)
        return;

    // The rig table: every host input at its index with its kind, then
    // the published op outputs in file order.
    const RigTable table = MakeRigTable(*reader);
    CHECK(table.inputs.size() == reader->GetHostInputCount());
    CHECK(table.inputs.size() == 269);
    for (size_t i = 0; i < table.inputs.size(); ++i) {
        const auto &info = reader->GetHostInputInfo(i);
        size_t found = table.inputs.size();
        CHECK(table.inputs[i].name == info.name &&
              table.inputs[i].hostKind == uint8_t(info.kind));
        CHECK(reader->FindHostInput(table.inputs[i].name, &found) &&
              found == i);
    }
    size_t tx = 0, ty = 0;
    CHECK(reader->FindHostInput(kTx, &tx) && reader->FindHostInput(kTy, &ty));
    CHECK(table.inputs[tx].hostKind == 0 && table.inputs[ty].hostKind == 0);
    CHECK(table.opOutputs.size() == kPublishedCount);
    for (size_t i = 0; i < table.opOutputs.size() && i < kPublishedCount; ++i)
        CHECK(table.opOutputs[i] == kPublished[i].name);

    // The pin.
    Program program;
    program.rig = MakeRigPin(table);
    CHECK(program.rig.rigexecFormatVersion == rigExec::RigExecFormatVersion);
    CHECK(CheckRigPin(program, *reader, &error));
    for (int field = 0; field < 3; ++field) {
        Program changed = program;
        if (field == 0)
            changed.rig.tableHash += 1;
        else if (field == 1)
            changed.rig.rigexecFormatVersion -= 1;
        else
            changed.rig.registryAbiVersion += 1;
        error.clear();
        CHECK(!CheckRigPin(changed, *reader, &error));
        CHECK(Contains(error, "recompile"));
    }
    // The file as baked publishes nothing, so it is another rig: a brain
    // compiled against it does not load against this one.
    {
        const auto plain = rigExec::RigExecRuntimeReader::Open(
            baked.data(), baked.size(), rigExec::RigExecBuiltinRegistrations(),
            &error);
        CHECK(plain);
        if (plain) {
            CHECK(plain->GetOpOutputCount() == 0);
            Program other;
            other.rig = MakeRigPin(MakeRigTable(*plain));
            CHECK(CheckRigPin(other, *plain, &error));
            error.clear();
            CHECK(!CheckRigPin(other, *reader, &error));
            CHECK(Contains(error, "recompile"));
        }
    }

    // The program's taps, one per conversion the fixture's types allow.
    const uint32_t roll = AddTap(&program, kRoll, ValueType::Float, "roll");
    const uint32_t movePosed =
        AddTap(&program, kMovePosed, ValueType::Float3, "movePosed");
    const uint32_t moveBase =
        AddTap(&program, kMoveBase, ValueType::Float3, "moveBase");
    const uint32_t rollTurn =
        AddTap(&program, kRollPosed, ValueType::Quatf, "rollTurn");
    const uint32_t rollPlace =
        AddTap(&program, kRollPosed, ValueType::Float3, "rollPlace");
    const uint32_t joints =
        AddTap(&program, kJointFrames, ValueType::Float3, "joints");
    const uint32_t extent =
        AddTap(&program, kExtent, ValueType::Float3, "extent");
    const uint32_t selected =
        AddTap(&program, kSelected, ValueType::Int, "selected");
    const uint32_t selectedAsFloat =
        AddTap(&program, kSelected, ValueType::Float, "selectedAsFloat");
    const uint32_t selectedAsBool =
        AddTap(&program, kSelected, ValueType::Bool, "selectedAsBool");
    const uint32_t authoritative =
        AddTap(&program, kAuthoritative, ValueType::Bool, "authoritative");
    const uint32_t authoritativeAsInt =
        AddTap(&program, kAuthoritative, ValueType::Int, "authoritativeAsInt");
    CHECK(ValidateProgram(program, &error));

    auto taps = TapReader::Create(program, *reader, &error);
    if (!taps)
        std::printf("taps: %s\n", error.c_str());
    CHECK(taps);
    if (!taps)
        return;
    CHECK(taps->GetTapCount() == program.taps.size());

    // Before the first Execute. runtime.h says an output's value is null
    // then; this reader already answers with the outputs as constructed
    // (zeros, empty arrays), so the single-valued taps may feed. Either
    // way nothing is read that is not there.
    Fed fed;
    fed.reserve(64);
    const size_t early = taps->Read(&fed);
    CHECK(early == fed.size() && early <= 16);
    std::printf("taps fed before the first Execute: %zu\n", early);
    for (const auto &entry : fed)
        CHECK(entry.first < program.taps.size() &&
              entry.second.type ==
                  program.slots[program.taps[entry.first].slot].type);

    // The rig at its bake-time values: the ball at the origin, unrolled.
    CHECK(reader->Execute(&error));
    const size_t perTick = taps->Read(&fed);
    // Ten single values, four joint frames and the extent's two corners.
    CHECK(perTick == 16 && fed.size() == 16);
    for (size_t i = 1; i < fed.size(); ++i)
        CHECK(fed[i - 1].first <= fed[i].first);
    CHECK(Of(fed, roll).size() == 1 &&
          Of(fed, roll)[0].type == ValueType::Float &&
          Near(Of(fed, roll)[0].f[0], 0));
    CHECK(IsFloat3(Of(fed, movePosed)[0], 0, 0, 0));
    CHECK(Of(fed, joints).size() == 4 && Of(fed, extent).size() == 2);
    const std::vector<Value> restExtent = Of(fed, extent);

    // One brain tick: write the Move control's travel, commit, evaluate.
    RigHost host(reader.get());
    CHECK(WriteDouble(&host, tx, 2.5));
    CHECK(WriteDouble(&host, ty, 0.75));
    host.CommitRigInputs();
    CHECK(host.GetFailureCount() == 0 && host.GetCommitCount() == 1);
    CHECK(reader->Execute(&error));
    CHECK(taps->Read(&fed) == perTick);

    // The rig rolls the ball by its travel: one radian per unit of radius,
    // published in degrees by a DoubleMath node. The tap is that double,
    // narrowed.
    const float rolled = Of(fed, roll)[0].f[0];
    CHECK(Near(rolled, -2.5 * kDegrees, 1e-3));
    {
        rigExec::RigExecRuntimeOpOutput raw;
        CHECK(reader->GetOpOutput(kRoll, &raw) && raw.value);
        CHECK(raw.type == rigExecStd::DoubleType().Index());
        if (raw.value)
            CHECK(rolled == float(*static_cast<const double *>(raw.value)));
    }
    // The control's posed matrix and base frame carry the written
    // translation, and so does the joint the rig poses from it.
    CHECK(IsFloat3(Of(fed, movePosed)[0], 2.5, 0.75, 0));
    CHECK(IsFloat3(Of(fed, moveBase)[0], 2.5, 0.75, 0));
    bool sawRoot = false;
    for (const auto &joint : reader->GetJointPoseMatrices())
        if (joint.path == kRootJoint) {
            sawRoot = true;
            const Value tap = Of(fed, movePosed)[0];
            CHECK(tap.f[0] == float(joint.matrix._mtx[3][0]) &&
                  tap.f[1] == float(joint.matrix._mtx[3][1]) &&
                  tap.f[2] == float(joint.matrix._mtx[3][2]));
        }
    CHECK(sawRoot);
    // The Roll control sits one radius above and is turned about Z by the
    // roll: its matrix as a rotation and as a place.
    {
        const Value turn = Of(fed, rollTurn)[0];
        const double half = 0.5 * double(rolled) / kDegrees;
        CHECK(turn.type == ValueType::Quatf && turn.i == 0);
        CHECK(Near(turn.f[0], 0) && Near(turn.f[1], 0));
        CHECK(Near(std::fabs(turn.f[2]), std::fabs(std::sin(half)), 1e-4) &&
              Near(std::fabs(turn.f[3]), std::fabs(std::cos(half)), 1e-4));
        // q and -q are one rotation; the signs of z and w must agree with
        // a turn of `rolled` degrees.
        CHECK(Near(turn.f[2] * turn.f[3], std::sin(half) * std::cos(half),
                   1e-4));
        CHECK(IsFloat3(Of(fed, rollPlace)[0], 2.5, 1.75, 0));
    }
    // An array output feeds each element: the FK chain's four joint
    // frames (their origins), and the extent's two corners, moved by the
    // travel and equal to the rig's own array.
    {
        const std::vector<Value> frames = Of(fed, joints);
        CHECK(frames.size() == 4);
        if (frames.size() == 4) {
            CHECK(IsFloat3(frames[0], 2.5, 0.75, 0));
            CHECK(IsFloat3(frames[1], 2.5, 0.75, 0));
            CHECK(IsFloat3(frames[2], 2.5, 1.75, 0));
            CHECK(IsFloat3(frames[3], 2.5, 1.75, 0));
        }
        const std::vector<Value> corners = Of(fed, extent);
        rigExec::RigExecRuntimeOpOutput raw;
        CHECK(reader->GetOpOutput(kExtent, &raw) && raw.value);
        CHECK(raw.type == rigExecStd::Vec3fArray().Index());
        CHECK(corners.size() == 2);
        if (raw.value && corners.size() == 2) {
            const auto &array = *static_cast<
                const rigExecStd::RigExecArray<rigExecStd::Vec3f> *>(raw.value);
            CHECK(array.Size() == 2);
            for (size_t i = 0; i < 2 && i < array.Size(); ++i)
                CHECK(corners[i] ==
                      Value::Float3(array[i][0], array[i][1], array[i][2]));
            CHECK(corners[0].f[0] > restExtent[0].f[0] + 1 &&
                  corners[1].f[0] > restExtent[1].f[0] + 1);
            CHECK(corners[0].f[0] < corners[1].f[0]);
        }
    }
    // Integer and bool outputs, as themselves and converted.
    {
        rigExec::RigExecRuntimeOpOutput raw;
        CHECK(reader->GetOpOutput(kSelected, &raw) && raw.value);
        const int32_t rawSelected =
            raw.value ? *static_cast<const int32_t *>(raw.value) : -1;
        CHECK(Of(fed, selected)[0] == Value::Int(rawSelected));
        CHECK(Of(fed, selectedAsFloat)[0] == Value::Float(float(rawSelected)));
        CHECK(Of(fed, selectedAsBool)[0] == Value::Bool(rawSelected != 0));
        CHECK(reader->GetOpOutput(kAuthoritative, &raw) && raw.value);
        const bool rawFlag =
            raw.value && *static_cast<const uint8_t *>(raw.value) != 0;
        CHECK(Of(fed, authoritative)[0] == Value::Bool(rawFlag));
        CHECK(Of(fed, authoritativeAsInt)[0] == Value::Int(rawFlag ? 1 : 0));
    }

    // Further ticks: the taps follow each write, also with time moved.
    host.SetTimeMoved(true);
    for (const double travel : {1.0, -0.5, 4.0}) {
        CHECK(WriteDouble(&host, tx, travel));
        host.CommitRigInputs();
        CHECK(reader->Execute(&error));
        CHECK(taps->Read(&fed) == perTick);
        CHECK(Near(Of(fed, roll)[0].f[0], -travel * kDegrees, 1e-3));
        CHECK(IsFloat3(Of(fed, movePosed)[0], travel, 0.75, 0));
    }
    host.SetTimeMoved(false);

    // A tick allocates nothing in this library: the writes and commit
    // through RigHost, and the taps through each of the three forms.
    {
        size_t count = 0;
        size_t visited = 0;
        const double travel = 3.0;
        const size_t before = allocations.load();
        const bool wrote = host.SetRigInput(uint32_t(tx), 0, &travel);
        host.CommitRigInputs();
        const size_t afterWrite = allocations.load();
        const bool ran = reader->Execute(&error);
        const size_t beforeRead = allocations.load();
        const size_t a = taps->ForEach(CountFeed, &count);
        const size_t b = taps->Read(&fed);
        const size_t c =
            taps->Visit([&visited](uint32_t, const Value &) { ++visited; });
        const size_t afterRead = allocations.load();
        CHECK(wrote && ran);
        CHECK(afterWrite == before);
        CHECK(afterRead == beforeRead);
        CHECK(a == perTick && b == perTick && c == perTick &&
              count == perTick && visited == perTick);
        CHECK(Near(Of(fed, roll)[0].f[0], -3.0 * kDegrees, 1e-3));
    }

    // ResetRigInput gives the inputs back to the rig's own values.
    CHECK(host.ResetRigInput(uint32_t(tx)) && host.ResetRigInput(uint32_t(ty)));
    host.CommitRigInputs();
    CHECK(reader->Execute(&error));
    CHECK(taps->Read(&fed) == perTick);
    CHECK(Near(Of(fed, roll)[0].f[0], 0));
    CHECK(IsFloat3(Of(fed, movePosed)[0], 0, 0, 0));
    CHECK(Of(fed, extent) == restExtent);

    // The reader's own refusal comes back through RigHost: a value of
    // another kind changes nothing.
    {
        const double vector[3] = {9, 9, 9};
        const size_t failures = host.GetFailureCount();
        CHECK(!host.SetRigInput(uint32_t(tx), 6, vector));
        CHECK(host.GetFailureCount() == failures + 1);
        CHECK(Contains(host.GetLastError(), kTx));
        CHECK(!host.SetRigInput(uint32_t(table.inputs.size()), 0, vector));
        host.CommitRigInputs();
        CHECK(reader->Execute(&error));
        CHECK(taps->Read(&fed) == perTick);
        CHECK(IsFloat3(Of(fed, movePosed)[0], 0, 0, 0));
    }

    // Taps that cannot be built name themselves and the reason.
    struct Refusal {
        uint32_t opOutput;
        ValueType slot;
        const char *reason;
    };
    const Refusal refusals[] = {
        {kRoll, ValueType::Bool, "cannot fill its bool slot"},
        {kRoll, ValueType::Int, "cannot fill its int slot"},
        {kRoll, ValueType::Float3, "std:Double"},
        {kMovePosed, ValueType::Float, "std:Mat4f"},
        {kMovePosed, ValueType::Float2, "cannot fill its float2 slot"},
        {kMoveBase, ValueType::Quatf, "rig:PointFrame"},
        {kJointFrames, ValueType::Float, "rig:PointFrameArray"},
        {kExtent, ValueType::Float2, "std:Vec3fArray"},
        {kSelected, ValueType::Float3, "std:Int"},
        {kAuthoritative, ValueType::Event, "cannot fill its event slot"},
        {kWeights, ValueType::Float, "a type no brain value can be made from"},
        {kPublishedCount, ValueType::Float, "the rig publishes 9"},
    };
    for (const Refusal &refusal : refusals) {
        Program bad;
        AddTap(&bad, kRoll, ValueType::Float, "fine");
        AddTap(&bad, refusal.opOutput, refusal.slot, "theBadTap");
        error.clear();
        CHECK(!TapReader::Create(bad, *reader, &error));
        CHECK(Contains(error, "theBadTap") && Contains(error, refusal.reason));
    }
    {
        Program bad;
        TapDef tap;
        tap.rigOpOutput = kRoll;
        tap.slot = 4;
        tap.label = "noSlot";
        bad.taps.push_back(tap);
        error.clear();
        CHECK(!TapReader::Create(bad, *reader, &error));
        CHECK(Contains(error, "noSlot") && Contains(error, "names slot 4"));
    }

    // After an Execute that failed no output holds a value. The reader
    // gives no way to make one fail from here, so this only checks that
    // a valid reader keeps feeding.
    CHECK(reader->IsValid());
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
    if (!brainRigTest::LoadFile(argv[1], &bytes))
        return 1;
    std::string error;
    if (!rigExec::RigExecEnsureBuiltinRegistry(&error)) {
        std::printf("op registry: %s\n", error.c_str());
        return 1;
    }
    TestDrive(bytes);
    return brainRigTest::Finish("testRigDrive");
}
