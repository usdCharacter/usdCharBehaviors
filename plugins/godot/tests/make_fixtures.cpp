// Writes the plugin's test assets, compiled through usdBrain's C++ API:
//
//   ball.rigexec    usdRig's tutorial rolling ball with two op outputs
//                   published (roll, movePosed), so taps can read them
//   ball.brainexec  a brain compiled against ball.rigexec: Move drives the
//                   ball's tx/ty and a capsule, taps read the ball back, an
//                   Idle/Rolling machine follows the tap, two events, a
//                   proximity sensor, Position/Velocity write-back channels
//   mock.brainexec  a brain pinned to a made-up three-input rig, for the
//                   core tests' mock rig (a Quatf on a matrix4d input, a
//                   double, a vec3d, one tap)
//
// usage: usdbrain_godot_make_fixtures <tutorial_rolling_ball.rigexec> <out-dir>
#include "brainBinary/binary.h"
#include "brainBinary/hostKinds.h"
#include "brainCompile/compile.h"
#include "brainRig/rigBinding.h"

#include "rigExec/api/registry.h"
#include "rigExecBinary/format.h"
#include "rigExecBuiltins/builtins.h"
#include "rigExecRuntime/runtime.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

using namespace brain;

namespace {

bool
ReadFile(const std::string &path, std::vector<uint8_t> *bytes)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return false;
    bytes->assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return true;
}

bool
WriteFile(const std::string &path, const std::vector<uint8_t> &bytes)
{
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
    return bool(file);
}

struct Publish {
    const char *op;
    int occurrence;
    const char *port;
    const char *name;
};

// Adds OpGraph.outputs entries for op nodes the file already runs
// (tests/rigSupport.h does the same for the end-to-end test).
bool
PublishOpOutputs(std::vector<uint8_t> *bytes, const Publish *publish, size_t count,
                 std::string *error)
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
    const auto registered =
        [&](const fb::RigExecWireManifestEntry &entry) -> const RigExecRegisteredOp * {
        for (size_t i = 0; i < registry.OpCount(); ++i) {
            const RigExecOpDesc &desc = *registry.OpAt(uint32_t(i)).desc;
            if (entry.name == desc.name && entry.nameSpace == desc.nameSpace)
                return &registry.OpAt(uint32_t(i));
        }
        return nullptr;
    };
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
                if (!(port.flags & kRigExecPortOutput) || std::string(port.name) != want.port)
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
            *error = std::string("the file has no ") + want.op + " node with output " + want.port;
            return false;
        }
    }
    return RigExecFormatWrite(*file, bytes, error);
}

struct Builder {
    BrainDesc d;

