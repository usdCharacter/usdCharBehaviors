#ifndef USDBRAIN_TRANSLATORS_CORE_PORTABLE_H
#define USDBRAIN_TRANSLATORS_CORE_PORTABLE_H

/// The shared analysis passes every translator runs first. BuildPortable
/// classifies every element of a BrainDesc by the spec's portable-subset
/// table, reports what is dropped or lossy, and returns the portable part
/// as a small neutral model (PortableBrain) the target writers turn into
/// engine assets:
///
/// - parameters: the blackboard slots the portable part reads, each with
///   what fed it in the brain (a channel, or something the engine will not
///   run: a tap, a sensor, logic), so a target can say who writes it;
/// - one flattened state machine: the entry machine with nested machines
///   expanded into leaf states, each leaf's transitions in the runtime's
///   check order (priority high to low, authored order, fromAny merged);
/// - guards as expression trees of comparisons and boolean logic only;
/// - layer drives, events, locomotion and input actions with the states
///   that hold them.
///
/// The model says what the brain means at the portable level; how it is
/// written is each target's business. Exact runtime rules the target must
/// reproduce (or report lost) are in docs/tick.md.

#include "translators/core/translator.h"

#include <cstdint>
#include <string>
#include <vector>

namespace brainXlate {

inline constexpr uint32_t kNone = brain::kNone;

enum class CmpOp : uint8_t { Less, LessEqual, Greater, GreaterEqual, Equal, NotEqual };

/// "<", "<=", ">", ">=", "==", "!=".
const char *CmpOpSymbol(CmpOp op);

/// A guard: comparisons and boolean logic over parameters and constants.
struct Expr {
    enum class Kind : uint8_t {
        True,
        False,
        Param,  // a parameter: bool for a boolean leaf, float as a Cmp operand
        Number, // a float constant, as a Cmp operand
        Not,
        And,
        Or,
        Xor,
        Cmp,
    };
    Kind kind = Kind::True;
    uint32_t param = kNone; // Param: index into PortableBrain::params
    float number = 0;       // Number
    CmpOp op = CmpOp::Less; // Cmp
    std::vector<Expr> args; // Not: 1; And, Or, Xor, Cmp: 2

