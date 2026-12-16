#include "translators/core/rigLimit.h"

#include "brainBinary/hostKinds.h"

namespace brainXlate {

namespace {

constexpr uint32_t
Bit(uint8_t hostKind)
{
    return uint32_t(1) << hostKind;
}

const uint32_t kScalar = Bit(brain::kHostKindDouble) | Bit(brain::kHostKindFloat);
const uint32_t kTransform = Bit(brain::kHostKindMatrix4d) |
                            Bit(brain::kHostKindVec3d) |
                            Bit(brain::kHostKindVec3f);
const uint32_t kParameter = kScalar | Bit(brain::kHostKindBool) |
                            Bit(brain::kHostKindInt);

using OK = brain::OutputKind;
using TK = brain::TargetKind;

RigCapabilityTable
MakeTable(const char *engine, const char *hints, const char *layer,
          const char *control, const char *ik, const char *parameter)
{
    RigCapabilityTable table;
    table.engine = engine;
    table.hints = hints;
    table.rows = {
        {OK::LayerDrive, TK::Control, kScalar, layer},
        {OK::RigBinding, TK::Control, kTransform, control},
        {OK::RigBinding, TK::IkGoal, kTransform, ik},
        {OK::RigBinding, TK::HostInput, kParameter, parameter},
    };
    return table;
}

} // namespace

const RigCapabilityTable &
GodotRigCapabilities()
{
    static const RigCapabilityTable table = MakeTable(
        "godot", "godot", "AnimationTree blend amount",
        "SkeletonModifier3D (bone pose override)",
        "SkeletonModifier3D (IK target)", "AnimationTree parameter");
    return table;
}

const RigCapabilityTable &
UnityRigCapabilities()
{
    static const RigCapabilityTable table = MakeTable(
        "unity", "unity", "Animator layer weight",
        "Animation Rigging constraint (Override Transform)",
        "Animation Rigging constraint (Two Bone IK target)",
        "Animator parameter");
    return table;
}

const RigCapabilityTable &
UnrealRigCapabilities()
{
    static const RigCapabilityTable table = MakeTable(
        "unreal", "unreal", "Animation Blueprint blend weight", "Control Rig control",
        "Control Rig control (IK goal)", "Animation Blueprint variable");
    return table;
}

const RigCapabilityTable &
OmniRigCapabilities()
{
    static const RigCapabilityTable table = MakeTable(
        "omniverse", "omni", "Animation Graph variable (layer weight)",
        "Write Prim Attribute (control transform)",
        "ControlRigAPI controlRig:IKTargets", "Write Prim Attribute");
    return table;
}

bool
CheckRigTarget(const RigCapabilityTable &table, brain::OutputKind kind,
               brain::TargetKind targetKind, uint8_t hostKind,
               const std::map<std::string, std::string> &hints,
               std::string *object, std::string *why)
{
    // The hint names: brain:<namespace>:rigTarget, read as
    // "<namespace>:rigTarget" (contextReader strips "brain:").
    const std::string engine = table.hints;
    const auto hint = hints.find(engine + ":rigTarget");
    if (hint != hints.end() && !hint->second.empty()) {
        *object = hint->second + " (brain:" + engine + ":rigTarget)";
        return true;
    }
    const auto bake = hints.find(engine + ":bake");
    if (bake != hints.end() && (bake->second == "true" || bake->second == "1")) {
        *object = "baked clips (brain:" + engine + ":bake)";
        return true;
    }
    for (const RigCapabilityRow &row : table.rows) {
        if (row.kind != kind)
            continue;
        if (kind == brain::OutputKind::RigBinding && row.targetKind != targetKind)
            continue;
        if (hostKind < 32 && (row.hostKinds & Bit(hostKind))) {
            *object = row.engineObject;
            return true;
        }
    }
    const std::string kindName =
        kind == brain::OutputKind::LayerDrive
            ? std::string("a layer influence")
            : targetKind == TK::MoverInput
                  ? std::string("a mover op input")
                  : std::string("a ") +
                        (targetKind == TK::Control
                             ? "control"
                             : targetKind == TK::IkGoal ? "IK goal"
                                                        : "host input") +
                        " target";
    *why = kindName + " of host kind " + brain::HostKindName(hostKind) +
           " has no " + table.engine +
           " equivalent in the capability table; set brain:" + engine +
           ":rigTarget or brain:" + engine + ":bake to map it";
    return false;
}

} // namespace brainXlate
