#include "brainLoader/loader.h"

#include "brainBinary/hostKinds.h"
#include "brainLoader/schemaTokens.h"
#include "brainOps/ops.h"

#include <pxr/base/gf/quatf.h>
#include <pxr/base/gf/vec2d.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/base/vt/array.h>
#include <pxr/usd/sdf/attributeSpec.h>
#include <pxr/usd/sdf/relationshipSpec.h>
#include <pxr/usd/sdf/types.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/primDefinition.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/relationship.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <map>
#include <set>
#include <tuple>

PXR_NAMESPACE_USING_DIRECTIVE

namespace brainLoader {

namespace {

using brain::DescRef;
using brain::kNone;
using brain::Value;
using brain::ValueType;

/// An output prim that exists but cannot be expressed yet: references to
/// it are dropped, with the warning its own prim got.
constexpr uint32_t kSkipped = 0xfffffffeu;

Usd_PrimFlagsPredicate
ChildPredicate()
{
    return UsdTraverseInstanceProxies(UsdPrimDefaultPredicate);
}

/// The Sdf type name of a slot, LogicNode parameter or channel default
/// of brain type \p type (an event is held as a bool).
SdfValueTypeName
SdfTypeOf(ValueType type)
{
    switch (type) {
    case ValueType::Bool:
    case ValueType::Event: return SdfValueTypeNames->Bool;
    case ValueType::Int: return SdfValueTypeNames->Int;
    case ValueType::Float: return SdfValueTypeNames->Float;
    case ValueType::Float2: return SdfValueTypeNames->Float2;
    case ValueType::Float3: return SdfValueTypeNames->Float3;
    case ValueType::Quatf: return SdfValueTypeNames->Quatf;
    }
    return SdfValueTypeName();
}

bool
SlotTypeOf(const SdfValueTypeName &name, ValueType *type)
{
    for (const ValueType candidate :
         {ValueType::Bool, ValueType::Int, ValueType::Float, ValueType::Float2,
          ValueType::Float3, ValueType::Quatf})
        if (name == SdfTypeOf(candidate)) {
            *type = candidate;
            return true;
        }
    return false;
}

const char *const kSlotTypeList = "bool, int, float, float2, float3, quatf";

/// What a relationship target or a connection source is.
enum class TargetKind : uint8_t {
    Missing,
    Slot,
    NodeOutput,
    BrainPrim,
    BrainProperty,
    RigPrim,
    RigProperty,
};

struct Target {
    TargetKind kind = TargetKind::Missing;
    UsdPrim prim;
    UsdAttribute attr;
    std::string described;
};

/// Where the walk is when it meets a prim.
struct Context {
    enum class Kind : uint8_t { Root, Machine, State, Leaf } kind = Kind::Root;
    uint32_t index = kNone; // the machine or state
    std::string parentType; // for messages
};

class Walk {
public:
    Walk(const UsdStagePtr &stage, const UsdPrim &root, RigResolver *resolver,
         brain::BrainDesc *desc, BrainPaths *paths,
         std::vector<LoadDiagnostic> *diagnostics)
        : _stage(stage), _root(root), _rootPath(root.GetPath()),
          _resolver(resolver), d(*desc), _paths(*paths), _diags(*diagnostics),
          t(Tokens())
    {
    }

    bool Run()
    {
        d = brain::BrainDesc();
        _paths = BrainPaths();
        _paths.root = _rootPath;
        d.label = _rootPath.GetString();
        _all.push_back(_root);
        Context context;
        context.parentType = t.BrainRoot.GetString();
        _Collect(_root, context);
        for (const UsdPrim &prim : _all)
            _CheckProperties(prim);
        _CheckIds();
        _NoteInputProfile();
        _Root();
        _Slots();
        _NodeOps();
        _Sources();
        _Channels();
        _Nodes();
        _SlotWrites();
        _Outputs();
        _Machines();
        _States();
        _Transitions();
        _Entry();
        _Taps();
        _Sensors();
        _Goals();
        _SafetyAndBridges();
        _CheckWriters();
        return !_failed;
    }

private:
    // --- reporting ----------------------------------------------------------

    void _Add(Severity severity, const char *code, const SdfPath &path,
              const std::string &message)
    {
        if (severity == Severity::Error)
            _failed = true;
        if (!_reported.emplace(uint8_t(severity), code, path, message).second)
            return;
        LoadDiagnostic diagnostic;
        diagnostic.severity = severity;
        diagnostic.code = code;
        diagnostic.path = path;
        diagnostic.message = message;
        _diags.push_back(std::move(diagnostic));
    }
    void _Error(const char *code, const SdfPath &path, const std::string &message)
    {
        _Add(Severity::Error, code, path, message);
    }
    void _Warn(const char *code, const SdfPath &path, const std::string &message)
    {
        _Add(Severity::Warning, code, path, message);
    }
    void _Info(const char *code, const SdfPath &path, const std::string &message)
    {
        _Add(Severity::Info, code, path, message);
    }
    void _NotCompiled(const SdfPath &path, const std::string &what)
    {
        _Warn("not-compiled", path, "not compiled in this version: " + what);
    }

    static SdfPath _At(const UsdPrim &prim, const TfToken &property)
    {
        return prim.GetPath().AppendProperty(property);
    }

    /// The prim's path relative to the BrainRoot.
    std::string _Label(const SdfPath &path) const
    {
        return path.MakeRelativePath(_rootPath).GetString();
    }

    static std::string _TypeOrTypeless(const UsdPrim &prim)
    {
        const std::string type = prim.GetTypeName().GetString();
        return type.empty() ? "a typeless prim" : "a " + type + " prim";
    }

    // --- pass 1: discovery --------------------------------------------------

    bool _IsBrainType(const TfToken &type) const
    {
#define BRAINLOADER_IS_TYPE(identifier, text)                                \
    if (type == t.identifier)                                                \
        return true;
        BRAINLOADER_PRIM_TYPE_TOKENS(BRAINLOADER_IS_TYPE)
#undef BRAINLOADER_IS_TYPE
        return false;
    }

    bool _IsOutputType(const TfToken &type) const
    {
        return type == t.BrainRigBinding || type == t.BrainLayerDrive ||
               type == t.BrainLocomotion || type == t.BrainEvent;
    }

    void _Placement(const UsdPrim &prim, const std::string &livesUnder,
                    const Context &context)
    {
        _Error("placement", prim.GetPath(),
               "a " + prim.GetTypeName().GetString() + " lives under " +
                   livesUnder + ", not under " +
                   (context.parentType.empty() ? "a typeless prim"
                                               : context.parentType));
    }

    void _Collect(const UsdPrim &parent, const Context &context)
    {
        for (const UsdPrim &prim : parent.GetFilteredChildren(ChildPredicate())) {
            const TfToken type = prim.GetTypeName();
            if (type == t.Scope) {
                _Collect(prim, context);
                continue;
            }
            Context below;
            below.kind = Context::Kind::Leaf;
            below.parentType = type.GetString();
            if (!_IsBrainType(type)) {
                if (TfStringStartsWith(type.GetString(), "Brain"))
                    _Error("unknown-type", prim.GetPath(),
                           type.GetString() +
                               " is not a registered concrete brain prim type");
                else
                    _Error("foreign-prim", prim.GetPath(),
                           _TypeOrTypeless(prim) + " under BrainRoot " +
                               _rootPath.GetString() +
                               ": only Brain* prims, and Scope prims that "
                               "group them, live under a BrainRoot");
                _Collect(prim, below);
                continue;
            }
            const bool atRoot = context.kind == Context::Kind::Root;
            bool placed = true;
            if (type == t.BrainRoot || type == t.BrainInteractionPoint) {
                _Error("placement", prim.GetPath(),
                       "a " + type.GetString() +
                           " does not live under a BrainRoot (" +
                           _rootPath.GetString() + ")");
                // Its subtree belongs to it, not to this brain.
                continue;
            } else if (type == t.BrainStateMachine) {
                placed = atRoot || context.kind == Context::Kind::State;
                if (!placed)
                    _Placement(prim,
                               t.BrainRoot.GetString() + " or " +
                                   t.BrainState.GetString(),
                               context);
            } else if (type == t.BrainState) {
                placed = context.kind == Context::Kind::Machine;
                if (!placed)
                    _Placement(prim, t.BrainStateMachine.GetString(), context);
            } else if (type == t.BrainTransition) {
                placed = context.kind == Context::Kind::State;
                if (!placed)
                    _Placement(prim, t.BrainState.GetString(), context);
            } else if (!atRoot) {
                // Reported, and still read: what it writes and names is
                // checked like any other prim's.
                _Placement(prim, t.BrainRoot.GetString(), context);
            }
            _all.push_back(prim);
            if (!placed) {
                _Collect(prim, below);
                continue;
            }
            const SdfPath path = prim.GetPath();
            if (type == t.BrainStateMachine) {
                const uint32_t index = uint32_t(_machines.size());
                _machines.push_back(prim);
                _machineParent.push_back(
                    context.kind == Context::Kind::State ? context.index : kNone);
                _machineIndex[path] = index;
                if (context.kind == Context::Kind::State) {
                    if (_stateChild[context.index] != kNone)
                        _Error("structure", path,
                               "a State takes one nested StateMachine, and <" +
                                   _states[context.index].GetPath().GetString() +
                                   "> already has <" +
                                   _machines[_stateChild[context.index]]
                                       .GetPath()
                                       .GetString() +
                                   ">");
                    else
                        _stateChild[context.index] = index;
                }
                below.kind = Context::Kind::Machine;
                below.index = index;
            } else if (type == t.BrainState) {
                const uint32_t index = uint32_t(_states.size());
                _states.push_back(prim);
                _stateMachine.push_back(context.index);
                _stateChild.push_back(kNone);
                _stateIndex[path] = index;
                below.kind = Context::Kind::State;
                below.index = index;
            } else if (type == t.BrainTransition) {
                _transitions.push_back(prim);
                _transitionFrom.push_back(context.index);
            } else if (type == t.BrainIntentSource) {
                _sources.push_back(prim);
            } else if (type == t.BrainIntentChannel) {
                _channels.push_back(prim);
            } else if (type == t.BrainLogicNode) {
                _nodeIndex[path] = uint32_t(_nodes.size());
                _nodes.push_back(prim);
            } else if (type == t.BrainBlackboard) {
                _blackboards.push_back(prim);
            } else if (type == t.BrainTapBinding) {
                _taps.push_back(prim);
            } else if (type == t.BrainSensor) {
                _sensors.push_back(prim);
            } else if (type == t.BrainGoal) {
                _goals.push_back(prim);
            } else if (_IsOutputType(type)) {
                _outputIndex[path] = uint32_t(_outputs.size());
                _outputs.push_back(prim);
            } else if (type == t.BrainSafety) {
                _safeties.push_back(prim);
            } else if (type == t.BrainHardwareBridge) {
                _bridges.push_back(prim);
            } else if (type == t.BrainInputMap || type == t.BrainInputContext) {
                ++_inputProfilePrims;
            }
            _Collect(prim, below);
        }
    }

