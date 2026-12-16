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
inline constexpr uint32_t kBrainFormatVersion = 1;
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
    std::string label;
};

enum class OutputKind : uint8_t { RigBinding = 0, LayerDrive = 1, Event = 2, Locomotion = 3 };
enum class TargetKind : uint8_t { Control = 0, IkGoal = 1, MoverInput = 2, HostInput = 3 };
enum class Space : uint8_t { World = 0, Character = 1, Parent = 2 };
enum class EventEdge : uint8_t { Rising = 0, Falling = 1, Level = 2 };
enum class LocomotionMode : uint8_t { RootMotion = 0, Capsule = 1, Procedural = 2, Learned = 3 };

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
