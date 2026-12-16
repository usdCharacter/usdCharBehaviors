#include "brainLoader/descText.h"

#include "brainBinary/hostKinds.h"

#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <sstream>

namespace brainLoader {

namespace {

using namespace brain;

/// The shortest of %.15g, %.16g and %.17g that reads back as \p v.
std::string
Num(double v)
{
    char buffer[40];
    for (const int digits : {15, 16, 17}) {
        std::snprintf(buffer, sizeof(buffer), "%.*g", digits, v);
        if (std::strtod(buffer, nullptr) == v)
            break;
    }
    return buffer;
}

std::string
Num(float v)
{
    char buffer[40];
    for (const int digits : {6, 7, 8, 9}) {
        std::snprintf(buffer, sizeof(buffer), "%.*g", digits, double(v));
        if (std::strtof(buffer, nullptr) == v)
            break;
    }
    return buffer;
}

std::string
Index(uint32_t index)
{
    return index == kNone ? std::string("-") : std::to_string(index);
}

std::string
Text(const Value &v)
{
    std::string out = ValueTypeName(v.type);
    out += "(";
    const int floats = ValueTypeFloatCount(v.type);
    if (!floats)
        out += std::to_string(v.i);
    for (int i = 0; i < floats; ++i)
        out += (i ? ", " : "") + Num(v.f[i]);
    return out + ")";
}

std::string
Text(const DescRef &r)
{
    switch (r.kind) {
    case DescRef::Kind::None: return "none";
    case DescRef::Kind::Const: return "const " + Text(r.constant);
    case DescRef::Kind::Slot: return "slot " + std::to_string(r.index);
    case DescRef::Kind::NodeOutput:
        return "node " + std::to_string(r.index) + "." + std::to_string(r.output);
    }
    return "?";
}

std::string
Text(const Ref &r)
{
    switch (r.kind) {
    case RefKind::None: return "none";
    case RefKind::Const: return "const " + Text(r.constant);
    case RefKind::Slot: return "slot " + std::to_string(r.index);
    case RefKind::Wire: return "wire " + std::to_string(r.index);
    }
    return "?";
}

std::string
List(const std::vector<uint32_t> &items)
{
    std::string out = "[";
    for (size_t i = 0; i < items.size(); ++i)
        out += (i ? " " : "") + Index(items[i]);
    return out + "]";
}

template <class E>
const char *
Name(E value, std::initializer_list<const char *> names)
{
    const size_t index = size_t(value);
    return index < names.size() ? names.begin()[index] : "?";
}

const char *Text(MergeRule v) { return Name(v, {"none", "max", "or", "sum"}); }
const char *Text(SourceKind v) { return Name(v, {"player", "ai", "timeline", "network", "script"}); }
const char *Text(Arbitration v) { return Name(v, {"override", "blend", "max"}); }
const char *Text(ChannelDirection v) { return Name(v, {"in", "out"}); }
const char *Text(ChannelSemantic v) { return Name(v, {"custom", "move", "look", "action"}); }
const char *Text(BlendCurve v) { return Name(v, {"linear", "smoothstep", "easeIn", "easeOut"}); }
const char *Text(BlendMode v) { return Name(v, {"crossfade", "inertialize"}); }
const char *Text(OutputKind v) { return Name(v, {"rigBinding", "layerDrive", "event", "locomotion"}); }
const char *Text(TargetKind v) { return Name(v, {"control", "ikGoal", "moverInput", "hostInput"}); }
const char *Text(Space v) { return Name(v, {"world", "character", "parent"}); }
const char *Text(EventEdge v) { return Name(v, {"rising", "falling", "level"}); }
const char *Text(LocomotionMode v) { return Name(v, {"rootMotion", "capsule", "procedural", "learned"}); }
const char *Text(TapReduce v) { return Name(v, {"latest", "any", "all", "min", "max"}); }
const char *Text(SensorKind v) { return Name(v, {"sight", "hearing", "navQuery", "raycast", "proximity"}); }
const char *Text(ManipCommit v) { return Name(v, {"none", "animation", "default", "layer"}); }
const char *Text(LoopMode v) { return Name(v, {"loop", "once", "pingPong"}); }
const char *Text(SyncRole v) { return Name(v, {"auto", "leader", "follower"}); }
const char *Text(OnTrip v) { return Name(v, {"holdPose", "damp", "zeroTorque"}); }
const char *Text(BridgeKind v) { return Name(v, {"ros2_control", "custom"}); }
const char *Text(JointSource v) { return Name(v, {"poseMatrix", "opOutput", "rigInput"}); }
const char *Text(UpAxis v) { return Name(v, {"Y", "Z"}); }

std::string
Doubles(const std::vector<double> &values)
{
    std::string out = "[";
    for (size_t i = 0; i < values.size(); ++i)
        out += (i ? " " : "") + Num(values[i]);
    return out + "]";
}

std::string
Joint(const BridgeJointDef &j)
{
    std::string out = std::string(Text(j.source)) + " " + Index(j.index);
    if (j.source == JointSource::PoseMatrix)
        out += " parent " + Index(j.parent) + " axis (" + Num(j.axis[0]) +
               ", " + Num(j.axis[1]) + ", " + Num(j.axis[2]) + ")";
    return out + " '" + j.rigJoint + "' -> '" + j.hardwareJoint + "'";
}

std::string
Hex(uint64_t v)
{
    char buffer[24];
    std::snprintf(buffer, sizeof(buffer), "0x%016llx", (unsigned long long)v);
    return buffer;
}

std::string
Text(const RigPin &pin)
{
    return "rigexecFormat " + std::to_string(pin.rigexecFormatVersion) +
           " registryAbi " + std::to_string(pin.registryAbiVersion) +
           " tableHash " + Hex(pin.tableHash);
}

std::string
RigInput(uint32_t input, uint8_t hostKind)
{
    return input == kNone
               ? std::string("-")
               : std::to_string(input) + ":" + HostKindName(hostKind);
}

} // namespace

std::string
DescToText(const BrainDesc &d)
{
    std::ostringstream o;
    o << "brain " << d.label << "\n"
      << "  tickRate " << Num(d.tickRate) << " seed " << d.seed << " entry "
      << Index(d.entryMachine) << "\n"
      << "  rig " << Text(d.rig) << " inputs " << d.rigInputCount
      << " opOutputs " << d.rigOpOutputCount << "\n"
      << "  manip releaseBlend " << Num(d.manipReleaseBlend) << " heldSlot "
      << Index(d.manipHeldSlot) << " commit " << Text(d.manipCommit)
      << " layerInput " << Index(d.manipLayerInput)
      << (d.manipPauseWhileHeld ? " pauseWhileHeld" : "") << "\n"
      << "  innerRate " << Num(d.innerRate) << " rigJoints " << d.rigJointCount
      << " upAxis " << Text(d.upAxis) << " metersPerUnit "
      << Num(d.metersPerUnit) << "\n";
    for (size_t i = 0; i < d.slots.size(); ++i)
        o << "slot " << i << " " << d.slots[i].label << " "
          << ValueTypeName(d.slots[i].type) << " initial "
          << Text(d.slots[i].initial) << " merge " << Text(d.slots[i].merge)
          << "\n";
    for (size_t i = 0; i < d.sources.size(); ++i)
        o << "source " << i << " " << d.sources[i].label << " "
          << Text(d.sources[i].kind) << " priority " << d.sources[i].priority
          << " " << Text(d.sources[i].arbitration)
          << (d.sources[i].enabled ? " enabled" : " disabled")
          << (d.sources[i].upstream ? " upstream" : "") << "\n";
    for (size_t i = 0; i < d.channels.size(); ++i) {
        const ChannelDesc &c = d.channels[i];
        o << "channel " << i << " " << c.label << " " << ValueTypeName(c.type)
          << " " << Text(c.direction) << " " << Text(c.semantic) << " slot "
          << Index(c.slot);
        if (c.hasDefault)
            o << " default " << Text(c.defaultValue);
        if (c.hasRange)
            o << " range " << Num(c.rangeMin) << " " << Num(c.rangeMax);
        o << "\n";
    }
    for (size_t i = 0; i < d.nodes.size(); ++i) {
        const NodeDesc &n = d.nodes[i];
        o << "node " << i << " " << n.label << " " << n.op << " v" << n.opVersion;
        for (size_t k = 0; k < n.inputs.size(); ++k)
            o << " [" << Text(n.inputs[k]) << "]";
        o << "\n";
    }
    for (size_t i = 0; i < d.slotWrites.size(); ++i)
        o << "slotWrite " << i << " slot " << Index(d.slotWrites[i].slot)
          << " from " << Text(d.slotWrites[i].source) << "\n";
    for (size_t i = 0; i < d.machines.size(); ++i)
        o << "machine " << i << " " << d.machines[i].label << " initial "
          << Index(d.machines[i].initialState) << " parentState "
          << Index(d.machines[i].parentState) << " maxTransitionsPerTick "
          << d.machines[i].maxTransitionsPerTick << "\n";
    for (size_t i = 0; i < d.states.size(); ++i) {
        const StateDesc &s = d.states[i];
        o << "state " << i << " " << s.label << " machine " << Index(s.machine)
          << " minDuration " << Num(s.minDuration)
          << (s.resetOnEnter ? " resetOnEnter" : "") << " onEnter "
          << List(s.onEnter) << " onUpdate " << List(s.onUpdate) << " onExit "
          << List(s.onExit) << "\n";
    }
    for (size_t i = 0; i < d.transitions.size(); ++i) {
        const TransitionDesc &t = d.transitions[i];
        o << "transition " << i << " " << t.label << " from " << Index(t.from)
          << " to " << Index(t.to) << (t.fromAny ? " fromAny" : "") << " guard ["
          << Text(t.guard) << "] priority " << t.priority << " blend "
          << Num(t.blendTime) << " " << Text(t.curve) << " " << Text(t.mode)
          << (t.interruptible ? " interruptible" : "");
        if (t.mode == BlendMode::Inertialize)
            o << " inertializers " << List(t.inertializers);
        o << "\n";
    }
    for (size_t i = 0; i < d.outputs.size(); ++i) {
        const OutputDesc &x = d.outputs[i];
        o << "output " << i << " " << x.label << " " << Text(x.kind);
        switch (x.kind) {
        case OutputKind::RigBinding:
            o << " source [" << Text(x.source) << "] input "
              << RigInput(x.rigInput, x.hostKind) << " " << Text(x.targetKind)
              << " " << Text(x.space) << " weight [" << Text(x.weight)
              << "] smoothing " << Num(x.smoothing)
              << (x.holdOnExit ? " holdOnExit" : "");
            break;
        case OutputKind::LayerDrive:
            o << " source [" << Text(x.source) << "] input "
              << RigInput(x.rigInput, x.hostKind) << " value " << Num(x.value)
              << " fadeTime " << Num(x.fadeTime) << " range "
              << Num(x.rangeMin) << " " << Num(x.rangeMax);
            if (x.clipTimeInput != kNone)
                o << " clip time " << RigInput(x.clipTimeInput, x.clipTimeHostKind)
                  << " weight " << RigInput(x.clipWeightInput, x.clipWeightHostKind)
                  << " param "
                  << RigInput(x.clipParamInput, x.clipParamHostKind) << " "
                  << RigInput(x.clipParamInputY, x.clipParamYHostKind)
                  << " [" << Text(x.param) << "] length " << Num(x.clipLength)
                  << " rate [" << Text(x.rate) << "] " << Num(x.rateValue)
                  << " " << Text(x.loop) << " sync '" << x.syncGroup << "' "
                  << Text(x.syncRole);
            break;
        case OutputKind::Event:
            o << " trigger [" << Text(x.trigger) << "] " << Text(x.edge)
              << " window " << Num(x.window) << " payload "
              << List(x.payloadSlots);
            break;
        case OutputKind::Locomotion:
            o << " " << Text(x.mode) << " move [" << Text(x.move) << "] root "
              << RigInput(x.rootInput, x.rootHostKind) << " maxSpeed "
              << Num(x.maxSpeed) << " maxAccel " << Num(x.maxAccel)
              << " turnRate " << Num(x.turnRate)
              << (x.deterministic ? " deterministic" : "");
            break;
        }
        o << "\n";
    }
    for (size_t i = 0; i < d.taps.size(); ++i)
        o << "tap " << i << " " << d.taps[i].label << " opOutput "
          << Index(d.taps[i].rigOpOutput) << " " << ValueTypeName(d.taps[i].type)
          << " slot " << Index(d.taps[i].slot) << " " << Text(d.taps[i].reduce)
          << " confidence " << Num(d.taps[i].confidence) << "\n";
    for (size_t i = 0; i < d.sensors.size(); ++i) {
        const SensorDesc &s = d.sensors[i];
        o << "sensor " << i << " " << s.label << " " << Text(s.kind) << " range "
          << Num(s.range) << " fov " << Num(s.fov) << " rate " << Num(s.rate)
          << " origin " << Index(s.originInput) << " resultSlot "
          << Index(s.resultSlot) << " tags [";
        for (size_t k = 0; k < s.filterTags.size(); ++k)
            o << (k ? " " : "") << s.filterTags[k];
        o << "]\n";
    }
    for (size_t i = 0; i < d.goals.size(); ++i)
        o << "goal " << i << " " << d.goals[i].label << " score ["
          << Text(d.goals[i].score) << "] weight " << Num(d.goals[i].weight)
          << " commitTime " << Num(d.goals[i].commitTime) << " enter "
          << Index(d.goals[i].enterState) << "\n";
    for (size_t i = 0; i < d.inertializers.size(); ++i)
        o << "inertializer " << i << " " << d.inertializers[i].label
          << " trigger "
          << RigInput(d.inertializers[i].triggerInput,
                      d.inertializers[i].triggerHostKind)
          << " duration "
          << RigInput(d.inertializers[i].durationInput,
                      d.inertializers[i].durationHostKind)
          << "\n";
    for (size_t i = 0; i < d.safeties.size(); ++i) {
        const SafetyDesc &s = d.safeties[i];
        o << "safety " << i << " " << s.label << " guards " << List(s.guards)
          << " maxVelocity " << Num(s.maxVelocity) << " maxTorque "
          << Num(s.maxTorque) << " watchdog " << Num(s.watchdog)
          << (s.estop ? " estop" : "") << " " << Text(s.onTrip) << " lower "
          << Doubles(s.lowerLimits) << " upper " << Doubles(s.upperLimits)
          << "\n";
    }
    for (size_t i = 0; i < d.bridges.size(); ++i) {
        const BridgeDesc &b = d.bridges[i];
        o << "bridge " << i << " " << b.label << " " << Text(b.kind)
          << " safety " << Index(b.safety) << " rate " << Num(b.rate) << "\n";
        for (size_t j = 0; j < b.joints.size(); ++j)
            o << "  joint " << j << " " << Joint(b.joints[j]) << "\n";
    }
    return o.str();
}

std::string
ProgramToText(const Program &p)
{
    std::ostringstream o;
    o << "program formatVersion " << p.formatVersion << " tickRate "
      << Num(p.tickRate) << " seed " << p.seed << " entry "
      << Index(p.entryMachine) << "\n"
      << "  rig " << Text(p.rig) << "\n"
      << "  manip releaseBlendTicks " << p.manipReleaseBlendTicks << " heldSlot "
      << Index(p.manipHeldSlot) << " commit " << Text(p.manipCommit)
      << " layerInput " << Index(p.manipLayerInput)
      << (p.manipPauseWhileHeld ? " pauseWhileHeld" : "") << " opStateWords "
      << p.opStateWords << "\n"
      << "  innerRate " << Num(p.innerRate) << " upAxis " << Text(p.upAxis)
      << " metersPerUnit " << Num(p.metersPerUnit) << "\n";
    for (size_t i = 0; i < p.slots.size(); ++i)
        o << "slot " << i << " " << p.slots[i].label << " "
          << ValueTypeName(p.slots[i].type) << " initial "
          << Text(p.slots[i].initial) << " merge " << Text(p.slots[i].merge)
          << "\n";
    for (size_t i = 0; i < p.sources.size(); ++i)
        o << "source " << i << " " << p.sources[i].label << " "
          << Text(p.sources[i].kind) << " priority " << p.sources[i].priority
          << " " << Text(p.sources[i].arbitration)
          << (p.sources[i].enabled ? " enabled" : " disabled")
          << (p.sources[i].upstream ? " upstream" : "") << "\n";
    for (size_t i = 0; i < p.channels.size(); ++i) {
        const ChannelDef &c = p.channels[i];
        o << "channel " << i << " " << c.label << " " << ValueTypeName(c.type)
          << " " << Text(c.direction) << " " << Text(c.semantic) << " slot "
          << Index(c.slot) << " default " << Text(c.defaultValue);
        if (c.hasRange)
            o << " range " << Num(c.rangeMin) << " " << Num(c.rangeMax);
        o << "\n";
    }
    for (size_t i = 0; i < p.ops.size(); ++i) {
        const OpDef &op = p.ops[i];
        o << "op " << i << " " << op.label << " "
          << (op.opName < p.opNames.size() ? p.opNames[op.opName] : "?") << " v"
          << op.opVersion << " firstWire " << op.firstWire << " firstState "
          << op.firstState;
        for (const Ref &r : op.inputs)
            o << " [" << Text(r) << "]";
        o << "\n";
    }
    o << "wires";
    for (const ValueType t : p.wires)
        o << " " << ValueTypeName(t);
    o << "\n";
    for (size_t i = 0; i < p.slotWrites.size(); ++i)
        o << "slotWrite " << i << " slot " << Index(p.slotWrites[i].slot)
          << " from " << Text(p.slotWrites[i].source) << "\n";
    for (size_t i = 0; i < p.machines.size(); ++i)
        o << "machine " << i << " " << p.machines[i].label << " initial "
          << Index(p.machines[i].initialState) << " parentState "
          << Index(p.machines[i].parentState) << " maxTransitionsPerTick "
          << p.machines[i].maxTransitionsPerTick << " states "
          << List(p.machines[i].states) << "\n";
    for (size_t i = 0; i < p.states.size(); ++i) {
        const StateDef &s = p.states[i];
        o << "state " << i << " " << s.label << " machine " << Index(s.machine)
          << " child " << Index(s.childMachine) << " minTicks " << s.minTicks
          << (s.resetOnEnter ? " resetOnEnter" : "") << " onEnter "
          << List(s.onEnter) << " onUpdate " << List(s.onUpdate) << " onExit "
          << List(s.onExit) << " transitions " << List(s.transitions) << "\n";
    }
    for (size_t i = 0; i < p.transitions.size(); ++i) {
        const TransitionDef &t = p.transitions[i];
        o << "transition " << i << " " << t.label << " to " << Index(t.to)
          << " guard [" << Text(t.guard) << "] priority " << t.priority
          << " blendTicks " << t.blendTicks << " " << Text(t.curve) << " "
          << Text(t.mode) << (t.interruptible ? " interruptible" : "");
        if (t.mode == BlendMode::Inertialize)
            o << " inertializers " << List(t.inertializers);
        o << "\n";
    }
    for (size_t i = 0; i < p.outputs.size(); ++i) {
        const OutputDef &x = p.outputs[i];
        o << "output " << i << " " << x.label << " " << Text(x.kind)
          << (x.always ? " always" : " byState");
        switch (x.kind) {
        case OutputKind::RigBinding:
            o << " source [" << Text(x.source) << "] input "
              << RigInput(x.rigInput, x.hostKind) << " " << Text(x.targetKind)
              << " " << Text(x.space) << " weight [" << Text(x.weight)
              << "] smoothing " << Num(x.smoothing)
              << (x.holdOnExit ? " holdOnExit" : "");
            break;
        case OutputKind::LayerDrive:
            o << " source [" << Text(x.source) << "] input "
              << RigInput(x.rigInput, x.hostKind) << " value " << Num(x.value)
              << " fadeTicks " << x.fadeTicks << " range " << Num(x.rangeMin)
              << " " << Num(x.rangeMax);
            if (x.clipTimeInput != kNone)
                o << " clip time " << RigInput(x.clipTimeInput, x.clipTimeHostKind)
                  << " weight " << RigInput(x.clipWeightInput, x.clipWeightHostKind)
                  << " param "
                  << RigInput(x.clipParamInput, x.clipParamHostKind) << " "
                  << RigInput(x.clipParamInputY, x.clipParamYHostKind)
                  << " [" << Text(x.param) << "] length " << Num(x.clipLength)
                  << " rate [" << Text(x.rate) << "] " << Num(x.rateValue)
                  << " " << Text(x.loop) << " syncGroup " << Index(x.syncGroup)
                  << " " << Text(x.syncRole);
            break;
        case OutputKind::Event:
            o << " trigger [" << Text(x.trigger) << "] " << Text(x.edge)
              << " windowTicks " << x.windowTicks << " payload "
              << List(x.payloadSlots);
            break;
        case OutputKind::Locomotion:
            o << " " << Text(x.mode) << " move [" << Text(x.move) << "] root "
              << RigInput(x.rootInput, x.rootHostKind) << " maxSpeed "
              << Num(x.maxSpeed) << " maxAccel " << Num(x.maxAccel)
              << " turnRate " << Num(x.turnRate)
              << (x.deterministic ? " deterministic" : "");
            break;
        }
        o << "\n";
    }
    for (size_t i = 0; i < p.taps.size(); ++i)
        o << "tap " << i << " " << p.taps[i].label << " opOutput "
          << Index(p.taps[i].rigOpOutput) << " slot " << Index(p.taps[i].slot)
          << " " << Text(p.taps[i].reduce) << " confidence "
          << Num(p.taps[i].confidence) << "\n";
    for (size_t i = 0; i < p.sensors.size(); ++i) {
        const SensorDef &s = p.sensors[i];
        o << "sensor " << i << " " << s.label << " " << Text(s.kind) << " range "
          << Num(s.range) << " fov " << Num(s.fov) << " periodTicks "
          << s.periodTicks << " origin " << Index(s.originInput)
          << " resultSlot " << Index(s.resultSlot) << " tags [";
        for (size_t k = 0; k < s.filterTags.size(); ++k)
            o << (k ? " " : "") << s.filterTags[k];
        o << "]\n";
    }
    for (size_t i = 0; i < p.goals.size(); ++i)
        o << "goal " << i << " " << p.goals[i].label << " score ["
          << Text(p.goals[i].score) << "] weight " << Num(p.goals[i].weight)
          << " commitTicks " << p.goals[i].commitTicks << " enter "
          << Index(p.goals[i].enterState) << "\n";
    for (size_t i = 0; i < p.inertializers.size(); ++i)
        o << "inertializer " << i << " " << p.inertializers[i].label
          << " trigger "
          << RigInput(p.inertializers[i].triggerInput,
                      p.inertializers[i].triggerHostKind)
          << " duration "
          << RigInput(p.inertializers[i].durationInput,
                      p.inertializers[i].durationHostKind)
          << "\n";
    for (size_t i = 0; i < p.safeties.size(); ++i) {
        const SafetyDef &s = p.safeties[i];
        o << "safety " << i << " " << s.label << " guards " << List(s.guards)
          << " maxVelocity " << Num(s.maxVelocity) << " maxTorque "
          << Num(s.maxTorque) << " watchdog " << Num(s.watchdog)
          << (s.estop ? " estop" : "") << " " << Text(s.onTrip) << " lower "
          << Doubles(s.lowerLimits) << " upper " << Doubles(s.upperLimits)
          << "\n";
    }
    for (size_t i = 0; i < p.bridges.size(); ++i) {
        const HardwareBridgeDef &b = p.bridges[i];
        o << "bridge " << i << " " << b.label << " " << Text(b.kind)
          << " safety " << Index(b.safety) << " rate " << Num(b.rate) << "\n";
        for (size_t j = 0; j < b.joints.size(); ++j)
            o << "  joint " << j << " " << Joint(b.joints[j]) << "\n";
    }
    return o.str();
}

} // namespace brainLoader