    // --- authored properties against the schema ---------------------------

    static bool _IsInputProfile(const UsdPrim &prim)
    {
        const TfToken type = prim.GetTypeName();
        return type == Tokens().BrainInputMap ||
               type == Tokens().BrainInputContext;
    }

    void _BadToken(const SdfPath &path, const TfToken &name,
                   const TfToken &value, const VtTokenArray &allowed)
    {
        std::string list;
        for (const TfToken &token : allowed)
            list += (list.empty() ? "" : ", ") + token.GetString();
        _Error("bad-token", path,
               name.GetString() + " = \"" + value.GetString() +
                   "\" is not one of " + list);
    }

    /// Reports targets or connections authored in \p layer that did not
    /// survive composition: OpenUSD drops a path that lies outside the
    /// reference or payload that brings the prim in.
    bool _LostTargets(const UsdProperty &property, const SdfListOp<SdfPath> &list,
                      const SdfLayerHandle &layer, const char *what)
    {
        SdfPathVector authored = list.GetExplicitItems();
        for (const SdfPathVector &items :
             {list.GetAddedItems(), list.GetPrependedItems(),
              list.GetAppendedItems()})
            authored.insert(authored.end(), items.begin(), items.end());
        if (authored.empty())
            return false;
        _lost.insert(property.GetPath());
        _Error("lost-target", property.GetPath(),
               property.GetName().GetString() + " names <" +
                   authored.front().GetString() + "> in " +
                   layer->GetDisplayName() + ", but no " + what +
                   " survive composition: the path lies outside the "
                   "reference or payload that brings this prim in");
        return true;
    }

    void _CheckLostRelationship(const UsdRelationship &rel, size_t composed)
    {
        if (composed)
            return;
        for (const SdfPropertySpecHandle &spec : rel.GetPropertyStack()) {
            if (spec->GetSpecType() != SdfSpecTypeRelationship)
                continue;
            SdfListOp<SdfPath> list;
            if (spec->HasField(SdfFieldKeys->TargetPaths, &list) &&
                _LostTargets(rel, list, spec->GetLayer(), "targets"))
                return;
        }
    }

    void _CheckLostConnections(const UsdAttribute &attr, size_t composed)
    {
        if (composed)
            return;
        for (const SdfPropertySpecHandle &spec : attr.GetPropertyStack()) {
            if (spec->GetSpecType() != SdfSpecTypeAttribute)
                continue;
            SdfListOp<SdfPath> list;
            if (spec->HasField(SdfFieldKeys->ConnectionPaths, &list) &&
                _LostTargets(attr, list, spec->GetLayer(), "connections"))
                return;
        }
    }

    bool _HasLost(const SdfPath &path) const
    {
        return _lost.count(path) != 0;
    }

    void _CheckProperties(const UsdPrim &prim)
    {
        if (_IsInputProfile(prim))
            return; // the input profile is not compiled
        const UsdPrimDefinition &definition = prim.GetPrimDefinition();
        const TfTokenVector &schemaNames = definition.GetPropertyNames();
        const TfToken type = prim.GetTypeName();
        for (const UsdProperty &property : prim.GetAuthoredProperties()) {
            const TfToken &name = property.GetName();
            if (std::find(schemaNames.begin(), schemaNames.end(), name) !=
                schemaNames.end()) {
                _CheckSchemaProperty(prim, property, definition);
                continue;
            }
            const std::string &text = name.GetString();
            if (type == t.BrainBlackboard &&
                TfStringStartsWith(text, t.slotPrefix.GetString()))
                continue; // _Slots
            if (type == t.BrainLogicNode &&
                (TfStringStartsWith(text, t.inputsPrefix.GetString()) ||
                 TfStringStartsWith(text, t.outputsPrefix.GetString())))
                continue; // _Nodes
            if (type == t.BrainIntentChannel && name == t.channelDefault)
                continue; // _Channels
            std::vector<std::string> candidates;
            for (const TfToken &schemaName : schemaNames)
                candidates.push_back(schemaName.GetString());
            const std::vector<std::string> near =
                NearestNames(text, candidates, 1);
            _Error("unknown-property", property.GetPath(),
                   text + " is not a property of " + type.GetString() +
                       (near.empty() ? std::string()
                                     : "; did you mean " + near.front() + "?"));
        }
    }

    void _CheckSchemaProperty(const UsdPrim &prim, const UsdProperty &property,
                              const UsdPrimDefinition &definition)
    {
        const TfToken &name = property.GetName();
        const SdfPath path = property.GetPath();
        const bool isRelationship =
            definition.GetSpecType(name) == SdfSpecTypeRelationship;
        const SdfPropertySpecHandleVector stack = property.GetPropertyStack();
        for (const SdfPropertySpecHandle &spec : stack) {
            if ((spec->GetSpecType() == SdfSpecTypeRelationship) ==
                isRelationship)
                continue;
            _Error("wrong-kind", path,
                   name.GetString() + " is " +
                       (isRelationship ? "a relationship" : "an attribute") +
                       " in the schema but authored as " +
                       (isRelationship ? "an attribute" : "a relationship") +
                       " in " + spec->GetLayer()->GetDisplayName());
            return;
        }
        if (isRelationship) {
            const UsdRelationship rel = prim.GetRelationship(name);
            SdfPathVector targets;
            rel.GetTargets(&targets);
            _CheckLostRelationship(rel, targets.size());
            return;
        }
        const UsdPrimDefinition::Attribute attrDef =
            definition.GetAttributeDefinition(name);
        const SdfValueTypeName wantType = attrDef.GetTypeName();
        const SdfVariability wantVariability = attrDef.GetVariability();
        for (const SdfPropertySpecHandle &spec : stack) {
            const SdfAttributeSpecHandle attrSpec =
                TfDynamic_cast<SdfAttributeSpecHandle>(spec);
            if (!attrSpec)
                continue;
            const std::string where = spec->GetLayer()->GetDisplayName();
            if (attrSpec->GetTypeName() != wantType)
                _Error("wrong-type", path,
                       name.GetString() + " is authored as " +
                           attrSpec->GetTypeName().GetAsToken().GetString() +
                           " in " + where + "; the schema says " +
                           wantType.GetAsToken().GetString());
            if (attrSpec->HasField(SdfFieldKeys->Variability) &&
                attrSpec->GetVariability() != wantVariability)
                _Error("wrong-variability", path,
                       name.GetString() + " is authored as " +
                           (attrSpec->GetVariability() == SdfVariabilityUniform
                                ? "uniform"
                                : "varying") +
                           " in " + where + "; the schema says " +
                           (wantVariability == SdfVariabilityUniform
                                ? "uniform"
                                : "varying"));
        }
        const UsdAttribute attr = prim.GetAttribute(name);
        std::vector<double> times;
        attr.GetTimeSamples(&times);
        if (!times.empty()) {
            if (wantVariability == SdfVariabilityUniform)
                _Error("wrong-variability", path,
                       name.GetString() +
                           " is uniform and cannot carry time samples");
            else
                _Warn("time-samples", path,
                      name.GetString() + " carries " +
                          std::to_string(times.size()) +
                          " time sample(s); time samples are not compiled in "
                          "this version, and the value at " +
                          (_HasDefault(attr) ? std::string("the default time")
                                             : "the earliest sample") +
                          " is used");
        }
        VtTokenArray allowed;
        if (attrDef.GetMetadata(SdfFieldKeys->AllowedTokens, &allowed) &&
            !allowed.empty()) {
            std::vector<UsdTimeCode> at(times.begin(), times.end());
            at.insert(at.begin(), UsdTimeCode::Default());
            for (const UsdTimeCode time : at) {
                if (time.IsDefault() && !_HasDefault(attr))
                    continue;
                VtValue value;
                if (!attr.Get(&value, time))
                    continue;
                VtTokenArray tokens;
                if (value.IsHolding<TfToken>())
                    tokens.push_back(value.UncheckedGet<TfToken>());
                else if (value.IsHolding<VtTokenArray>())
                    tokens = value.UncheckedGet<VtTokenArray>();
                for (const TfToken &token : tokens)
                    if (std::find(allowed.begin(), allowed.end(), token) ==
                        allowed.end())
                        _BadToken(path, name, token, allowed);
            }
        }
        SdfPathVector connections;
        attr.GetConnections(&connections);
        _CheckLostConnections(attr, connections.size());
        const TfToken type = prim.GetTypeName();
        const bool connectable =
            (type == t.BrainRigBinding && name == t.weight) ||
            (type == t.BrainLayerDrive && name == t.rate);
        if (!connections.empty() && !connectable)
            _Error("connection", path,
                   name.GetString() + " does not take a connection");
    }

    /// brain:id is unique within a BrainRoot.
    void _CheckIds()
    {
        std::map<std::string, SdfPath> seen;
        size_t authored = 0;
        for (const UsdPrim &prim : _all) {
            const UsdAttribute attr = prim.GetAttribute(t.id);
            std::string id;
            if (!attr || !attr.HasAuthoredValue() || !attr.Get(&id) ||
                id.empty())
                continue;
            ++authored;
            const auto inserted = seen.emplace(id, prim.GetPath());
            if (!inserted.second)
                _Error("duplicate-id", attr.GetPath(),
                       "brain:id \"" + id + "\" is also the id of <" +
                           inserted.first->second.GetString() +
                           ">; ids are unique within a BrainRoot");
        }
        if (authored)
            _Warn("id-not-compiled", _At(_root, t.id),
                  "not compiled in this version: brain:id (authored on " +
                      std::to_string(authored) +
                      " prim(s) of this brain); a compiled program carries "
                      "indices and debug labels only");
    }

    void _NoteInputProfile()
    {
        if (_inputProfilePrims)
            _Info("input-profile", _rootPath,
                  std::to_string(_inputProfilePrims) +
                      " BrainInputMap/BrainInputContext prim(s) are the "
                      "optional input profile; the compiler skips them by "
                      "design");
    }