    uint32_t Slot(const std::string &label, ValueType type)
    {
        SlotDesc s;
        s.label = label;
        s.type = type;
        s.initial = Value::Zero(type);
        d.slots.push_back(s);
        return uint32_t(d.slots.size() - 1);
    }
    uint32_t Source(const std::string &label, SourceKind kind, int32_t priority)
    {
        SourceDesc s;
        s.label = label;
        s.kind = kind;
        s.priority = priority;
        d.sources.push_back(s);
        return uint32_t(d.sources.size() - 1);
    }
    uint32_t Channel(const std::string &label, ValueType type, uint32_t slot,
                     ChannelDirection direction = ChannelDirection::In)
    {
        ChannelDesc c;
        c.label = label;
        c.type = type;
        c.slot = slot;
        c.direction = direction;
        d.channels.push_back(c);
        return uint32_t(d.channels.size() - 1);
    }
    uint32_t Node(const std::string &label, const std::string &op, std::vector<DescRef> inputs)
    {
        NodeDesc n;
        n.label = label;
        n.op = op;
        n.inputs = std::move(inputs);
        d.nodes.push_back(n);
        return uint32_t(d.nodes.size() - 1);
    }
    uint32_t Machine(const std::string &label)
    {
        MachineDesc m;
        m.label = label;
        d.machines.push_back(m);
        const uint32_t index = uint32_t(d.machines.size() - 1);
        if (d.entryMachine == kNone)
            d.entryMachine = index;
        return index;
    }
    uint32_t State(const std::string &label, uint32_t machine)
    {
        StateDesc s;
        s.label = label;
        s.machine = machine;
        d.states.push_back(s);
        const uint32_t index = uint32_t(d.states.size() - 1);
        if (d.machines[machine].initialState == kNone)
            d.machines[machine].initialState = index;
        return index;
    }
    void Transition(const std::string &label, uint32_t from, uint32_t to, DescRef guard)
    {
        TransitionDesc t;
        t.label = label;
        t.from = from;
        t.to = to;
        t.guard = guard;
        t.blendTime = 0;
        d.transitions.push_back(t);
    }
    uint32_t Output(const OutputDesc &o)
    {
        d.outputs.push_back(o);
        return uint32_t(d.outputs.size() - 1);
    }
    uint32_t RigBinding(const std::string &label, DescRef source, uint32_t input, uint8_t kind)
    {
        OutputDesc o;
        o.label = label;
        o.kind = OutputKind::RigBinding;
        o.source = source;
        o.rigInput = input;
        o.hostKind = kind;
        o.targetKind = TargetKind::HostInput;
        return Output(o);
    }
    uint32_t Event(const std::string &label, DescRef trigger, std::vector<uint32_t> payload,
                   double window)
    {
        OutputDesc o;
        o.label = label;
        o.kind = OutputKind::Event;
        o.trigger = trigger;
        o.payloadSlots = std::move(payload);
        o.window = window;
        return Output(o);
    }
    uint32_t Capsule(const std::string &label, uint32_t moveSlot)
    {
        OutputDesc o;
        o.label = label;
        o.kind = OutputKind::Locomotion;
        o.mode = LocomotionMode::Capsule;
        o.move = DescRef::Slot(moveSlot);
        o.maxSpeed = 2;
        o.maxAccel = 1000;
        return Output(o);
    }
    void Tap(const std::string &label, uint32_t output, ValueType type, uint32_t slot)
    {
        TapDesc t;
        t.label = label;
        t.rigOpOutput = output;
        t.type = type;
        t.slot = slot;
        d.taps.push_back(t);
    }
    void Sensor(const std::string &label, SensorKind kind, uint32_t slot,
                std::vector<std::string> tags)
    {
        SensorDesc s;
        s.label = label;
        s.kind = kind;
        s.range = 4;
        s.fov = 360;
        s.rate = 10;
        s.filterTags = std::move(tags);
        s.resultSlot = slot;
        d.sensors.push_back(s);
    }
};

bool
CompileAndWrite(const BrainDesc &desc, const std::string &path)
{
    Program program;
    std::vector<Diagnostic> diagnostics;
    const bool ok = Compile(desc, &program, &diagnostics);
    for (const Diagnostic &g : diagnostics)
        if (g.severity == Diagnostic::Severity::Error || g.code != "unused-slot")
            std::printf("  %s [%s] %s\n",
                        g.severity == Diagnostic::Severity::Error ? "error" : "warning",
                        g.code.c_str(), g.message.c_str());
    if (!ok)
        return false;
    std::vector<uint8_t> bytes;
    std::string error;
    if (!WriteProgram(program, &bytes, &error)) {
        std::printf("WriteProgram: %s\n", error.c_str());
        return false;
    }
    if (!WriteFile(path, bytes)) {
        std::printf("cannot write %s\n", path.c_str());
        return false;
    }
    std::printf("wrote %s (%zu bytes)\n", path.c_str(), bytes.size());
    return true;
}

// The parts both brains share: Move (Float2), Jump (Event), Position and
// Velocity (Float3) In channels; a capsule from Move; a Jumped event; a
// proximity sensor tagged "enemy" into a float slot.
struct Common {
    uint32_t move, jump, bodyPos, near;
};

