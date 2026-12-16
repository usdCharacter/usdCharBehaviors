#ifndef BRAIN_BINARY_PROGRAM_H
#define BRAIN_BINARY_PROGRAM_H

/// The compiled brain program: what a .brainexec file holds and what
/// brainRuntime ticks. Everything is addressed by index; labels are for
/// debugging only and nothing looks anything up by name per tick.
/// USD-free. brainCompile produces it, brainBinary reads and writes it.
///
/// Times are stored in ticks of Program::tickRate (the compiler converts
/// authored seconds with round-to-nearest, minimum 0).

#include "brainBinary/value.h"

#include <cstdint>
#include <string>
#include <vector>

namespace brain {

/// The .brainexec format version this code writes and reads.
inline constexpr uint32_t kBrainFormatVersion = 2;
inline constexpr uint32_t kNone = 0xffffffffu;

/// Upper limits of a program, so a small file cannot make an instance
/// allocate or run without bound. ValidateProgram refuses a program over
/// any of them (and so do ReadProgram, WriteProgram, the compiler and
/// Brain::Create). They are not part of the .brainexec encoding.
inline constexpr uint32_t kMaxSlots = 1u << 20;
inline constexpr uint32_t kMaxOps = 1u << 20;
inline constexpr uint32_t kMaxWires = 1u << 20;
inline constexpr uint32_t kMaxSlotWrites = 1u << 20;
inline constexpr uint32_t kMaxStates = 1u << 20;
inline constexpr uint32_t kMaxTransitions = 1u << 20;
inline constexpr uint32_t kMaxOutputs = 1u << 20;
/// Channels times sources is the size of the pending push table.
inline constexpr uint32_t kMaxChannels = 4096;
inline constexpr uint32_t kMaxSources = 256;
inline constexpr uint32_t kMaxMachines = 1u << 16;
inline constexpr uint32_t kMaxTaps = 1u << 16;
inline constexpr uint32_t kMaxSensors = 1u << 16;
inline constexpr uint32_t kMaxGoals = 1u << 16;
/// Most transitions one machine may take in one tick
/// (MachineDef::maxTransitionsPerTick).
inline constexpr uint32_t kMaxTransitionsPerTick = 64;
/// Deepest nesting of state machines: the entry machine is depth 1.
inline constexpr uint32_t kMaxMachineDepth = 64;
inline constexpr uint32_t kMaxInertializers = 1u << 16;
inline constexpr uint32_t kMaxSafeties = 256;
inline constexpr uint32_t kMaxBridges = 256;
/// Most joints one HardwareBridge may list.
inline constexpr uint32_t kMaxBridgeJoints = 4096;
/// Longest clip a LayerDrive may play, in ticks of Program::tickRate
/// (clipLength * tickRate): the runtime keeps clip time as an integer
/// count of 1 / kClipUnitsPerTick ticks and this keeps its products
/// inside 64 bits.
inline constexpr uint32_t kMaxClipTicks = 1u << 20;
/// Clip time resolution: units per tick. A float rate times this is an
/// exact integer for every rate of size 2^-9 or more.
inline constexpr uint64_t kClipUnitsPerTick = uint64_t(1) << 32;
/// A clip's playback rate is clamped to [-kMaxClipRate, kMaxClipRate].
inline constexpr float kMaxClipRate = 1024.0f;
/// Most state words one op may have (OpInfo::stateWords is a uint8_t), so
/// Program::opStateWords is at most ops.size() times this.
inline constexpr uint32_t kMaxOpStateWords = 255;

enum class RefKind : uint8_t { None = 0, Const = 1, Slot = 2, Wire = 3 };

/// Where an input value comes from: nothing, a constant, a blackboard slot
/// (its committed value) or a wire (a LogicNode output of this tick).
struct Ref {
    RefKind kind = RefKind::None;
    uint32_t index = 0;
    Value constant;
};

enum class MergeRule : uint8_t { None = 0, Max = 1, Or = 2, Sum = 3 };

struct SlotDef {
    ValueType type = ValueType::Float;
    Value initial;
    /// How several writers in one tick combine; None allows one writer.
    MergeRule merge = MergeRule::None;
    std::string label;
};

enum class SourceKind : uint8_t { Player = 0, Ai = 1, Timeline = 2, Network = 3, Script = 4 };
enum class Arbitration : uint8_t { Override = 0, Blend = 1, Max = 2 };

struct SourceDef {
    SourceKind kind = SourceKind::Player;
    int32_t priority = 0;
    Arbitration arbitration = Arbitration::Override;
    /// Whether an instance starts with the source on; the runtime's
    /// SetSourceEnabled switches it afterwards.
    bool enabled = true;
    /// True when the source is fed by another brain's out channels of the
    /// same channel label (a USD-authored mind); bound at run time.
    bool upstream = false;
    std::string label;
};

enum class ChannelDirection : uint8_t { In = 0, Out = 1 };
enum class ChannelSemantic : uint8_t { Custom = 0, Move = 1, Look = 2, Action = 3 };

struct ChannelDef {
    ValueType type = ValueType::Float;
    ChannelDirection direction = ChannelDirection::In;
    ChannelSemantic semantic = ChannelSemantic::Custom;
    uint32_t slot = kNone;
    Value defaultValue;
    bool hasRange = false;
    float rangeMin = 0, rangeMax = 0;
    /// The channel's name. Upstream binding matches out channels to in
    /// channels by it, once, when brains are linked.
    std::string label;
};

/// One LogicNode in evaluation order. Its outputs are wires
/// [firstWire, firstWire + outputCount of its op).
struct OpDef {
    uint32_t opName = 0; // index into Program::opNames
    uint16_t opVersion = 1;
    std::vector<Ref> inputs;
    uint32_t firstWire = 0;
    uint32_t firstState = 0; // offset into the per-instance op state words
    std::string label;
};

/// The brain writing one of its own slots from a wire or another slot;
/// lands at the end of the tick.
struct SlotWriteDef {
    Ref source;
    uint32_t slot = kNone;
};

struct MachineDef {
    uint32_t initialState = kNone;
    uint32_t parentState = kNone; // kNone for a top-level machine
    uint32_t maxTransitionsPerTick = 1; // 1 .. kMaxTransitionsPerTick
    std::vector<uint32_t> states;
    std::string label;
};

struct StateDef {
    uint32_t machine = kNone;
    uint32_t childMachine = kNone;
    uint32_t minTicks = 0;
    bool resetOnEnter = true;
    /// Output indices. onEnter and onUpdate outputs are active while the
    /// state is active; onExit outputs are active on the tick it exits.
    std::vector<uint32_t> onEnter, onUpdate, onExit;
    /// Transitions leaving this state, already in check order: priority
    /// high to low, then authored order. fromAny transitions are expanded
    /// into every sibling's list by the compiler.
    std::vector<uint32_t> transitions;
    std::string label;
};

enum class BlendCurve : uint8_t { Linear = 0, Smoothstep = 1, EaseIn = 2, EaseOut = 3 };
enum class BlendMode : uint8_t { Crossfade = 0, Inertialize = 1 };

struct TransitionDef {
    uint32_t to = kNone;
    Ref guard; // RefKind::None means always
    int32_t priority = 0;
    uint32_t blendTicks = 0;
    BlendCurve curve = BlendCurve::Smoothstep;
    BlendMode mode = BlendMode::Crossfade;
    bool interruptible = true;
    /// Format 2. Indices into Program::inertializers: the RigExecInertialize
    /// ops this transition pulses when it is taken, ascending, no index
    /// twice. Empty unless `mode` is Inertialize; an Inertialize transition
    /// with an empty list switches at once and nothing hides the jump.
    std::vector<uint32_t> inertializers;
    std::string label;
};

/// Format 2. One RigExecInertialize op of the rig, as the two host inputs
/// the brain drives it by. `triggerInput` is an int: the brain writes a
/// pulse number that changes with every pulse and is never 0, and the op
/// starts a blend when the number it reads differs from the last one it
/// saw and is not 0. `durationInput` is the blend time in seconds.
/// Neither input may be written by anything else of the program.
struct InertializeDef {
    uint32_t triggerInput = kNone;
    uint8_t triggerHostKind = 0; // int
    uint32_t durationInput = kNone;
    uint8_t durationHostKind = 0; // double or float
    std::string label;
};

enum class OutputKind : uint8_t { RigBinding = 0, LayerDrive = 1, Event = 2, Locomotion = 3 };
enum class TargetKind : uint8_t { Control = 0, IkGoal = 1, MoverInput = 2, HostInput = 3 };
enum class Space : uint8_t { World = 0, Character = 1, Parent = 2 };
enum class EventEdge : uint8_t { Rising = 0, Falling = 1, Level = 2 };
enum class LocomotionMode : uint8_t { RootMotion = 0, Capsule = 1, Procedural = 2, Learned = 3 };
/// LayerDrive brain:loop: what a clip's time does at its ends.
enum class LoopMode : uint8_t { Loop = 0, Once = 1, PingPong = 2 };
/// LayerDrive brain:syncRole: whether the clip may lead its sync group.
enum class SyncRole : uint8_t { Auto = 0, Leader = 1, Follower = 2 };

/// One output prim. Fields a kind does not use keep their defaults.
struct OutputDef {
    OutputKind kind = OutputKind::RigBinding;
    /// False when some State lists this output in onEnter/onUpdate/onExit:
    /// it is then active only as those states say. True for an output no
    /// state names: it is active on every tick.
    bool always = true;
    std::string label;