    // --- reading values -----------------------------------------------------

    static bool _HasDefault(const UsdAttribute &attr)
    {
        for (const SdfPropertySpecHandle &spec : attr.GetPropertyStack())
            if (spec->HasDefaultValue())
                return true;
        return false;
    }

    /// The time an attribute is read at: the default, or the earliest
    /// sample of an attribute that has samples and no default.
    static UsdTimeCode _ReadTime(const UsdAttribute &attr)
    {
        if (attr.GetNumTimeSamples() > 0 && !_HasDefault(attr))
            return UsdTimeCode::EarliestTime();
        return UsdTimeCode::Default();
    }

    /// The attribute's value, or the schema fallback; \p value is left
    /// alone when there is neither or the authored type is another (the
    /// property check reported that).
    template <class T>
    bool _Read(const UsdPrim &prim, const TfToken &name, T *value)
    {
        const UsdAttribute attr = prim.GetAttribute(name);
        if (!attr)
            return false;
        VtValue held;
        if (!attr.Get(&held, _ReadTime(attr)) || !held.IsHolding<T>())
            return false;
        *value = held.UncheckedGet<T>();
        return true;
    }

    bool _Authored(const UsdPrim &prim, const TfToken &name)
    {
        const UsdAttribute attr = prim.GetAttribute(name);
        return attr && attr.HasAuthoredValue();
    }

    double _Double(const UsdPrim &prim, const TfToken &name, double fallback)
    {
        double value = fallback;
        _Read(prim, name, &value);
        return value;
    }

    bool _Bool(const UsdPrim &prim, const TfToken &name, bool fallback)
    {
        bool value = fallback;
        _Read(prim, name, &value);
        return value;
    }

    int _Int(const UsdPrim &prim, const TfToken &name, int fallback)
    {
        int value = fallback;
        _Read(prim, name, &value);
        return value;
    }

    /// Maps a token attribute through \p table. An unknown token fails
    /// the load; the property check reports the same message against the
    /// schema's allowedTokens, and the two are reported once.
    template <class E>
    E _Enum(const UsdPrim &prim, const TfToken &name,
            std::initializer_list<std::pair<TfToken, E>> table, E fallback,
            bool *mapped = nullptr)
    {
        TfToken value;
        if (mapped)
            *mapped = true;
        if (!_Read(prim, name, &value))
            return fallback;
        for (const auto &entry : table)
            if (entry.first == value)
                return entry.second;
        VtTokenArray allowed;
        const UsdPrimDefinition::Attribute attrDef =
            prim.GetPrimDefinition().GetAttributeDefinition(name);
        if (!attrDef ||
            !attrDef.GetMetadata(SdfFieldKeys->AllowedTokens, &allowed))
            for (const auto &entry : table)
                allowed.push_back(entry.first);
        _BadToken(_At(prim, name), name, value, allowed);
        if (mapped)
            *mapped = false;
        return fallback;
    }

    /// An attribute of a slot type as a brain value. False when it holds
    /// no value at the read time.
    static bool _ValueOf(const UsdAttribute &attr, ValueType type, Value *out)
    {
        VtValue held;
        if (!attr.Get(&held, _ReadTime(attr)))
            return false;
        switch (type) {
        case ValueType::Bool:
        case ValueType::Event:
            if (!held.IsHolding<bool>())
                return false;
            *out = type == ValueType::Bool
                       ? Value::Bool(held.UncheckedGet<bool>())
                       : Value::Event(held.UncheckedGet<bool>());
            return true;
        case ValueType::Int:
            if (!held.IsHolding<int>())
                return false;
            *out = Value::Int(held.UncheckedGet<int>());
            return true;
        case ValueType::Float:
            if (!held.IsHolding<float>())
                return false;
            *out = Value::Float(held.UncheckedGet<float>());
            return true;
        case ValueType::Float2: {
            if (!held.IsHolding<GfVec2f>())
                return false;
            const GfVec2f v = held.UncheckedGet<GfVec2f>();
            *out = Value::Float2(v[0], v[1]);
            return true;
        }
        case ValueType::Float3: {
            if (!held.IsHolding<GfVec3f>())
                return false;
            const GfVec3f v = held.UncheckedGet<GfVec3f>();
            *out = Value::Float3(v[0], v[1], v[2]);
            return true;
        }
        case ValueType::Quatf: {
            if (!held.IsHolding<GfQuatf>())
                return false;
            const GfQuatf q = held.UncheckedGet<GfQuatf>();
            const GfVec3f i = q.GetImaginary();
            *out = Value::Quatf(i[0], i[1], i[2], q.GetReal());
            return true;
        }
        }
        return false;
    }

    // --- targets -------------------------------------------------------------

    /// The BrainRoot \p prim belongs to: itself when it is one, else its
    /// nearest BrainRoot ancestor, else the empty path.
    SdfPath _Owner(UsdPrim prim) const
    {
        while (prim && !prim.IsPseudoRoot()) {
            if (prim.GetTypeName() == t.BrainRoot)
                return prim.GetPath();
            prim = prim.GetParent();
        }
        return SdfPath();
    }

    Target _Describe(const SdfPath &path) const
    {
        Target target;
        const UsdPrim prim = _stage->GetPrimAtPath(path.GetPrimPath());
        if (!prim || !prim.IsDefined()) {
            target.described = "nothing (no such prim)";
            return target;
        }
        const TfToken type = prim.GetTypeName();
        const bool inBrain = !_Owner(prim).IsEmpty() || _IsBrainType(type);
        target.prim = prim;
        if (path.IsPropertyPath()) {
            const UsdProperty property = prim.GetProperty(path.GetNameToken());
            if (!property || !property.IsDefined()) {
                target.prim = UsdPrim();
                target.described = "nothing (" + prim.GetPath().GetString() +
                                   " has no property " + path.GetName() + ")";
                return target;
            }
            const UsdAttribute attr = prim.GetAttribute(path.GetNameToken());
            if (attr && attr.IsDefined())
                target.attr = attr;
            const std::string attrType =
                target.attr
                    ? target.attr.GetTypeName().GetAsToken().GetString()
                    : std::string();
            if (target.attr && type == t.BrainBlackboard &&
                TfStringStartsWith(path.GetName(), t.slotPrefix.GetString())) {
                target.kind = TargetKind::Slot;
                target.described = "a " + attrType + " slot";
            } else if (target.attr && type == t.BrainLogicNode &&
                       TfStringStartsWith(path.GetName(),
                                          t.outputsPrefix.GetString())) {
                target.kind = TargetKind::NodeOutput;
                target.described = "a " + attrType + " LogicNode output";
            } else if (!inBrain) {
                target.kind = TargetKind::RigProperty;
                target.described = "a property of a prim outside the brain";
            } else {
                target.kind = TargetKind::BrainProperty;
                target.described =
                    "a property of " + _TypeOrTypeless(prim);
            }
            return target;
        }
        target.described = _TypeOrTypeless(prim);
        if (_IsBrainType(type))
            target.kind = TargetKind::BrainPrim;
        else if (!inBrain)
            target.kind = TargetKind::RigPrim;
        else
            target.kind = TargetKind::BrainProperty; // a Scope or foreign prim
        return target;
    }

    /// The composed targets of relationship \p name. Reports targets lost
    /// in composition and, for \p single, more than one target (the first
    /// is then used).
    SdfPathVector _Targets(const UsdPrim &prim, const TfToken &name,
                           bool single = true)
    {
        SdfPathVector targets;
        const UsdRelationship rel = prim.GetRelationship(name);
        if (!rel)
            return targets;
        rel.GetTargets(&targets);
        _CheckLostRelationship(rel, targets.size());
        if (single && targets.size() > 1) {
            _Error("too-many-targets", rel.GetPath(),
                   name.GetString() + " takes one target and has " +
                       std::to_string(targets.size()));
            targets.resize(1);
        }
        return targets;
    }

    void _Unresolved(const SdfPath &at, const TfToken &name, const char *verb,
                     const SdfPath &path, const Target &target)
    {
        _Error("unresolved-target", at,
               name.GetString() + " " + verb + " <" + path.GetString() +
                   ">, which is " + target.described);
    }

    void _WrongTarget(const SdfPath &at, const TfToken &name, const char *verb,
                      const SdfPath &path, const Target &target,
                      const std::string &takes)
    {
        _Error("wrong-target", at,
               name.GetString() + " " + verb + " <" + path.GetString() +
                   ">, which is " + target.described + "; it takes " + takes);
    }

    bool _SameBrain(const SdfPath &at, const TfToken &name, const char *verb,
                    const SdfPath &path, const Target &target)
    {
        if (_Owner(target.prim) == _rootPath)
            return true;
        _Error("cross-brain-target", at,
               name.GetString() + " " + verb + " <" + path.GetString() +
                   ">, which is not under this prim's BrainRoot <" +
                   _rootPath.GetString() + ">");
        return false;
    }

    static std::string _TypeList(std::initializer_list<ValueType> types)
    {
        std::string list;
        for (const ValueType type : types)
            list += (list.empty() ? "" : " or ") +
                    std::string(brain::ValueTypeName(type));
        return list;
    }

    static std::string _OpOutputs(const brain::OpInfo &op)
    {
        std::string list;
        for (int o = 0; o < op.outputCount; ++o)
            list += (list.empty() ? "" : ", ") + std::string(op.outputNames[o]);
        return list.empty() ? std::string(" (it has none)")
                            : " (it has " + list + ")";
    }