Common
AddCommon(Builder &b)
{
    Common c;
    b.Source("Player", SourceKind::Player, 10);
    b.Source("Ai", SourceKind::Ai, 0);
    c.move = b.Slot("move", ValueType::Float2);
    c.jump = b.Slot("jump", ValueType::Bool);
    c.bodyPos = b.Slot("body:pos", ValueType::Float3);
    const uint32_t bodyVel = b.Slot("body:vel", ValueType::Float3);
    c.near = b.Slot("near", ValueType::Float);
    const uint32_t chMove = b.Channel("Move", ValueType::Float2, c.move);
    b.d.channels[chMove].semantic = ChannelSemantic::Move;
    b.Channel("Jump", ValueType::Event, c.jump);
    b.Channel("Position", ValueType::Float3, c.bodyPos);
    b.Channel("Velocity", ValueType::Float3, bodyVel);
    b.Capsule("Walk", c.move);
    b.Event("Jumped", DescRef::Slot(c.jump), {c.bodyPos}, 0);
    b.Sensor("Near", SensorKind::Proximity, c.near, {"enemy"});
    return c;
}

bool
WriteBall(const std::string &rigPath, const std::string &dir)
{
    std::vector<uint8_t> rigBytes;
    if (!ReadFile(rigPath, &rigBytes)) {
        std::printf("cannot read %s\n", rigPath.c_str());
        return false;
    }
    std::string error;
    if (!rigExec::RigExecEnsureBuiltinRegistry(&error)) {
        std::printf("registry: %s\n", error.c_str());
        return false;
    }
    const Publish publish[] = {
        {"DoubleMath", 0, "out", "roll"},
        {"ComposeSlot", 0, "posedMatrix", "movePosed"},
    };
    if (!PublishOpOutputs(&rigBytes, publish, 2, &error)) {
        std::printf("publish: %s\n", error.c_str());
        return false;
    }
    auto reader = rigExec::RigExecRuntimeReader::Open(
        rigBytes.data(), rigBytes.size(), rigExec::RigExecBuiltinRegistrations(), &error);
    if (!reader) {
        std::printf("open: %s\n", error.c_str());
        return false;
    }
    size_t tx = 0, ty = 0, roll = 0, posed = 0;
    if (!reader->FindHostInput("/BallAsset/Rig/Controls/Move.avars:tx", &tx) ||
        !reader->FindHostInput("/BallAsset/Rig/Controls/Move.avars:ty", &ty) ||
        !reader->FindOpOutput("roll", &roll) || !reader->FindOpOutput("movePosed", &posed)) {
        std::printf("the rig lacks the Move control or the published outputs\n");
        return false;
    }

    Builder b;
    b.d.label = "BallCharacter";
    b.d.tickRate = 30;
    b.d.seed = 7;
    b.d.rig = MakeRigPin(MakeRigTable(*reader));
    b.d.rigInputCount = uint32_t(reader->GetHostInputCount());
    b.d.rigOpOutputCount = uint32_t(reader->GetOpOutputCount());
    const Common c = AddCommon(b);
    const uint32_t ballPos = b.Slot("ball:pos", ValueType::Float3);
    const uint32_t ballRoll = b.Slot("ball:roll", ValueType::Float);
    const uint32_t rolling = b.Slot("rolling", ValueType::Bool);
    b.Channel("Rolling", ValueType::Bool, rolling, ChannelDirection::Out);
    b.Tap("BallPos", uint32_t(posed), ValueType::Float3, ballPos);
    b.Tap("BallRoll", uint32_t(roll), ValueType::Float, ballRoll);

    const uint32_t split = b.Node("Split", "vec.break2", {DescRef::Slot(c.move)});
    b.RigBinding("MoveTx", DescRef::Node(split, 0), uint32_t(tx), kHostKindDouble);
    b.RigBinding("MoveTy", DescRef::Node(split, 1), uint32_t(ty), kHostKindDouble);
    const uint32_t distance = b.Node("Distance", "vec.length3", {DescRef::Slot(ballPos)});
    const uint32_t away = b.Node("Away", "compare.greater",
                                 {DescRef::Node(distance), DescRef::Const(Value::Float(0.5f))});
    const uint32_t home = b.Node("Home", "bool.not", {DescRef::Node(away)});
    b.d.slotWrites.push_back({DescRef::Node(away), rolling});
    b.Event("StartedRolling", DescRef::Node(away), {ballPos, ballRoll}, 0.2);

    const uint32_t machine = b.Machine("Main");
    const uint32_t idle = b.State("Idle", machine);
    const uint32_t moving = b.State("Rolling", machine);
    b.Transition("Start", idle, moving, DescRef::Node(away));
    b.Transition("Stop", moving, idle, DescRef::Node(home));

    if (!WriteFile(dir + "/ball.rigexec", rigBytes)) {
        std::printf("cannot write %s/ball.rigexec\n", dir.c_str());
        return false;
    }
    std::printf("wrote %s/ball.rigexec (%zu bytes)\n", dir.c_str(), rigBytes.size());
    return CompileAndWrite(b.d, dir + "/ball.brainexec");
}