    // RigBinding and LayerDrive
    Ref source; // LayerDrive: None uses `value`
    /// The rig host input written, an index into the rig's host inputs,
    /// and its kind numbered as rigExec::RigExecHostValueKind.
    uint32_t rigInput = kNone;
    uint8_t hostKind = 0;
    // RigBinding
    TargetKind targetKind = TargetKind::Control;
    Space space = Space::Character;
    Ref weight; // None means 1
    float smoothing = 0; // seconds, critically damped, in tick time
    bool holdOnExit = false;
    // LayerDrive: the source (or `value`) is clamped to the range and
    // scaled by the activation; the influence then fades in and out over
    // fadeTicks ticks, linearly, whatever the range.
    float value = 1;
    uint32_t fadeTicks = 0;
    float rangeMin = 0, rangeMax = 1;
    /// Format 2. LayerDrive with a clip (brain:clip, a RigExecClipPlayer
    /// or RigExecBlendSpace): the op's host inputs the drive writes while
    /// it writes its influence. `clipTimeInput` set makes the drive a clip
    /// drive; it then needs no `rigInput`. The time in seconds goes to
    /// clipTimeInput, the influence to clipWeightInput (optional), and the
    /// param ref's components to clipParamInput and clipParamInputY (a
    /// blend space's parameter; a Float param uses the first only). Every
    /// one of these inputs is double or float and is written by this
    /// output alone.
    uint32_t clipTimeInput = kNone;
    uint8_t clipTimeHostKind = 0;
    uint32_t clipWeightInput = kNone;
    uint8_t clipWeightHostKind = 0;
    uint32_t clipParamInput = kNone;
    uint8_t clipParamHostKind = 0;
    uint32_t clipParamInputY = kNone;
    uint8_t clipParamYHostKind = 0;
    /// The clip's length in seconds, read at the scene walk; above 0 and
    /// at most kMaxClipTicks ticks.
    double clipLength = 0;
    /// Playback rate: a Float ref, or `rateValue` when the ref is None.
    Ref rate;
    float rateValue = 1;
    Ref param; // Float or Float2; None writes no parameter
    LoopMode loop = LoopMode::Loop;
    /// Clips with one sync group index share a normalised phase; kNone
    /// for a clip that keeps its own time. A member is Loop or PingPong.
    uint32_t syncGroup = kNone;
    SyncRole syncRole = SyncRole::Auto;