    /// Resolves \p path, the target of relationship or connection \p name
    /// at \p at, to a slot or a node output. \p types, when not empty, are
    /// the value types it may have. On success \p type is its value type.
    bool _ValueRef(const SdfPath &at, const TfToken &name, const char *verb,
                   const SdfPath &path, bool slotOnly,
                   std::initializer_list<ValueType> types, DescRef *ref,
                   ValueType *type)
    {
        const Target target = _Describe(path);
        if (target.kind == TargetKind::Missing) {
            _Unresolved(at, name, verb, path, target);
            return false;
        }
        const bool isSlot = target.kind == TargetKind::Slot;
        const bool isOutput = target.kind == TargetKind::NodeOutput;
        if (!isSlot && (slotOnly || !isOutput)) {
            _WrongTarget(at, name, verb, path, target,
                         slotOnly ? "a blackboard slot"
                                  : "a blackboard slot or a LogicNode output");
            return false;
        }
        if (!_SameBrain(at, name, verb, path, target))
            return false;
        ValueType valueType = ValueType::Float;
        DescRef resolved;
        if (isSlot) {
            const auto found = _slotIndex.find(path);
            if (found == _slotIndex.end()) {
                // The slot itself was refused, for its type.
                _Error("value-type", at,
                       name.GetString() + " " + verb + " <" + path.GetString() +
                           ">, which is " + target.described +
                           "; a slot is " + kSlotTypeList);
                return false;
            }
            resolved = DescRef::Slot(found->second);
            valueType = d.slots[found->second].type;
        } else {
            const auto found = _nodeIndex.find(path.GetPrimPath());
            const brain::OpInfo *op =
                found == _nodeIndex.end() ? nullptr : _nodeOps[found->second];
            if (!op) {
                // The node has no usable op; reported on the node.
                _failed = true;
                return false;
            }
            const std::string output =
                path.GetName().substr(t.outputsPrefix.GetString().size());
            int ordinal = -1;
            for (int o = 0; o < op->outputCount; ++o)
                if (output == op->outputNames[o])
                    ordinal = o;
            if (ordinal < 0) {
                _Error("unknown-output", at,
                       name.GetString() + " " + verb + " <" + path.GetString() +
                           ">, but op " + op->name + " has no output '" +
                           output + "'" + _OpOutputs(*op));
                return false;
            }
            resolved = DescRef::Node(found->second, uint32_t(ordinal));
            valueType = op->outputTypes[ordinal];
        }
        if (types.size() &&
            std::find(types.begin(), types.end(), valueType) == types.end()) {
            _Error("value-type", at,
                   name.GetString() + " " + verb + " <" + path.GetString() +
                       ">, which is " + target.described + "; it takes " +
                       _TypeList(types));
            return false;
        }
        *ref = resolved;
        if (type)
            *type = valueType;
        return true;
    }

    /// The single slot or node output relationship \p name targets. False
    /// when it has no target (an error when \p required) or the target
    /// does not resolve.
    bool _RelRef(const UsdPrim &prim, const TfToken &name, bool slotOnly,
                 std::initializer_list<ValueType> types, bool required,
                 DescRef *ref, ValueType *type = nullptr)
    {
        const SdfPathVector targets = _Targets(prim, name);
        if (targets.empty()) {
            if (required && !_HasLost(_At(prim, name)))
                _Error("missing-target", _At(prim, name),
                       "a " + prim.GetTypeName().GetString() + " needs a " +
                           name.GetString() + " target");
            return false;
        }
        return _ValueRef(_At(prim, name), name, "targets", targets.front(),
                         slotOnly, types, ref, type);
    }

    bool _RelSlot(const UsdPrim &prim, const TfToken &name,
                  std::initializer_list<ValueType> types, bool required,
                  uint32_t *slot)
    {
        DescRef ref;
        if (!_RelRef(prim, name, true, types, required, &ref))
            return false;
        *slot = ref.index;
        return true;
    }

    /// The index of the brain prim of type \p type that \p path names,
    /// through \p index; kNone with an error otherwise.
    uint32_t _PrimRef(const SdfPath &at, const TfToken &name, const SdfPath &path,
                      const TfToken &type,
                      const std::map<SdfPath, uint32_t> &index)
    {
        const Target target = _Describe(path);
        if (target.kind == TargetKind::Missing) {
            _Unresolved(at, name, "targets", path, target);
            return kNone;
        }
        if (target.kind != TargetKind::BrainPrim ||
            target.prim.GetTypeName() != type) {
            _WrongTarget(at, name, "targets", path, target,
                         "a " + type.GetString());
            return kNone;
        }
        if (!_SameBrain(at, name, "targets", path, target))
            return kNone;
        const auto found = index.find(path);
        if (found == index.end()) {
            // Misplaced, and reported as such.
            _failed = true;
            return kNone;
        }
        return found->second;
    }

    // --- rig targets ---------------------------------------------------------

    /// Resolves rig target \p path of relationship \p name to a host
    /// input. \p propertyAllowed says the schema lets it be a property.
    bool _RigInput(const UsdPrim &prim, const TfToken &name, const SdfPath &path,
                   bool propertyAllowed, RigTargetHint hint, uint32_t *index,
                   uint8_t *hostKind)
    {
        const SdfPath at = _At(prim, name);
        const Target target = _Describe(path);
        if (target.kind == TargetKind::Missing) {
            _Unresolved(at, name, "targets", path, target);
            return false;
        }
        if (target.kind != TargetKind::RigPrim &&
            !(propertyAllowed && target.kind == TargetKind::RigProperty)) {
            _WrongTarget(at, name, "targets", path, target,
                         propertyAllowed
                             ? "a rig prim outside the brain or a property of "
                               "one"
                             : "a rig prim outside the brain");
            return false;
        }
        if (!_RigBound(at, name, path))
            return false;
        std::string why;
        if (!_resolver->FindHostInput(path, hint, index, hostKind, &why)) {
            *index = kNone;
            _Error("rig-target", at,
                   name.GetString() + " targets <" + path.GetString() +
                       "> as " + RigTargetHintName(hint) + ": " + why);
            return false;
        }
        return true;
    }

    /// True when the brain is compiled against a rig; reports the target
    /// that needs one otherwise.
    bool _RigBound(const SdfPath &at, const TfToken &name, const SdfPath &path)
    {
        if (_resolver && !_paths.rig.IsEmpty()) {
            if (!path.HasPrefix(_paths.rig))
                _Warn("target-outside-rig", at,
                      name.GetString() + " targets <" + path.GetString() +
                          ">, which is not under the brain's rig <" +
                          _paths.rig.GetString() + ">");
            return true;
        }
        _Error("rig-unbound", at,
               name.GetString() + " targets <" + path.GetString() +
                   ">, but the brain is compiled against no rig: " +
                   (_paths.rig.IsEmpty()
                        ? "its brain:rig is empty"
                        : "no .rigexec or rig table was given"));
        return false;
    }

    // --- the BrainRoot -------------------------------------------------------

    void _Root()
    {
        d.tickRate = _Double(_root, t.tickRate, 60);
        if (!(d.tickRate > 0))
            _Error("structure", _At(_root, t.tickRate),
                   "brain:tickRate must be above zero");
        const double innerRate = _Double(_root, t.innerRate, 0);
        if (innerRate != 0)
            _NotCompiled(_At(_root, t.innerRate),
                         "brain:innerRate (the robot joint loop rate)");
        // The seed's 32 bits as authored; a negative seed keeps its bit
        // pattern.
        d.seed = uint64_t(uint32_t(_Int(_root, t.seed, 0)));
        // brain:formatVersion versions the authored prims, not the
        // .brainexec: the walk reads the one authored version it knows
        // and always asks the compiler for the format it writes.
        const int formatVersion =
            _Int(_root, t.formatVersion, kAuthoredFormatVersion);
        if (formatVersion != kAuthoredFormatVersion)
            _Error("format-version", _At(_root, t.formatVersion),
                   "brain:formatVersion is " + std::to_string(formatVersion) +
                       "; this loader reads authored format version " +
                       std::to_string(kAuthoredFormatVersion) +
                       " and has no upgrader for another");
        d.formatVersion = brain::kBrainFormatVersion;
        d.manipReleaseBlend = _Double(_root, t.manipReleaseBlend, 0.2);

        for (const SdfPath &path : _Targets(_root, t.rig)) {
            const Target target = _Describe(path);
            if (target.kind == TargetKind::Missing)
                _Unresolved(_At(_root, t.rig), t.rig, "targets", path, target);
            else if (target.kind != TargetKind::RigPrim)
                _WrongTarget(_At(_root, t.rig), t.rig, "targets", path, target,
                             "a rig prim outside the brain");
            else
                _paths.rig = path;
        }
        if (_resolver && !_paths.rig.IsEmpty()) {
            d.rig = _resolver->GetRigPin();
            const brain::RigTable &table = _resolver->GetRigTable();
            d.rigInputCount = uint32_t(table.inputs.size());
            d.rigOpOutputCount = uint32_t(table.opOutputs.size());
        }

        TfToken commit;
        if (_Authored(_root, t.manipCommit) &&
            _Read(_root, t.manipCommit, &commit) && commit != t.none)
            _NotCompiled(_At(_root, t.manipCommit),
                         "brain:manip:commit = \"" + commit.GetString() +
                             "\" (what a released drag keeps is the host's "
                             "business so far)");
        if (!_Targets(_root, t.manipLayer).empty())
            _NotCompiled(_At(_root, t.manipLayer), t.manipLayer.GetString());
    }

    /// brain:entry and brain:manip:heldSlot, which need the machine and
    /// slot tables.
    void _Entry()
    {
        const SdfPath at = _At(_root, t.entry);
        for (const SdfPath &path : _Targets(_root, t.entry)) {
            const uint32_t machine = _PrimRef(at, t.entry, path,
                                              t.BrainStateMachine, _machineIndex);
            if (machine == kNone)
                continue;
            if (_machineParent[machine] != kNone) {
                _Error("structure", at,
                       "brain:entry must be a top-level StateMachine of this "
                       "BrainRoot, and <" + path.GetString() + "> is nested");
                continue;
            }
            d.entryMachine = machine;
        }
        _RelSlot(_root, t.manipHeldSlot, {ValueType::Bool}, false,
                 &d.manipHeldSlot);
        _NoteWriterOf(_root, t.manipHeldSlot, "the held flag of");
    }

    // --- slots ---------------------------------------------------------------

    void _Slots()
    {
        const std::string prefix = t.slotPrefix.GetString();
        const std::string space = prefix.substr(0, prefix.size() - 1);
        for (const UsdPrim &board : _blackboards) {
            for (const UsdProperty &property :
                 board.GetAuthoredPropertiesInNamespace(space)) {
                const SdfPath path = property.GetPath();
                const std::string name = property.GetName().GetString();
                if (!property.Is<UsdAttribute>()) {
                    _Error("wrong-kind", path,
                           "slot " + name +
                               " is a relationship; it must be an attribute");
                    continue;
                }
                const UsdAttribute attr = property.As<UsdAttribute>();
                ValueType type;
                if (!_DynamicType(attr, "slot", &type))
                    continue;
                brain::SlotDesc slot;
                slot.label = _Label(board.GetPath()) + "." + name;
                slot.type = type;
                slot.initial = Value::Zero(type);
                _ValueOf(attr, type, &slot.initial);
                if (attr.GetNumTimeSamples() > 0)
                    _Error("wrong-variability", path,
                           name + " carries time samples; a slot's authored "
                                  "value is its initial value");
                slot.merge = _MergeRule(attr, type);
                _slotIndex[path] = uint32_t(d.slots.size());
                _slotAttrs.push_back(attr);
                d.slots.push_back(std::move(slot));
                _paths.slots.push_back(path);
            }
        }
    }

