#ifndef BRAIN_COMPILE_DESC_H
#define BRAIN_COMPILE_DESC_H

/// The neutral brain description: what the USD scene walk (brainLoader)
/// hands the compiler. It holds ids, types and debug labels only. No USD
/// type crosses into it, and rig targets arrive already resolved to the
/// rig program's host input and op output indices. Every cross-reference
/// is an index into one of BrainDesc's arrays. Times are seconds as
/// authored. Arrays keep authored order, which breaks ties.

#include "brainBinary/program.h"

#include <cstdint>
#include <string>
#include <vector>

namespace brain {

struct DescRef {
    enum class Kind : uint8_t { None, Const, Slot, NodeOutput };
    Kind kind = Kind::None;
    uint32_t index = 0;  // slot index, or node index
    uint32_t output = 0; // NodeOutput: which output of the node
    Value constant;

    static DescRef Const(const Value &v) { DescRef r; r.kind = Kind::Const; r.constant = v; return r; }
    static DescRef Slot(uint32_t slot) { DescRef r; r.kind = Kind::Slot; r.index = slot; return r; }
    static DescRef Node(uint32_t node, uint32_t output = 0) { DescRef r; r.kind = Kind::NodeOutput; r.index = node; r.output = output; return r; }
};

struct SlotDesc {
    std::string label;
    ValueType type = ValueType::Float;
    Value initial;
    MergeRule merge = MergeRule::None;
};

struct SourceDesc {
    std::string label;
    SourceKind kind = SourceKind::Player;
    int32_t priority = 0;
    Arbitration arbitration = Arbitration::Override;
    bool enabled = true; // where it starts; Brain::SetSourceEnabled moves it
    bool upstream = false;
};

struct ChannelDesc {
    std::string label;
    ValueType type = ValueType::Float;
    ChannelDirection direction = ChannelDirection::In;
    ChannelSemantic semantic = ChannelSemantic::Custom;
    uint32_t slot = kNone;
    bool hasDefault = false;
    Value defaultValue;
    bool hasRange = false;
    float rangeMin = 0, rangeMax = 0;
};

struct NodeDesc {
    std::string label;
    std::string op; // brain:op, resolved through the brain op registry
    uint16_t opVersion = 1;
    /// One per op input, in the op's input order. Kind::None takes the
    /// op's default for that input. Fewer entries than inputs: the rest
    /// take defaults.
    std::vector<DescRef> inputs;
};

/// `slot:x.connect = <node output or slot>`: the brain writing its own slot.
struct SlotWriteDesc {
    DescRef source;
    uint32_t slot = kNone;
};

struct MachineDesc {
    std::string label;
    uint32_t initialState = kNone;
    uint32_t parentState = kNone;
    uint32_t maxTransitionsPerTick = 1; // 1 .. kMaxTransitionsPerTick
};

struct StateDesc {
    std::string label;
    uint32_t machine = kNone;
    double minDuration = 0;
    bool resetOnEnter = true;
    std::vector<uint32_t> onEnter, onUpdate, onExit; // output indices
};

struct TransitionDesc {
    std::string label;
    uint32_t from = kNone; // the parent State
    uint32_t to = kNone;
    bool fromAny = false;
    DescRef guard;
    int32_t priority = 0;
    double blendTime = 0.2;
    BlendCurve curve = BlendCurve::Smoothstep;
    BlendMode mode = BlendMode::Crossfade;
    bool interruptible = true;
};

/// An output prim; same fields as OutputDef, with authored seconds.
struct OutputDesc {
    std::string label;
    OutputKind kind = OutputKind::RigBinding;

    DescRef source;
    uint32_t rigInput = kNone;
    uint8_t hostKind = 0;
    TargetKind targetKind = TargetKind::Control;
    Space space = Space::Character;
    DescRef weight;
    double smoothing = 0;
    bool holdOnExit = false;
    double value = 1;
    double fadeTime = 0.15;
    double rangeMin = 0, rangeMax = 1;

    DescRef trigger;
    EventEdge edge = EventEdge::Rising;
    double window = 0;
    std::vector<uint32_t> payloadSlots;

    LocomotionMode mode = LocomotionMode::Capsule;
    DescRef move;
    uint32_t rootInput = kNone;
    uint8_t rootHostKind = 0;
    double maxSpeed = 5, maxAccel = 10, turnRate = 540;
    bool deterministic = true;
};

struct TapDesc {
    std::string label;
    uint32_t rigOpOutput = kNone;
    /// The tapped value's type as the scene walk read it from the rig's
    /// registered type, checked against the slot's type.
    ValueType type = ValueType::Bool;
    uint32_t slot = kNone;
    TapReduce reduce = TapReduce::Latest;
    float confidence = 1;
};

struct SensorDesc {
    std::string label;
    SensorKind kind = SensorKind::Sight;
    double range = 15, fov = 110, rate = 10;
    uint32_t originInput = kNone;
    std::vector<std::string> filterTags;
    uint32_t resultSlot = kNone;
};

struct GoalDesc {
    std::string label;
    DescRef score;
    double weight = 1;
    double commitTime = 1;
    uint32_t enterState = kNone;
};

struct BrainDesc {
    std::string label;
    double tickRate = 60;
    uint64_t seed = 0;
    uint32_t formatVersion = kBrainFormatVersion;
    uint32_t entryMachine = kNone;
    RigPin rig;
    /// Host input and op output counts of the rig the indices were
    /// resolved against (0, 0 for a brain bound to no rig); every
    /// rigInput / rootInput / originInput / rigOpOutput must be below them.
    uint32_t rigInputCount = 0, rigOpOutputCount = 0;

    double manipReleaseBlend = 0.2;
    uint32_t manipHeldSlot = kNone;

    std::vector<SlotDesc> slots;
    std::vector<SourceDesc> sources;
    std::vector<ChannelDesc> channels;
    std::vector<NodeDesc> nodes;
    std::vector<SlotWriteDesc> slotWrites;
    std::vector<MachineDesc> machines;
    std::vector<StateDesc> states;
    std::vector<TransitionDesc> transitions;
    std::vector<OutputDesc> outputs;
    std::vector<TapDesc> taps;
    std::vector<SensorDesc> sensors;
    std::vector<GoalDesc> goals;
};

} // namespace brain

#endif