    static Expr Constant(bool value);
    static Expr Parameter(uint32_t param);
    static Expr Float(float value);
    static Expr Unary(Kind kind, Expr a);
    static Expr Binary(Kind kind, Expr a, Expr b);
    static Expr Compare(CmpOp op, Expr a, Expr b);
};

/// A literal of a guard in disjunctive normal form: a bool parameter that
/// must be true (or false), or a comparison of a float parameter with a
/// constant or a second float parameter.
struct Literal {
    enum class Kind : uint8_t { BoolParam, CmpConst, CmpParams, True, False };
    Kind kind = Kind::True;
    uint32_t param = kNone;
    bool value = true;      // BoolParam
    CmpOp op = CmpOp::Less; // CmpConst, CmpParams: param op (number | param2)
    float number = 0;
    uint32_t param2 = kNone;
};

/// \p expr as an OR of ANDs. Negations are pushed to the leaves (a negated
/// comparison flips its operator, exactly for non-NaN values; the guard
/// semantics of a NaN are not kept, see the README). False when the form
/// would need more than \p maxTerms conjunctions. An empty result is
/// "never"; a result with one empty conjunction is "always".
bool ToDnf(const Expr &expr, size_t maxTerms,
           std::vector<std::vector<Literal>> *out);

enum class ParamFeed : uint8_t {
    None,      // nothing writes it: a constant initial value
    Channel,   // an In channel
    Tap,       // a TapBinding (dropped: game code writes it)
    Sensor,    // a Sensor (dropped: game code writes it)
    SlotWrite, // brain logic (dropped: game code writes it)
    Held,      // the manip held flag (dropped)
    External,  // no slot: a guard that could not be translated
};

const char *ParamFeedName(ParamFeed feed);

struct Param {
    uint32_t slot = kNone;
    std::string name;   // engine identifier, stable per id
    std::string label;  // the slot label
    std::string id;
    brain::ValueType type = brain::ValueType::Bool;
    brain::Value initial;
    ParamFeed feed = ParamFeed::None;
    uint32_t channel = kNone; // Channel: the channel index
    /// True when the engine-side game code must write it (every feed but
    /// Channel and None).
    bool external = false;
};

/// A leaf state of the flattened entry machine.
struct FlatState {
    std::string label;  // the leaf state's BrainDesc label
    std::string name;   // engine name, stable per id
    std::string id;
    /// BrainDesc states from the entry machine's state down to the leaf.
    std::vector<uint32_t> chain;
};

struct FlatTransition {
    uint32_t desc = kNone;  // BrainDesc transition
    uint32_t from = kNone, to = kNone; // flat states
    /// The BrainDesc state whose minDuration gates it (the source state
    /// at the transition's own level) and that minimum in ticks.
    uint32_t gate = kNone;
    uint32_t minTicks = 0;
    /// The machine level: 0 for the entry machine, 1 for a machine nested
    /// in one of its states, ...
    uint32_t depth = 0;
    Expr guard;              // Kind::True for "always"
    bool externalGuard = false; // the guard became external parameter guardParam
    uint32_t guardParam = kNone;
    double blendTime = 0;
    uint32_t blendTicks = 0;
    brain::BlendCurve curve = brain::BlendCurve::Smoothstep;
    brain::BlendMode mode = brain::BlendMode::Crossfade;
    bool interruptible = true;
    std::string id;          // the transition's id, "@<from label>" for a fromAny copy
    std::string name;        // engine name, stable per id
    std::string label;       // the BrainDesc label
};

struct FlatMachine {
    bool present = false;
    uint32_t desc = kNone;      // the entry machine
    std::string label, name, id;
    uint32_t initial = kNone;   // flat state
    uint32_t maxTransitionsPerTick = 1;
    std::vector<FlatState> states;
    std::vector<FlatTransition> transitions;
    /// Per flat state, its transitions in check order (indices into
    /// transitions): outer machine levels first, then priority high to low
    /// and authored order within a level.
    std::vector<std::vector<uint32_t>> checkOrder;
    /// Machine levels below the entry machine (0 when nothing is nested).
    uint32_t nestedDepth = 0;
};

/// Which states make an output active (docs/tick.md, output activation).
struct Holders {
    bool always = false;            // no state names it
    std::vector<uint32_t> hold;     // BrainDesc states: onEnter and onUpdate
    std::vector<uint32_t> onExit;   // BrainDesc states: onExit
};

struct PLayer {
    uint32_t output = kNone;
    std::string label, name, id;
    uint32_t sourceParam = kNone; // float parameter, or kNone for `value`
    double value = 1;
    double rangeMin = 0, rangeMax = 1;
    double fadeTime = 0;
    uint32_t fadeTicks = 0;
    uint32_t rigInput = kNone;
    std::string rigInputName;
    bool hasClip = false;
    Holders holders;
};

struct PEvent {
    uint32_t output = kNone;
    std::string label, name, id;
    Expr trigger;
    bool externalTrigger = false;
    uint32_t triggerParam = kNone; // externalTrigger: the bool parameter
    brain::EventEdge edge = brain::EventEdge::Rising;
    double window = 0;
    uint32_t windowTicks = 0;
    std::vector<uint32_t> payload; // parameters
    Holders holders;
};

struct PLocomotion {
    uint32_t output = kNone;
    std::string label, name, id;
    brain::LocomotionMode mode = brain::LocomotionMode::Capsule;
    uint32_t moveParam = kNone; // float2 (x, z) or float3
    double maxSpeed = 5, maxAccel = 10, turnRate = 540;
    Holders holders;
};

/// A RigBinding (or LayerDrive target) and whether the engine can evaluate
/// it, per "The rig is the limit".
struct PRigTarget {
    uint32_t output = kNone;
    std::string label, name, id;
    brain::OutputKind kind = brain::OutputKind::RigBinding;
    brain::TargetKind targetKind = brain::TargetKind::Control;
    uint32_t rigInput = kNone;
    std::string rigInputName;
    uint8_t hostKind = 0;
    bool maps = false;
    std::string engineObject; // what it maps to in the engine
    std::string why;          // when it does not map
    uint32_t sourceParam = kNone;
    Holders holders;
};

struct PBinding {
    std::string name;     // the binding instance name
    std::string device;
    std::string trigger;
    float deadzone = 0.15f, holdTime = 0.3f, tapTime = 0.2f;
    std::vector<std::string> modifiers;
    uint32_t context = kNone; // index into PortableBrain::contexts
};

struct PAction {
    uint32_t channel = kNone;
    std::string label, name, id;
    brain::ValueType type = brain::ValueType::Float;
    brain::ChannelSemantic semantic = brain::ChannelSemantic::Custom;
    bool hasRange = false;
    float rangeMin = 0, rangeMax = 0;
    brain::Value defaultValue;
    uint32_t param = kNone;
    std::vector<PBinding> bindings;
};

struct PContext {
    std::string label, name, id;
    int32_t priority = 0;
    bool consumes = true;
    bool active = false;
    uint32_t activeWhenAction = kNone; // index into actions (an Out channel there)
    uint32_t activeWhenParam = kNone;  // the bool parameter it follows
};

struct PortableBrain {
    std::string label, id, name;
    double tickRate = 60;
    std::string upAxis = "Y";
    double metersPerUnit = 1;
    std::vector<Param> params;
    FlatMachine machine;
    std::vector<PLayer> layers;
    std::vector<PEvent> events;
    std::vector<PLocomotion> locomotion;
    std::vector<PRigTarget> rigTargets;
    std::vector<PAction> actions;
    std::vector<PContext> contexts;
};

/// What one target can express, for the shared passes.
struct TargetTraits {
    std::string engine;           // "godot", ...: hint namespace and report
    /// Identifier rules: names are made of [A-Za-z0-9_], never start with a
    /// digit, and are unique within each kind.
    bool supportsNested = false;  // nested machines kept as nested (unused: flattened)
    /// The capability table of "The rig is the limit" for this engine.
    const struct RigCapabilityTable *rig = nullptr;
};

/// Runs every shared pass. Fills \p brain and adds the shared entries to
/// \p report (translated, dropped, lossy, unverified, runPathRequired).
/// The target adds its own entries afterwards. Returns false only for a
/// description that cannot be analysed (an index out of range); the
/// reason is in report->errors.
bool BuildPortable(const brain::BrainDesc &desc,
                   const TranslateContext &context, const TargetTraits &traits,
                   PortableBrain *brain, TranslateReport *report);

/// How a target spells a condition in text.
struct ExprSyntax {
    const char *andOp = " and ";
    const char *orOp = " or ";
    const char *notOp = "not ";
    const char *xorOp = " != ";
    const char *trueText = "true";
    const char *falseText = "false";
    const char *paramPrefix = "";
};

/// \p expr as text, fully parenthesised; parameters by their names,
/// constants as the shortest decimal that reads back as the brain's float.
std::string PrintExpr(const Expr &expr, const PortableBrain &brain,
                      const ExprSyntax &syntax);

/// The stable id of an element: its brain:id from the context, else
/// "label:<label>" (reported once by BuildPortable).
std::string ElementId(const std::vector<ElementInfo> &infos, uint32_t index,
                      const std::string &label);

/// \p text as an identifier: [A-Za-z0-9_], a leading '_' when it would
/// start with a digit, "_" for an empty text.
std::string Identifier(const std::string &text);

/// "Main/Ground/ToJump" -> "Ground_ToJump" style names: the last \p parts
/// components of a label joined with '_'.
std::string LabelTail(const std::string &label, int parts);

/// FNV-1a 64 of \p text.
uint64_t Fnv1a64(const std::string &text);

} // namespace brainXlate

#endif