    /// The brain type of a slot or LogicNode parameter attribute. Reports
    /// an unsupported type, or layers that disagree on it.
    bool _DynamicType(const UsdAttribute &attr, const char *what, ValueType *type)
    {
        const SdfValueTypeName typeName = attr.GetTypeName();
        const std::string name = attr.GetName().GetString();
        if (!SlotTypeOf(typeName, type)) {
            _Error("slot-type", attr.GetPath(),
                   std::string(what) + " " + name + " has type " +
                       typeName.GetAsToken().GetString() +
                       "; the supported types are " + kSlotTypeList);
            return false;
        }
        for (const SdfPropertySpecHandle &spec : attr.GetPropertyStack()) {
            const SdfAttributeSpecHandle attrSpec =
                TfDynamic_cast<SdfAttributeSpecHandle>(spec);
            if (attrSpec && attrSpec->GetTypeName() != typeName)
                _Error("wrong-type", attr.GetPath(),
                       name + " is " +
                           attrSpec->GetTypeName().GetAsToken().GetString() +
                           " in " + spec->GetLayer()->GetDisplayName() +
                           " and " + typeName.GetAsToken().GetString() +
                           " elsewhere");
        }
        return true;
    }

    brain::MergeRule _MergeRule(const UsdAttribute &attr, ValueType type)
    {
        const VtDictionary custom = attr.GetCustomData();
        brain::MergeRule rule = brain::MergeRule::None;
        for (const auto &entry : custom) {
            if (entry.first != t.merge.GetString()) {
                _Warn("slot-merge", attr.GetPath(),
                      "customData key " + entry.first +
                          " is not part of the slot convention (only merge "
                          "is)");
                continue;
            }
            std::string text;
            if (entry.second.IsHolding<TfToken>())
                text = entry.second.UncheckedGet<TfToken>().GetString();
            else if (entry.second.IsHolding<std::string>())
                text = entry.second.UncheckedGet<std::string>();
            bool applies = false;
            const char *takes = "";
            if (text == t.mergeMax.GetString()) {
                rule = brain::MergeRule::Max;
                applies = type == ValueType::Int || type == ValueType::Float;
                takes = "int, float";
            } else if (text == t.mergeSum.GetString()) {
                rule = brain::MergeRule::Sum;
                applies = type == ValueType::Int || type == ValueType::Float ||
                          type == ValueType::Float2 || type == ValueType::Float3;
                takes = "int, float, float2, float3";
            } else if (text == t.mergeOr.GetString()) {
                rule = brain::MergeRule::Or;
                applies = type == ValueType::Bool;
                takes = "bool";
            } else {
                _Error("slot-merge", attr.GetPath(),
                       "merge rule \"" + text + "\" is not one of max, or, sum");
                continue;
            }
            if (!applies) {
                _Error("slot-merge", attr.GetPath(),
                       "merge rule " + text + " applies to " + takes +
                           " slots, not to " + brain::ValueTypeName(type));
                rule = brain::MergeRule::None;
            }
        }
        return rule;
    }

    void _NoteWriter(uint32_t slot, const char *what, const SdfPath &who)
    {
        if (_slotWriters.size() < d.slots.size())
            _slotWriters.resize(d.slots.size());
        _slotWriters[slot].push_back(std::string(what) + " <" +
                                     who.GetString() + ">");
    }

    /// \p prim writes the slot its relationship \p name targets, whatever
    /// else is wrong with the target.
    void _NoteWriterOf(const UsdPrim &prim, const TfToken &name, const char *what)
    {
        SdfPathVector targets;
        if (const UsdRelationship rel = prim.GetRelationship(name))
            rel.GetTargets(&targets);
        for (const SdfPath &target : targets) {
            const auto found = _slotIndex.find(target);
            if (found != _slotIndex.end())
                _NoteWriter(found->second, what, prim.GetPath());
        }
    }

    /// Two writers to one slot in a tick need a merge rule. The compiler
    /// checks the same; here the slot attribute is named, and the check
    /// runs even when something else is wrong.
    void _CheckWriters()
    {
        for (size_t s = 0; s < _slotWriters.size(); ++s) {
            const std::vector<std::string> &writers = _slotWriters[s];
            if (writers.size() < 2 ||
                d.slots[s].merge != brain::MergeRule::None)
                continue;
            std::string list;
            for (const std::string &writer : writers)
                list += (list.empty() ? "" : "; ") + writer;
            _Error("slot-writers", _paths.slots[s],
                   std::to_string(writers.size()) + " writers in a tick (" +
                       list + ") and no merge rule; declare one with "
                       "customData = { token merge = \"max\" } (max, or, "
                       "sum)");
        }
    }

    /// slot:x.connect: the brain writing its own slot from logic.
    void _SlotWrites()
    {
        for (size_t s = 0; s < _slotAttrs.size(); ++s) {
            const UsdAttribute &attr = _slotAttrs[s];
            SdfPathVector sources;
            attr.GetConnections(&sources);
            _CheckLostConnections(attr, sources.size());
            for (const SdfPath &source : sources) {
                brain::SlotWriteDesc write;
                write.slot = uint32_t(s);
                if (!_ValueRef(attr.GetPath(), attr.GetName(), "connects to",
                               source, false, {d.slots[s].type}, &write.source,
                               nullptr))
                    continue;
                d.slotWrites.push_back(write);
                _paths.slotWrites.push_back(attr.GetPath());
                _NoteWriter(uint32_t(s), "the connection to", source);
            }
        }
    }

    // --- sources and channels ----------------------------------------------

    void _Sources()
    {
        for (const UsdPrim &prim : _sources) {
            brain::SourceDesc source;
            source.label = _Label(prim.GetPath());
            source.kind = _Enum<brain::SourceKind>(
                prim, t.sourceKind,
                {{t.player, brain::SourceKind::Player},
                 {t.ai, brain::SourceKind::Ai},
                 {t.timeline, brain::SourceKind::Timeline},
                 {t.network, brain::SourceKind::Network},
                 {t.script, brain::SourceKind::Script}},
                brain::SourceKind::Player);
            source.priority = _Int(prim, t.priority, 0);
            source.arbitration = _Enum<brain::Arbitration>(
                prim, t.arbitration,
                {{t.override_, brain::Arbitration::Override},
                 {t.blend, brain::Arbitration::Blend},
                 {t.max, brain::Arbitration::Max}},
                brain::Arbitration::Override);
            source.enabled = _Bool(prim, t.enabled, true);
            SdfPath upstream;
            const SdfPath at = _At(prim, t.upstream);
            for (const SdfPath &path : _Targets(prim, t.upstream)) {
                const Target target = _Describe(path);
                if (target.kind == TargetKind::Missing)
                    _Unresolved(at, t.upstream, "targets", path, target);
                else if (target.kind != TargetKind::BrainPrim ||
                         target.prim.GetTypeName() != t.BrainRoot)
                    _WrongTarget(at, t.upstream, "targets", path, target,
                                 "a BrainRoot");
                else if (path == _rootPath)
                    _Error("wrong-target", at,
                           "brain:upstream targets its own BrainRoot");
                else
                    upstream = path;
            }
            source.upstream = !upstream.IsEmpty();
            d.sources.push_back(std::move(source));
            _paths.sources.push_back(prim.GetPath());
            _paths.upstream.push_back(upstream);
        }
    }

    void _Channels()
    {
        std::map<std::string, SdfPath> names;
        for (const UsdPrim &prim : _channels) {
            const SdfPath path = prim.GetPath();
            brain::ChannelDesc channel;
            // The channel name is the prim name: upstream binding matches
            // a mind's out channels to a body's in channels by it.
            channel.label = prim.GetName().GetString();
            const auto named = names.emplace(channel.label, path);
            if (!named.second)
                _Error("duplicate-channel", path,
                       "channel name '" + channel.label + "' is also the "
                       "name of <" + named.first->second.GetString() +
                       ">; a channel is known by its prim name, which must "
                       "be unique within a BrainRoot");
            bool typed = true;
            channel.type = _Enum<ValueType>(
                prim, t.valueType,
                {{t.bool_, ValueType::Bool},
                 {t.float_, ValueType::Float},
                 {t.float2, ValueType::Float2},
                 {t.float3, ValueType::Float3},
                 {t.quatf, ValueType::Quatf},
                 {t.event, ValueType::Event}},
                ValueType::Float, &typed);
            channel.direction = _Enum<brain::ChannelDirection>(
                prim, t.direction,
                {{t.in, brain::ChannelDirection::In},
                 {t.out, brain::ChannelDirection::Out}},
                brain::ChannelDirection::In);
            channel.semantic = _Enum<brain::ChannelSemantic>(
                prim, t.semantic,
                {{t.custom, brain::ChannelSemantic::Custom},
                 {t.move_, brain::ChannelSemantic::Move},
                 {t.look, brain::ChannelSemantic::Look},
                 {t.action, brain::ChannelSemantic::Action}},
                brain::ChannelSemantic::Custom);
            const ValueType slotType = channel.type == ValueType::Event
                                           ? ValueType::Bool
                                           : channel.type;
            // With an unknown value type there is nothing to hold the slot
            // and the default to.
            if (typed) {
                _RelSlot(prim, t.slot, {slotType}, true, &channel.slot);
                _ChannelDefault(prim, &channel);
            } else {
                _RelSlot(prim, t.slot, {}, true, &channel.slot);
            }
            if (channel.direction == brain::ChannelDirection::In)
                _NoteWriterOf(prim, t.slot, "in channel");
            const UsdAttribute range = prim.GetAttribute(t.range);
            GfVec2f bounds(0, 0);
            if (range && range.HasAuthoredValue() &&
                _Read(prim, t.range, &bounds)) {
                channel.hasRange = true;
                channel.rangeMin = bounds[0];
                channel.rangeMax = bounds[1];
                if (bounds[0] > bounds[1])
                    _Error("structure", range.GetPath(),
                           "brain:range is (min, max) and min is above max");
                if (typed && channel.type != ValueType::Float &&
                    channel.type != ValueType::Float2 &&
                    channel.type != ValueType::Float3)
                    _Error("structure", range.GetPath(),
                           std::string("brain:range clamps float, float2 and "
                                       "float3 channels; this channel is ") +
                               brain::ValueTypeName(channel.type));
            }
            d.channels.push_back(std::move(channel));
            _paths.channels.push_back(path);
        }
    }