bool
WriteMock(const std::string &dir)
{
    Builder b;
    b.d.label = "MockCharacter";
    b.d.tickRate = 30;
    b.d.seed = 11;
    b.d.rig.rigexecFormatVersion = 1;
    b.d.rig.registryAbiVersion = 1;
    b.d.rig.tableHash = 0x5eedf00dull;
    b.d.rigInputCount = 3;
    b.d.rigOpOutputCount = 1;
    const Common c = AddCommon(b);
    const uint32_t aim = b.Slot("aim", ValueType::Quatf);
    b.d.slots[aim].initial = Value::Quatf(0, 0, 0, 1);
    const uint32_t contact = b.Slot("contact", ValueType::Float);
    const uint32_t movingSlot = b.Slot("moving", ValueType::Bool);
    b.Channel("Aim", ValueType::Quatf, aim);
    b.Channel("Moving", ValueType::Bool, movingSlot, ChannelDirection::Out);
    b.Tap("Contact", 0, ValueType::Float, contact);

    b.RigBinding("AimMatrix", DescRef::Slot(aim), 0, kHostKindMatrix4d);
    const uint32_t split = b.Node("Split", "vec.break2", {DescRef::Slot(c.move)});
    const uint32_t moveX = b.RigBinding("MoveX", DescRef::Node(split, 0), 1, kHostKindDouble);
    b.RigBinding("BodyPos", DescRef::Slot(c.bodyPos), 2, kHostKindVec3d);
    const uint32_t speed = b.Node("Speed", "vec.length2", {DescRef::Slot(c.move)});
    const uint32_t fast = b.Node("Fast", "compare.greater",
                                 {DescRef::Node(speed), DescRef::Const(Value::Float(0.5f))});
    const uint32_t slow = b.Node("Slow", "bool.not", {DescRef::Node(fast)});
    b.d.slotWrites.push_back({DescRef::Node(fast), movingSlot});
    b.Event("MovingWindow", DescRef::Node(fast), {contact}, 0.1);

    const uint32_t machine = b.Machine("Main");
    const uint32_t idle = b.State("Idle", machine);
    const uint32_t moving = b.State("Moving", machine);
    // MoveX writes rig input 1 only while Moving, so a rollback from Moving
    // to Idle leaves that input to be reset.
    b.d.states[moving].onUpdate = {moveX};
    b.Transition("Go", idle, moving, DescRef::Node(fast));
    b.Transition("Halt", moving, idle, DescRef::Node(slow));
    return CompileAndWrite(b.d, dir + "/mock.brainexec");
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc != 3) {
        std::printf("usage: usdbrain_godot_make_fixtures <tutorial_rolling_ball.rigexec> "
                    "<out-dir>\n");
        return 2;
    }
    if (!WriteMock(argv[2]))
        return 1;
    if (!WriteBall(argv[1], argv[2]))
        return 1;
    return 0;
}