    // Event
    Ref trigger;
    EventEdge edge = EventEdge::Rising;
    /// 0: the event fires. W > 0: it opens when it triggers and closes W
    /// ticks later, and cannot open again in between.
    uint32_t windowTicks = 0;
    std::vector<uint32_t> payloadSlots;

    // Locomotion
    LocomotionMode mode = LocomotionMode::Capsule;
    Ref move; // Float2 (x, z on the ground plane) or Float3
    uint32_t rootInput = kNone; // host input of the root control, or kNone
    uint8_t rootHostKind = 0;
    float maxSpeed = 5, maxAccel = 10, turnRate = 540;
    bool deterministic = true;
};

enum class TapReduce : uint8_t { Latest = 0, Any = 1, All = 2, Min = 3, Max = 4 };

struct TapDef {
    /// Index of the op output in the rig program's published op outputs.
    uint32_t rigOpOutput = kNone;
    uint32_t slot = kNone;
    TapReduce reduce = TapReduce::Latest;
    float confidence = 1;
    std::string label;
};

enum class SensorKind : uint8_t { Sight = 0, Hearing = 1, NavQuery = 2, Raycast = 3, Proximity = 4 };

struct SensorDef {
    SensorKind kind = SensorKind::Sight;
    float range = 15, fov = 110;
    uint32_t periodTicks = 1; // queried every periodTicks ticks
    uint32_t originInput = kNone; // host input of the origin, or kNone
    std::vector<std::string> filterTags; // handed to the host at bind time
    uint32_t resultSlot = kNone;
    std::string label;
};

struct GoalDef {
    Ref score;
    float weight = 1;
    uint32_t commitTicks = 0;
    uint32_t enterState = kNone;
    std::string label;
};

/// Direct manipulation, BrainRoot brain:manip:commit: what a host keeps
/// when a drag is released. The runtime only reports it
/// (Host::OnDragReleased); the commits are authoring actions of a DCC.
enum class ManipCommit : uint8_t { None = 0, Animation = 1, Default = 2, Layer = 3 };

/// Safety brain:onTrip: what the joint loop commands once it has tripped.
enum class OnTrip : uint8_t { HoldPose = 0, Damp = 1, ZeroTorque = 2 };
enum class BridgeKind : uint8_t { Ros2Control = 0, Custom = 1 };

/// The stage's up axis (UsdGeom `upAxis` stage metadata), as the compiler
/// recorded it. USD allows Y and Z only.
enum class UpAxis : uint8_t { Y = 0, Z = 1 };

/// USD's fallbacks for a stage that authors no `upAxis` or
/// `metersPerUnit` (UsdGeomGetFallbackUpAxis in a generic installation,
/// and UsdGeomLinearUnits::centimeters): what a program, a BrainDesc and
/// an upgraded version 1 file hold until a compiler records the stage's.
inline constexpr UpAxis kFallbackUpAxis = UpAxis::Y;
inline constexpr double kFallbackMetersPerUnit = 0.01;

/// Format 2. A Safety prim: the limits brainRobot's JointLoop holds on
/// every inner step. Lengths are radians, seconds, N·m.
struct SafetyDef {
    /// The RigBinding outputs it sits behind (output indices).
    std::vector<uint32_t> guards;
    double maxVelocity = 1.5; // rad/s per joint; above 0
    double maxTorque = 0;     // N·m; 0 means not checked
    /// Joint limits in the joint order of the bridges that name this
    /// Safety, resolved at the scene walk from brain:limits. Both empty
    /// for no position limits; otherwise one pair per joint, lower <=
    /// upper.
    std::vector<double> lowerLimits, upperLimits;
    double watchdog = 0.1; // seconds without a brain tick before tripping
    bool estop = false;    // the loop starts with its e-stop latched
    OnTrip onTrip = OnTrip::HoldPose;
    std::string label;
};

/// Where a bridge joint's target angle is read after the rig evaluates.
enum class JointSource : uint8_t {
    /// The hinge angle of rig joint `index` relative to joint `parent`
    /// (kNone: asset space) and to their rest poses, about `axis`, from
    /// the rig's joint pose matrices (brainRig's JointAngleReader).
    PoseMatrix = 0,
    /// Published rig op output `index`, a scalar in radians.
    OpOutput = 1,
    /// The Float the brain last wrote to rig host input `index`, radians.
    RigInput = 2,
};

struct BridgeJointDef {
    JointSource source = JointSource::PoseMatrix;
    uint32_t index = kNone;
    uint32_t parent = kNone; // PoseMatrix only
    float axis[3] = {1, 0, 0}; // PoseMatrix only: in the joint's rest frame
    /// PoseMatrix: the joint's path, which the adapter checks at bind
    /// time against the rig's joint at `index`. Debug label otherwise.
    std::string rigJoint;
    /// The hardware interface id (HardwareBridge brain:hardwareJoints).
    std::string hardwareJoint;
};

/// Format 2. A HardwareBridge prim. Every write to hardware passes the
/// Safety it names: a bridge without one is not a valid program.
struct HardwareBridgeDef {
    BridgeKind kind = BridgeKind::Ros2Control;
    uint32_t safety = kNone; // required
    std::vector<BridgeJointDef> joints; // hardware order
    double rate = 1000; // Hz of the inner loop
    std::string label;
};

/// What the program was compiled against; a load against another rig or
/// another rigExec is refused with a message to recompile.
struct RigPin {
    uint32_t rigexecFormatVersion = 0;
    uint32_t registryAbiVersion = 0;
    /// HashRigTable of the rig's host inputs and published op outputs;
    /// 0 for a brain compiled against no rig.
    uint64_t tableHash = 0;
};

struct Program {
    uint32_t formatVersion = kBrainFormatVersion;
    double tickRate = 60;
    uint64_t seed = 0;
    RigPin rig;
    uint32_t entryMachine = kNone;