    void _ChannelDefault(const UsdPrim &prim, brain::ChannelDesc *channel)
    {
        const UsdAttribute attr = prim.GetAttribute(t.channelDefault);
        if (!attr || !attr.IsAuthored())
            return;
        const SdfPath path = attr.GetPath();
        const bool isEvent = channel->type == ValueType::Event;
        if (isEvent)
            _Error("wrong-type", path, "an event channel takes no brain:default");
        const SdfValueTypeName want = SdfTypeOf(channel->type);
        bool typed = !isEvent;
        for (const SdfPropertySpecHandle &spec : attr.GetPropertyStack()) {
            const SdfAttributeSpecHandle attrSpec =
                TfDynamic_cast<SdfAttributeSpecHandle>(spec);
            if (!attrSpec)
                continue;
            if (!isEvent && attrSpec->GetTypeName() != want) {
                _Error("wrong-type", path,
                       "brain:default is authored as " +
                           attrSpec->GetTypeName().GetAsToken().GetString() +
                           "; a " + brain::ValueTypeName(channel->type) +
                           " channel's default is " +
                           want.GetAsToken().GetString());
                typed = false;
            }
            if (attrSpec->GetVariability() != SdfVariabilityUniform)
                _Error("wrong-variability", path,
                       "brain:default is authored as varying; it is uniform");
        }
        if (attr.GetNumTimeSamples() > 0)
            _Error("wrong-variability", path,
                   "brain:default is uniform and cannot carry time samples");
        SdfPathVector connections;
        attr.GetConnections(&connections);
        if (!connections.empty())
            _Error("connection", path, "brain:default does not take a connection");
        if (typed && _ValueOf(attr, channel->type, &channel->defaultValue))
            channel->hasDefault = true;
    }

    // --- logic nodes ---------------------------------------------------------

    /// Finds every node's op, so that connections to node outputs can be
    /// resolved to ordinals whatever order the nodes are in.
    void _NodeOps()
    {
        for (const UsdPrim &prim : _nodes) {
            const SdfPath at = _At(prim, t.op);
            TfToken op;
            const brain::OpInfo *info = nullptr;
            if (!_Authored(prim, t.op) || !_Read(prim, t.op, &op) ||
                op.IsEmpty()) {
                _Error("missing-op", at, "a LogicNode needs a brain:op");
            } else if (!(info = brain::FindOp(op.GetString()))) {
                std::vector<std::string> names;
                for (size_t i = 0; i < brain::GetOpCount(); ++i)
                    names.push_back(brain::GetOp(i)->name);
                const std::vector<std::string> near =
                    NearestNames(op.GetString(), names, 3);
                std::string hint;
                for (const std::string &name : near)
                    hint += (hint.empty() ? "; nearest: " : ", ") + name;
                _Error("unknown-op", at,
                       "brain:op = \"" + op.GetString() +
                           "\" is not a registered brain op" + hint);
            }
            _nodeOps.push_back(info);
            _nodeOpNames.push_back(op.GetString());
        }
    }

    void _Nodes()
    {
        const std::string inputsPrefix = t.inputsPrefix.GetString();
        const std::string outputsPrefix = t.outputsPrefix.GetString();
        for (size_t n = 0; n < _nodes.size(); ++n) {
            const UsdPrim &prim = _nodes[n];
            const brain::OpInfo *op = _nodeOps[n];
            brain::NodeDesc node;
            node.label = _Label(prim.GetPath());
            node.op = _nodeOpNames[n];
            const int version = _Int(prim, t.opVersion, 1);
            if (version < 0 || version > 0xffff)
                _Error("bad-value", _At(prim, t.opVersion),
                       "brain:opVersion " + std::to_string(version) +
                           " is outside 0..65535");
            else
                node.opVersion = uint16_t(version);
            if (op)
                node.inputs.assign(op->inputCount, DescRef());
            for (const UsdProperty &property :
                 prim.GetAuthoredPropertiesInNamespace(
                     inputsPrefix.substr(0, inputsPrefix.size() - 1)))
                _NodeParameter(property, op, true, &node);
            for (const UsdProperty &property :
                 prim.GetAuthoredPropertiesInNamespace(
                     outputsPrefix.substr(0, outputsPrefix.size() - 1)))
                _NodeParameter(property, op, false, &node);
            d.nodes.push_back(std::move(node));
            _paths.nodes.push_back(prim.GetPath());
        }
    }

    void _NodeParameter(const UsdProperty &property, const brain::OpInfo *op,
                        bool isInput, brain::NodeDesc *node)
    {
        const SdfPath path = property.GetPath();
        const TfToken &name = property.GetName();
        if (!property.Is<UsdAttribute>()) {
            _Error("wrong-kind", path,
                   "LogicNode parameter " + name.GetString() +
                       " is a relationship; it must be an attribute");
            return;
        }
        const UsdAttribute attr = property.As<UsdAttribute>();
        ValueType type;
        if (!_DynamicType(attr, "LogicNode parameter", &type))
            return;
        SdfPathVector sources;
        attr.GetConnections(&sources);
        _CheckLostConnections(attr, sources.size());
        if (attr.GetNumTimeSamples() > 0)
            _Error("wrong-variability", path,
                   name.GetString() + " carries time samples; a LogicNode "
                                      "parameter is a value or a connection");
        const std::string &prefix =
            (isInput ? t.inputsPrefix : t.outputsPrefix).GetString();
        const std::string parameter = name.GetString().substr(prefix.size());
        if (!isInput && !sources.empty())
            _Error("connection", path,
                   name.GetString() +
                       " is an output and does not take a connection");
        if (isInput && sources.size() > 1) {
            _Error("connection", path,
                   name.GetString() + " has " + std::to_string(sources.size()) +
                       " connections; it takes one");
            sources.resize(1);
        }
        DescRef ref;
        if (isInput && !sources.empty()) {
            // The source must have the type the input is declared with.
            _ValueRef(path, name, "connects to", sources.front(), false, {type},
                      &ref, nullptr);
        } else if (isInput && attr.HasAuthoredValue()) {
            Value constant;
            if (_ValueOf(attr, type, &constant))
                ref = DescRef::Const(constant);
        }
        if (!op)
            return; // reported on brain:op
        int ordinal = -1;
        const int count = isInput ? op->inputCount : op->outputCount;
        const char *const *names = isInput ? op->inputNames : op->outputNames;
        const ValueType *types = isInput ? op->inputTypes : op->outputTypes;
        std::string list;
        for (int i = 0; i < count; ++i) {
            list += (list.empty() ? "" : ", ") + std::string(names[i]);
            if (parameter == names[i])
                ordinal = i;
        }
        if (ordinal < 0) {
            _Error(isInput ? "unknown-input" : "unknown-output", path,
                   "op " + std::string(op->name) + " has no " +
                       (isInput ? "input" : "output") + " '" + parameter +
                       "'" +
                       (list.empty() ? std::string(" (it has none)")
                                     : " (it has " + list + ")"));
            return;
        }
        const ValueType want = types[ordinal];
        if (SdfTypeOf(want) != SdfTypeOf(type)) {
            _Error("type-mismatch", path,
                   name.GetString() + " is authored as " +
                       brain::ValueTypeName(type) + "; " +
                       (isInput ? "input" : "output") + " '" + parameter +
                       "' of op " + op->name + " is " +
                       brain::ValueTypeName(want));
            return;
        }
        if (isInput) {
            if (ref.kind == DescRef::Kind::Const)
                ref.constant.type = want; // an Event input holds a bool
            node->inputs[size_t(ordinal)] = ref;
        }
    }

    // --- outputs -------------------------------------------------------------

    void _Outputs()
    {
        std::vector<uint32_t> remap(_outputs.size(), kSkipped);
        for (size_t i = 0; i < _outputs.size(); ++i) {
            const UsdPrim &prim = _outputs[i];
            const TfToken type = prim.GetTypeName();
            brain::OutputDesc output;
            output.label = _Label(prim.GetPath());
            bool keep = true;
            if (type == t.BrainRigBinding)
                _RigBinding(prim, &output);
            else if (type == t.BrainLayerDrive)
                keep = _LayerDrive(prim, &output);
            else if (type == t.BrainLocomotion)
                _Locomotion(prim, &output);
            else
                _Event(prim, &output);
            if (!keep)
                continue;
            remap[i] = uint32_t(d.outputs.size());
            d.outputs.push_back(std::move(output));
            _paths.outputs.push_back(prim.GetPath());
        }
        for (auto &entry : _outputIndex)
            entry.second = remap[entry.second];
    }

    void _RigBinding(const UsdPrim &prim, brain::OutputDesc *output)
    {
        output->kind = brain::OutputKind::RigBinding;
        _RelRef(prim, t.source, false, {}, true, &output->source);
        output->targetKind = _Enum<brain::TargetKind>(
            prim, t.targetKind,
            {{t.control, brain::TargetKind::Control},
             {t.ikGoal, brain::TargetKind::IkGoal},
             {t.moverInput, brain::TargetKind::MoverInput},
             {t.hostInput, brain::TargetKind::HostInput}},
            brain::TargetKind::Control);
        RigTargetHint hint = RigTargetHint::Control;
        switch (output->targetKind) {
        case brain::TargetKind::Control: hint = RigTargetHint::Control; break;
        case brain::TargetKind::IkGoal: hint = RigTargetHint::IkGoal; break;
        case brain::TargetKind::MoverInput: hint = RigTargetHint::MoverInput; break;
        case brain::TargetKind::HostInput: hint = RigTargetHint::HostInput; break;
        }
        const SdfPathVector targets = _Targets(prim, t.target);
        if (targets.empty()) {
            if (!_HasLost(_At(prim, t.target)))
                _Error("missing-target", _At(prim, t.target),
                       "a BrainRigBinding needs a brain:target target");
        } else {
            _RigInput(prim, t.target, targets.front(), true, hint,
                      &output->rigInput, &output->hostKind);
        }
        output->space = _Enum<brain::Space>(
            prim, t.space,
            {{t.world, brain::Space::World},
             {t.character, brain::Space::Character},
             {t.parent, brain::Space::Parent}},
            brain::Space::Character);
        // A connected weight follows its slot or node; an authored one is
        // a constant; 1, authored or not, is no weight at all.
        const UsdAttribute weight = prim.GetAttribute(t.weight);
        SdfPathVector sources;
        if (weight)
            weight.GetConnections(&sources);
        if (sources.size() > 1) {
            _Error("connection", weight.GetPath(),
                   "brain:weight has " + std::to_string(sources.size()) +
                       " connections; it takes one");
            sources.resize(1);
        }
        if (!sources.empty()) {
            _ValueRef(weight.GetPath(), t.weight, "connects to", sources.front(),
                      false, {ValueType::Float}, &output->weight, nullptr);
        } else {
            const double value = _Double(prim, t.weight, 1);
            if (value != 1)
                output->weight = DescRef::Const(Value::Float(float(value)));
        }
        output->smoothing = _Double(prim, t.smoothing, 0);
        output->holdOnExit = _Bool(prim, t.holdOnExit, false);
    }

    /// False when the drive cannot be expressed yet and is left out.
    bool _LayerDrive(const UsdPrim &prim, brain::OutputDesc *output)
    {
        output->kind = brain::OutputKind::LayerDrive;
        const SdfPathVector layers = _Targets(prim, t.layer);
        const SdfPathVector clips = _Targets(prim, t.clip);
        if (!clips.empty())
            _NotCompiled(_At(prim, t.clip),
                         "brain:clip (the brain driving a clip player's or "
                         "blend space's time and weight)");
        const UsdAttribute rate = prim.GetAttribute(t.rate);
        if (rate && (rate.HasAuthoredValue() || rate.HasAuthoredConnections()))
            _NotCompiled(rate.GetPath(), t.rate.GetString());
        if (!_Targets(prim, t.param).empty())
            _NotCompiled(_At(prim, t.param), t.param.GetString());
        for (const TfToken &name : {t.loop, t.syncGroup, t.syncRole})
            if (_Authored(prim, name))
                _NotCompiled(_At(prim, name), name.GetString());
        _RelRef(prim, t.source, true, {ValueType::Float}, false, &output->source);
        output->value = _Double(prim, t.value, 1);
        output->fadeTime = _Double(prim, t.fadeTime, 0.15);
        GfVec2d range(0, 1);
        _Read(prim, t.range, &range);
        output->rangeMin = range[0];
        output->rangeMax = range[1];
        if (range[0] > range[1])
            _Error("structure", _At(prim, t.range),
                   "brain:range is (min, max) and min is above max");
        if (layers.empty()) {
            if (clips.empty()) {
                if (!_HasLost(_At(prim, t.layer)) &&
                    !_HasLost(_At(prim, t.clip)))
                    _Error("missing-target", prim.GetPath(),
                           "a LayerDrive needs a brain:layer or a brain:clip");
            } else {
                _NotCompiled(prim.GetPath(),
                             "a BrainLayerDrive with a brain:clip and no "
                             "brain:layer; the prim is left out of the "
                             "program, and so is every reference to it");
            }
            return false;
        }
        _RigInput(prim, t.layer, layers.front(), false,
                  RigTargetHint::LayerInfluence, &output->rigInput,
                  &output->hostKind);
        return true;
    }

    void _Locomotion(const UsdPrim &prim, brain::OutputDesc *output)
    {
        output->kind = brain::OutputKind::Locomotion;
        output->mode = _Enum<brain::LocomotionMode>(
            prim, t.mode,
            {{t.rootMotion, brain::LocomotionMode::RootMotion},
             {t.capsule, brain::LocomotionMode::Capsule},
             {t.procedural, brain::LocomotionMode::Procedural},
             {t.learned, brain::LocomotionMode::Learned}},
            brain::LocomotionMode::Capsule);
        _RelRef(prim, t.move, true, {ValueType::Float2, ValueType::Float3}, true,
                &output->move);
        const SdfPathVector roots = _Targets(prim, t.root);
        if (!roots.empty())
            _RigInput(prim, t.root, roots.front(), false,
                      RigTargetHint::LocomotionRoot, &output->rootInput,
                      &output->rootHostKind);
        output->maxSpeed = _Double(prim, t.maxSpeed, 5);
        output->maxAccel = _Double(prim, t.maxAccel, 10);
        output->turnRate = _Double(prim, t.turnRate, 540);
        output->deterministic = _Bool(prim, t.deterministic, true);
        if (!_Targets(prim, t.gaitOp).empty())
            _NotCompiled(_At(prim, t.gaitOp),
                         "brain:gaitOp (a rigExec op for procedural or "
                         "learned gaits)");
    }

    void _Event(const UsdPrim &prim, brain::OutputDesc *output)
    {
        output->kind = brain::OutputKind::Event;
        _RelRef(prim, t.trigger, false, {ValueType::Bool}, true,
                &output->trigger);
        output->edge = _Enum<brain::EventEdge>(
            prim, t.edge,
            {{t.rising, brain::EventEdge::Rising},
             {t.falling, brain::EventEdge::Falling},
             {t.level, brain::EventEdge::Level}},
            brain::EventEdge::Rising);
        output->window = _Double(prim, t.window, 0);
        const SdfPath at = _At(prim, t.payload);
        for (const SdfPath &path : _Targets(prim, t.payload, false)) {
            DescRef ref;
            if (_ValueRef(at, t.payload, "targets", path, true, {}, &ref, nullptr))
                output->payloadSlots.push_back(ref.index);
        }
        TfToken label;
        if (_Authored(prim, t.label) && _Read(prim, t.label, &label) &&
            !label.IsEmpty())
            _Info("label-not-carried", _At(prim, t.label),
                  "brain:label \"" + label.GetString() +
                      "\" is not carried into the program; the output's "
                      "debug label is its prim path, " +
                      _Label(prim.GetPath()));
    }

    // --- state machines ------------------------------------------------------

    void _Machines()
    {
        for (size_t m = 0; m < _machines.size(); ++m) {
            const UsdPrim &prim = _machines[m];
            brain::MachineDesc machine;
            machine.label = _Label(prim.GetPath());
            machine.parentState = _machineParent[m];
            const int most = _Int(prim, t.maxTransitionsPerTick, 1);
            if (most < 1 || uint32_t(most) > brain::kMaxTransitionsPerTick)
                _Error("bad-value", _At(prim, t.maxTransitionsPerTick),
                       "brain:maxTransitionsPerTick " + std::to_string(most) +
                           " is outside 1.." +
                           std::to_string(brain::kMaxTransitionsPerTick));
            else
                machine.maxTransitionsPerTick = uint32_t(most);
            const SdfPath at = _At(prim, t.initial);
            const SdfPathVector targets = _Targets(prim, t.initial);
            if (targets.empty() && !_HasLost(at))
                _Error("missing-target", at,
                       "a BrainStateMachine needs a brain:initial target");
            for (const SdfPath &path : targets) {
                const uint32_t state =
                    _PrimRef(at, t.initial, path, t.BrainState, _stateIndex);
                if (state == kNone)
                    continue;
                if (_stateMachine[state] != m) {
                    _Error("structure", at,
                           "brain:initial must be a child State, and <" +
                               path.GetString() + "> is not a child of <" +
                               prim.GetPath().GetString() + ">");
                    continue;
                }
                machine.initialState = state;
            }
            d.machines.push_back(std::move(machine));
            _paths.machines.push_back(prim.GetPath());
        }
    }

    void _States()
    {
        for (size_t s = 0; s < _states.size(); ++s) {
            const UsdPrim &prim = _states[s];
            brain::StateDesc state;
            state.label = _Label(prim.GetPath());
            state.machine = _stateMachine[s];
            state.minDuration = _Double(prim, t.minDuration, 0);
            state.resetOnEnter = _Bool(prim, t.resetOnEnter, true);
            _StateOutputs(prim, t.onEnter, &state.onEnter);
            _StateOutputs(prim, t.onUpdate, &state.onUpdate);
            _StateOutputs(prim, t.onExit, &state.onExit);
            d.states.push_back(std::move(state));
            _paths.states.push_back(prim.GetPath());
        }
    }

    void _StateOutputs(const UsdPrim &prim, const TfToken &name,
                       std::vector<uint32_t> *outputs)
    {
        const SdfPath at = _At(prim, name);
        for (const SdfPath &path : _Targets(prim, name, false)) {
            const Target target = _Describe(path);
            if (target.kind == TargetKind::Missing) {
                _Unresolved(at, name, "targets", path, target);
                continue;
            }
            if (target.kind != TargetKind::BrainPrim ||
                !_IsOutputType(target.prim.GetTypeName())) {
                _WrongTarget(at, name, "targets", path, target,
                             "a BrainRigBinding, BrainLayerDrive, "
                             "BrainLocomotion or BrainEvent");
                continue;
            }
            if (!_SameBrain(at, name, "targets", path, target))
                continue;
            const auto found = _outputIndex.find(path);
            if (found == _outputIndex.end()) {
                _failed = true; // misplaced, and reported as such
                continue;
            }
            if (found->second == kSkipped) {
                _NotCompiled(at, name.GetString() + " target <" +
                                     path.GetString() +
                                     ">, an output that is left out of the "
                                     "program");
                continue;
            }
            outputs->push_back(found->second);
        }
    }

    void _Transitions()
    {
        for (size_t i = 0; i < _transitions.size(); ++i) {
            const UsdPrim &prim = _transitions[i];
            brain::TransitionDesc transition;
            transition.label = _Label(prim.GetPath());
            transition.from = _transitionFrom[i];
            const SdfPath at = _At(prim, t.to);
            const SdfPathVector targets = _Targets(prim, t.to);
            if (targets.empty() && !_HasLost(at))
                _Error("missing-target", at,
                       "a BrainTransition needs a brain:to target");
            for (const SdfPath &path : targets) {
                const uint32_t state =
                    _PrimRef(at, t.to, path, t.BrainState, _stateIndex);
                if (state == kNone)
                    continue;
                if (_stateMachine[state] != _stateMachine[transition.from]) {
                    _Error("structure", at,
                           "brain:to must be a State of the same StateMachine "
                           "as its source <" +
                               _states[transition.from].GetPath().GetString() +
                               ">, and <" + path.GetString() + "> is not");
                    continue;
                }
                transition.to = state;
            }
            transition.fromAny = _Bool(prim, t.fromAny, false);
            _RelRef(prim, t.guard, false, {ValueType::Bool}, false,
                    &transition.guard);
            transition.priority = _Int(prim, t.priority, 0);
            transition.blendTime = _Double(prim, t.blendTime, 0.2);
            transition.curve = _Enum<brain::BlendCurve>(
                prim, t.blendCurve,
                {{t.linear, brain::BlendCurve::Linear},
                 {t.smoothstep, brain::BlendCurve::Smoothstep},
                 {t.easeIn, brain::BlendCurve::EaseIn},
                 {t.easeOut, brain::BlendCurve::EaseOut}},
                brain::BlendCurve::Smoothstep);
            transition.mode = _Enum<brain::BlendMode>(
                prim, t.blendMode,
                {{t.crossfade, brain::BlendMode::Crossfade},
                 {t.inertialize, brain::BlendMode::Inertialize}},
                brain::BlendMode::Crossfade);
            transition.interruptible = _Bool(prim, t.interruptible, true);
            d.transitions.push_back(std::move(transition));
            _paths.transitions.push_back(prim.GetPath());
        }
    }