    // Direct manipulation (BrainRoot brain:manip:*).
    uint32_t manipReleaseBlendTicks = 0;
    uint32_t manipHeldSlot = kNone; // Bool slot, or kNone
    /// Format 2. What a release asks the host to keep, the rig host input
    /// of the layer's influence for ManipCommit::Layer (kNone otherwise),
    /// and whether the outputs that write a rig input stand still while a
    /// drag holds it (docs/tick.md, "Drags").
    ManipCommit manipCommit = ManipCommit::None;
    uint32_t manipLayerInput = kNone;
    bool manipPauseWhileHeld = false;
    /// Format 2. BrainRoot brain:innerRate: Hz of the robot joint loop; 0
    /// means none. Informational: a JointLoop steps at its bridge's rate.
    double innerRate = 0;
    /// Format 2. The conventions of the stage the program was compiled
    /// from (UsdGeom upAxis and metersPerUnit), recorded so an importer
    /// need not ask for them. Informational: the brain converts nothing,
    /// so rig values, rig input vectors and sensor origins are in these
    /// units and this up axis. metersPerUnit is finite and above 0.
    UpAxis upAxis = kFallbackUpAxis;
    double metersPerUnit = kFallbackMetersPerUnit;

    std::vector<SlotDef> slots;
    std::vector<SourceDef> sources;
    std::vector<ChannelDef> channels;
    std::vector<std::string> opNames;
    std::vector<OpDef> ops; // evaluation order
    std::vector<ValueType> wires; // type of every wire
    /// The sum of the ops' OpInfo::stateWords; Brain::Create refuses any
    /// other value.
    uint32_t opStateWords = 0;
    std::vector<SlotWriteDef> slotWrites;
    std::vector<MachineDef> machines;
    std::vector<StateDef> states;
    std::vector<TransitionDef> transitions;
    std::vector<OutputDef> outputs;
    std::vector<TapDef> taps;
    std::vector<SensorDef> sensors;
    std::vector<GoalDef> goals;
    // Format 2.
    std::vector<InertializeDef> inertializers;
    std::vector<SafetyDef> safeties;
    std::vector<HardwareBridgeDef> bridges;
};

/// The rig tables a brain's indices point into, as the scene walk or an
/// engine sees them: host inputs in index order and published op outputs
/// in index order.
struct RigTable {
    struct Input {
        std::string name;
        uint8_t hostKind = 0;
    };
    std::vector<Input> inputs;
    std::vector<std::string> opOutputs;
};

/// FNV-1a 64 over the table (names, kinds, counts, with separators).
/// Never 0, the empty table included, so a pin of 0 always means "compiled
/// against no rig". Op output types are not hashed: a tap whose output
/// changed type is caught when the taps are bound. Defined in brainBinary.
uint64_t HashRigTable(const RigTable &table);

} // namespace brain

#endif