    // --- taps, sensors, goals -----------------------------------------------

    void _Taps()
    {
        for (const UsdPrim &prim : _taps) {
            brain::TapDesc tap;
            tap.label = _Label(prim.GetPath());
            const bool hasSlot = _RelSlot(prim, t.slot, {}, true, &tap.slot);
            _NoteWriterOf(prim, t.slot, "tap");
            const ValueType slotType =
                hasSlot ? d.slots[tap.slot].type : ValueType::Bool;
            tap.type = slotType;
            const SdfPath at = _At(prim, t.tap);
            const SdfPathVector targets = _Targets(prim, t.tap);
            if (targets.empty() && !_HasLost(at))
                _Error("missing-target", at,
                       "a BrainTapBinding needs a brain:tap target");
            for (const SdfPath &path : targets) {
                const Target target = _Describe(path);
                if (target.kind == TargetKind::Missing) {
                    _Unresolved(at, t.tap, "targets", path, target);
                } else if (target.kind != TargetKind::RigProperty) {
                    _WrongTarget(at, t.tap, "targets", path, target,
                                 "a property of a rig prim outside the brain");
                } else if (_RigBound(at, t.tap, path) && hasSlot) {
                    std::string why;
                    uint32_t index = kNone;
                    if (_resolver->FindOpOutput(path, slotType, &index,
                                                &tap.type, &why))
                        tap.rigOpOutput = index;
                    else if (index == kNone)
                        _Error("rig-target", at,
                               "brain:tap targets <" + path.GetString() +
                                   ">: " + why);
                    else
                        _Error("tap-type", at,
                               "brain:tap targets <" + path.GetString() +
                                   "> and fills " +
                                   d.slots[tap.slot].label + ": " + why);
                }
            }
            tap.reduce = _Enum<brain::TapReduce>(
                prim, t.reduce,
                {{t.latest, brain::TapReduce::Latest},
                 {t.any, brain::TapReduce::Any},
                 {t.all, brain::TapReduce::All},
                 {t.min, brain::TapReduce::Min},
                 {t.max, brain::TapReduce::Max}},
                brain::TapReduce::Latest);
            float confidence = 1;
            _Read(prim, t.confidence, &confidence);
            tap.confidence = confidence;
            d.taps.push_back(std::move(tap));
            _paths.taps.push_back(prim.GetPath());
        }
    }

    void _Sensors()
    {
        for (const UsdPrim &prim : _sensors) {
            brain::SensorDesc sensor;
            sensor.label = _Label(prim.GetPath());
            sensor.kind = _Enum<brain::SensorKind>(
                prim, t.sensorKind,
                {{t.sight, brain::SensorKind::Sight},
                 {t.hearing, brain::SensorKind::Hearing},
                 {t.navQuery, brain::SensorKind::NavQuery},
                 {t.raycast, brain::SensorKind::Raycast},
                 {t.proximity, brain::SensorKind::Proximity}},
                brain::SensorKind::Sight);
            sensor.range = _Double(prim, t.range, 15);
            sensor.fov = _Double(prim, t.fov, 110);
            sensor.rate = _Double(prim, t.rate, 10);
            if (sensor.rate > d.tickRate)
                _Error("structure", _At(prim, t.rate),
                       "brain:rate (" + TfStringify(sensor.rate) +
                           " Hz) is above the brain's tickRate (" +
                           TfStringify(d.tickRate) + " Hz)");
            const SdfPathVector origins = _Targets(prim, t.origin);
            uint8_t hostKind = 0;
            if (!origins.empty())
                _RigInput(prim, t.origin, origins.front(), false,
                          RigTargetHint::SensorOrigin, &sensor.originInput,
                          &hostKind);
            VtTokenArray tags;
            _Read(prim, t.filterTags, &tags);
            for (const TfToken &tag : tags)
                sensor.filterTags.push_back(tag.GetString());
            _RelSlot(prim, t.resultSlot, {}, true, &sensor.resultSlot);
            _NoteWriterOf(prim, t.resultSlot, "sensor");
            d.sensors.push_back(std::move(sensor));
            _paths.sensors.push_back(prim.GetPath());
        }
    }

    void _Goals()
    {
        for (const UsdPrim &prim : _goals) {
            brain::GoalDesc goal;
            goal.label = _Label(prim.GetPath());
            _RelRef(prim, t.score, false, {ValueType::Float}, true, &goal.score);
            goal.weight = _Double(prim, t.weight, 1);
            goal.commitTime = _Double(prim, t.commitTime, 1);
            const SdfPath at = _At(prim, t.enter);
            for (const SdfPath &path : _Targets(prim, t.enter)) {
                const uint32_t state =
                    _PrimRef(at, t.enter, path, t.BrainState, _stateIndex);
                if (state != kNone)
                    goal.enterState = state;
            }
            d.goals.push_back(std::move(goal));
            _paths.goals.push_back(prim.GetPath());
        }
    }

    // --- robot prims: checked, not compiled ----------------------------------

    void _SafetyAndBridges()
    {
        for (const UsdPrim &prim : _safeties)
            _NotCompiled(prim.GetPath(),
                         "BrainSafety (velocity and torque limits, the "
                         "watchdog and the e-stop are not applied by the "
                         "runtime)");
        for (const UsdPrim &prim : _bridges) {
            const SdfPath at = _At(prim, t.safety);
            const SdfPathVector targets = _Targets(prim, t.safety);
            for (const SdfPath &path : targets) {
                const Target target = _Describe(path);
                if (target.kind == TargetKind::Missing)
                    _Unresolved(at, t.safety, "targets", path, target);
                else if (target.kind != TargetKind::BrainPrim ||
                         target.prim.GetTypeName() != t.BrainSafety)
                    _WrongTarget(at, t.safety, "targets", path, target,
                                 "a BrainSafety");
                else
                    _SameBrain(at, t.safety, "targets", path, target);
            }
            if (targets.empty())
                _Error("bridge-without-safety", at,
                       "a HardwareBridge without Safety does not compile: "
                       "brain:safety must name the BrainSafety every "
                       "hardware write passes");
            VtTokenArray ids;
            _Read(prim, t.hardwareJoints, &ids);
            const SdfPathVector joints = _Targets(prim, t.joints, false);
            if (joints.size() != ids.size())
                _Error("structure", prim.GetPath(),
                       "brain:joints has " + std::to_string(joints.size()) +
                           " targets and brain:hardwareJoints " +
                           std::to_string(ids.size()) +
                           " ids; they pair up in order");
            _NotCompiled(prim.GetPath(),
                         "BrainHardwareBridge (the joint loop and its "
                         "hardware interface are outside the brain program)");
        }
    }

    UsdStagePtr _stage;
    UsdPrim _root;
    SdfPath _rootPath;
    RigResolver *_resolver;
    brain::BrainDesc &d;
    BrainPaths &_paths;
    std::vector<LoadDiagnostic> &_diags;
    const SchemaTokensType &t;
    bool _failed = false;
    std::set<std::tuple<uint8_t, std::string, SdfPath, std::string>> _reported;
    std::set<SdfPath> _lost;

    std::vector<UsdPrim> _all; // every brain prim of this root, visit order
    std::vector<UsdPrim> _sources, _channels, _nodes, _blackboards, _machines,
        _states, _transitions, _outputs, _taps, _sensors, _goals, _safeties,
        _bridges;
    size_t _inputProfilePrims = 0;
    std::vector<uint32_t> _machineParent; // per machine: its parent state
    std::vector<uint32_t> _stateMachine;  // per state: its machine
    std::vector<uint32_t> _stateChild;    // per state: its nested machine
    std::vector<uint32_t> _transitionFrom; // per transition: its state
    std::vector<UsdAttribute> _slotAttrs;
    std::vector<std::vector<std::string>> _slotWriters; // per slot
    std::vector<const brain::OpInfo *> _nodeOps;
    std::vector<std::string> _nodeOpNames;
    std::map<SdfPath, uint32_t> _slotIndex, _nodeIndex, _machineIndex,
        _stateIndex, _outputIndex;
};

} // namespace

bool
LoadBrain(const UsdStagePtr &stage, const SdfPath &brainRoot,
          RigResolver *resolver, brain::BrainDesc *desc,
          std::vector<LoadDiagnostic> *diagnostics, BrainPaths *paths)
{
    std::vector<LoadDiagnostic> local;
    std::vector<LoadDiagnostic> &diags = diagnostics ? *diagnostics : local;
    BrainPaths localPaths;
    const auto fail = [&](const char *code, const std::string &message) {
        LoadDiagnostic diagnostic;
        diagnostic.code = code;
        diagnostic.path = brainRoot;
        diagnostic.message = message;
        diags.push_back(std::move(diagnostic));
        return false;
    };
    if (!stage)
        return fail("no-brain", "there is no stage");
    if (!desc)
        return fail("no-brain", "there is no BrainDesc to fill");
    const UsdPrim root = stage->GetPrimAtPath(brainRoot);
    if (!root || !root.IsDefined() || !root.IsActive())
        return fail("no-brain", "<" + brainRoot.GetString() +
                                    "> is not a defined, active prim");
    if (root.GetTypeName() != Tokens().BrainRoot)
        return fail("no-brain",
                    "<" + brainRoot.GetString() + "> is " +
                        (root.GetTypeName().IsEmpty()
                             ? std::string("a typeless prim")
                             : "a " + root.GetTypeName().GetString()) +
                        ", not a BrainRoot");
    if (root.GetPrimDefinition().GetPropertyNames().empty())
        return fail("no-schema",
                    "the usdBrain schema plugin is not registered: BrainRoot "
                    "has no schema properties. Set PXR_PLUGINPATH_NAME to the "
                    "directory holding its plugInfo.json, or call "
                    "RegisterSchemaPlugin before opening the stage");
    Walk walk(stage, root, resolver, desc, paths ? paths : &localPaths, &diags);
    return walk.Run();
}

} // namespace brainLoader
