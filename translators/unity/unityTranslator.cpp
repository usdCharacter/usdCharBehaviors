// The Unity translator: an Animator Controller (.controller YAML), Input
// System actions (.inputactions JSON), .meta files with GUIDs derived from
// brain:id, and the glue behaviour for what the Animator cannot express.
// See translators/README.md, "Unity".

#include "translators/core/conventions.h"
#include "translators/core/rigLimit.h"
#include "translators/core/targets.h"
#include "translators/core/templates.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

namespace brainXlate {

namespace {

const char kEngine[] = "unity";

/// A 32-hex-digit GUID from a stable key: two FNV-1a 64 hashes.
std::string
Guid(const std::string &key)
{
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%016llx%016llx",
                  (unsigned long long)Fnv1a64("guid1:" + key),
                  (unsigned long long)Fnv1a64("guid2:" + key));
    return buffer;
}

/// Unity YAML scalar: plain when safe, else single-quoted.
std::string
Scalar(const std::string &text)
{
    bool plain = !text.empty();
    for (const char c : text)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '/' || c == '.' ||
              c == '-' || c == ' '))
            plain = false;
    if (plain && (text.front() == ' ' || text.back() == ' ' || text.front() == '-'))
        plain = false;
    if (plain)
        return text;
    std::string out = "'";
    for (const char c : text) {
        out += c;
        if (c == '\'')
            out += '\'';
    }
    return out + "'";
}

std::string
Float(float value)
{
    return FormatFloat(value);
}

/// fileIDs: the controller is 9100000 as in every Unity .controller; every
/// other object's is derived from the stable id of what it holds, so a
/// re-export keeps it.
class FileIds {
public:
    int64_t Get(const std::string &key)
    {
        const auto found = _ids.find(key);
        if (found != _ids.end())
            return found->second;
        int64_t id = int64_t((Fnv1a64("fileID:" + key) % 900000000000000000ull) +
                             100000000000000000ull);
        while (_used.count(id))
            ++id;
        _used.insert(id);
        _ids[key] = id;
        return id;
    }

private:
    std::map<std::string, int64_t> _ids;
    std::set<int64_t> _used;
};

enum ParamType { kFloat = 1, kInt = 3, kBool = 4 };
enum Mode { kIf = 1, kIfNot = 2, kGreater = 3, kLess = 4 };

struct Condition {
    int mode = kIf;
    std::string param;
    float threshold = 0;
};

struct UnityTransition {
    std::string name;       // the brain transition's engine name
    int64_t fileId = 0;
    uint32_t to = kNone;    // flat state
    std::vector<Condition> conditions;
    double duration = 0;
    bool interruptible = true;
};

class UnityTranslator : public BrainTranslator {
public:
    const char *Target() const override { return kEngine; }

    std::vector<ElementKind> SupportedKinds() const override
    {
        return {ElementKind::Root,       ElementKind::Source,
                ElementKind::Channel,    ElementKind::Slot,
                ElementKind::Node,       ElementKind::Machine,
                ElementKind::State,      ElementKind::Transition,
                ElementKind::LayerDrive, ElementKind::Event,
                ElementKind::Locomotion, ElementKind::RigBinding,
                ElementKind::InputMap,   ElementKind::InputBinding,
                ElementKind::InputContext};
    }

    bool Translate(const brain::BrainDesc &desc, const TranslateContext &context,
                   TranslateResult *result) const override;
};

/// The Input System control paths of a brain device id; a 2D keyboard
/// device is a composite of four parts (up, down, left, right).
bool
DevicePaths(const std::string &device, std::vector<std::string> *out,
            bool *composite)
{
    static const std::map<std::string, std::string> gamepad = {
        {"leftStick", "<Gamepad>/leftStick"}, {"rightStick", "<Gamepad>/rightStick"},
        {"leftTrigger", "<Gamepad>/leftTrigger"}, {"rightTrigger", "<Gamepad>/rightTrigger"},
        {"south", "<Gamepad>/buttonSouth"}, {"east", "<Gamepad>/buttonEast"},
        {"west", "<Gamepad>/buttonWest"}, {"north", "<Gamepad>/buttonNorth"},
        {"select", "<Gamepad>/select"}, {"start", "<Gamepad>/start"},
        {"leftShoulder", "<Gamepad>/leftShoulder"}, {"rightShoulder", "<Gamepad>/rightShoulder"},
        {"leftStickPress", "<Gamepad>/leftStickPress"}, {"rightStickPress", "<Gamepad>/rightStickPress"},
        {"dpadUp", "<Gamepad>/dpad/up"}, {"dpadDown", "<Gamepad>/dpad/down"},
        {"dpadLeft", "<Gamepad>/dpad/left"}, {"dpadRight", "<Gamepad>/dpad/right"}};
    static const std::map<std::string, std::string> keys = {
        {"space", "space"}, {"enter", "enter"}, {"escape", "escape"}, {"tab", "tab"},
        {"shift", "leftShift"}, {"ctrl", "leftCtrl"}, {"alt", "leftAlt"},
        {"up", "upArrow"}, {"down", "downArrow"}, {"left", "leftArrow"}, {"right", "rightArrow"}};
    out->clear();
    *composite = false;
    const size_t colon = device.find(':');
    if (colon == std::string::npos)
        return false;
    const std::string family = device.substr(0, colon);
    const std::string control = device.substr(colon + 1);
    if (family == "gamepad") {
        const auto found = gamepad.find(control);
        if (found == gamepad.end())
            return false;
        out->push_back(found->second);
        return true;
    }
    if (family == "keyboard") {
        if (control == "wasd" || control == "arrows") {
            *composite = true;
            if (control == "wasd")
                *out = {"<Keyboard>/w", "<Keyboard>/s", "<Keyboard>/a", "<Keyboard>/d"};
            else
                *out = {"<Keyboard>/upArrow", "<Keyboard>/downArrow",
                        "<Keyboard>/leftArrow", "<Keyboard>/rightArrow"};
            return true;
        }
        if (control.size() == 1 && ((control[0] >= 'a' && control[0] <= 'z') ||
                                    (control[0] >= '0' && control[0] <= '9'))) {
            out->push_back("<Keyboard>/" + control);
            return true;
        }
        const auto found = keys.find(control);
        if (found == keys.end())
            return false;
        out->push_back("<Keyboard>/" + found->second);
        return true;
    }
    if (family == "mouse") {
        if (control == "left" || control == "right" || control == "middle") {
            out->push_back("<Mouse>/" + control + "Button");
            return true;
        }
    }
    return false;
}

bool
UnityTranslator::Translate(const brain::BrainDesc &desc,
                           const TranslateContext &context,
                           TranslateResult *result) const
{
    *result = TranslateResult();
    TranslateReport &report = result->report;
    TargetTraits traits;
    traits.engine = kEngine;
    traits.rig = &UnityRigCapabilities();
    PortableBrain brain;
    if (!BuildPortable(desc, context, traits, &brain, &report))
        return FinishTranslate(context, kEngine, {}, result);

    ReportOversizedEvents(brain, &report);
    const std::string stem = AssetStem(desc, context, kEngine);
    const size_t slash = stem.rfind('/');
    const std::string dir = slash == std::string::npos ? "" : stem.substr(0, slash + 1);
    const std::string base = slash == std::string::npos ? stem : stem.substr(slash + 1);
    const std::string controllerPath = stem + ".controller";
    const std::string actionsPath = stem + ".inputactions";
    const std::string gluePath = stem + ".glue.json";
    const std::string scriptPath = dir + "UsdBrainAnimatorGlue.cs";
    const FlatMachine &fm = brain.machine;
    const AxisMap axes = AxisMapFor(kEngine, brain.upAxis, brain.metersPerUnit);
    FileIds ids;

    // --- parameters ----------------------------------------------------------
    struct UnityParam {
        std::string name;
        int type = kBool;
        double initial = 0;
    };
    std::vector<UnityParam> params;
    std::map<uint32_t, std::vector<std::string>> paramNames; // per brain param
    // Scalar slots keep their names (conditions use them); every name made
    // here (vector components, usdbrain_*) takes a suffix if a slot or an
    // earlier made name has it already: Unity keeps one value per name.
    std::set<std::string> scalarNames;
    for (const Param &p : brain.params)
        if (brain::ValueTypeFloatCount(p.type) <= 1)
            scalarNames.insert(p.name);
    const auto uniqueName = [&](const std::string &base) {
        const auto taken = [&](const std::string &n) {
            if (scalarNames.count(n))
                return true;
            for (const UnityParam &q : params)
                if (q.name == n)
                    return true;
            return false;
        };
        std::string name = base;
        for (int k = 2; taken(name); ++k)
            name = base + "_" + std::to_string(k);
        return name;
    };
    for (uint32_t i = 0; i < brain.params.size(); ++i) {
        const Param &p = brain.params[i];
        const int n = brain::ValueTypeFloatCount(p.type);
        if (n <= 1) {
            UnityParam up;
            up.name = p.name;
            up.type = n == 1 ? kFloat : p.type == brain::ValueType::Int ? kInt : kBool;
            up.initial = n == 1 ? double(p.initial.f[0]) : double(p.initial.i);
            params.push_back(up);
            paramNames[i] = {p.name};
            continue;
        }
        static const char *const comps[4] = {"_x", "_y", "_z", "_w"};
        for (int k = 0; k < n; ++k) {
            UnityParam up;
            up.name = uniqueName(p.name + comps[k]);
            up.type = kFloat;
            up.initial = p.initial.f[k];
            params.push_back(up);
            paramNames[i].push_back(up.name);
        }
    }
    const std::string kTrue = uniqueName("usdbrain_true");
    params.push_back({kTrue, kBool, 1});
    // Ticks since each gating state was entered, written by the glue.
    std::map<uint32_t, std::string> tickParams;
    for (const FlatTransition &ft : fm.transitions)
        if (ft.minTicks > 0 && !tickParams.count(ft.gate)) {
            // Identifier() folds '/' to '_', so two state paths can give
            // one name (Main/A_B and Main/A/B); a parameter is per state.
            const std::string name = uniqueName(
                "usdbrain_ticks_" + Identifier(desc.states[ft.gate].label));
            tickParams[ft.gate] = name;
            params.push_back({name, kInt, 0});
        }

    // --- transitions as condition lists ---------------------------------------
    // Literals Unity cannot hold (a comparison of two parameters) become
    // bool parameters the glue computes.
    Json glueConditions = Json::Array();
    std::map<std::string, std::string> computed;
    bool clampedThreshold = false;
    const auto literalConditions = [&](const Literal &l,
                                       std::vector<std::vector<Condition>> *alts) {
        alts->clear();
        Condition c;
        switch (l.kind) {
        case Literal::Kind::True:
            alts->push_back({});
            return;
        case Literal::Kind::False:
            return;
        case Literal::Kind::BoolParam:
            c.mode = l.value ? kIf : kIfNot;
            c.param = brain.params[l.param].name;
            alts->push_back({c});
            return;
        case Literal::Kind::CmpConst: {
            const std::string &p = brain.params[l.param].name;
            const float x = l.number;
            // A threshold is a finite float: next to +-FLT_MAX the strict
            // stand-in would be an infinity, which the YAML cannot hold;
            // it is clamped (lossy at the one value +-FLT_MAX).
            const auto finite = [&](float t) {
                if (std::isfinite(t))
                    return t;
                clampedThreshold = true;
                return std::copysign(FLT_MAX, t);
            };
            const float below = finite(std::nextafter(x, -INFINITY));
            const float above = finite(std::nextafter(x, INFINITY));
            switch (l.op) {
            case CmpOp::Greater: alts->push_back({{kGreater, p, x}}); break;
            case CmpOp::Less: alts->push_back({{kLess, p, x}}); break;
            case CmpOp::GreaterEqual: alts->push_back({{kGreater, p, below}}); break;
            case CmpOp::LessEqual: alts->push_back({{kLess, p, above}}); break;
            case CmpOp::Equal:
                alts->push_back({{kGreater, p, below}, {kLess, p, above}});
                break;
            case CmpOp::NotEqual:
                alts->push_back({{kLess, p, x}});
                alts->push_back({{kGreater, p, x}});
                break;
            }
            return;
        }
        case Literal::Kind::CmpParams: {
            const std::string text = brain.params[l.param].name + " " +
                                     CmpOpSymbol(l.op) + " " +
                                     brain.params[l.param2].name;
            if (!computed.count(text)) {
                const std::string name =
                    uniqueName("usdbrain_cond_" + std::to_string(computed.size()));
                computed[text] = name;
                params.push_back({name, kBool, 0});
                Json item = Json::Object();
                item.Set("parameter", Json::String(name));
                item.Set("a", Json::String(brain.params[l.param].name));
                item.Set("op", Json::String(CmpOpSymbol(l.op)));
                item.Set("b", Json::String(brain.params[l.param2].name));
                glueConditions.Push(item);
            }
            alts->push_back({{kIf, computed[text], 0}});
            return;
        }
        }
    };
    std::vector<std::vector<UnityTransition>> stateTransitions(fm.states.size());
    for (uint32_t f = 0; f < fm.states.size(); ++f) {
        for (uint32_t ti : fm.checkOrder[f]) {
            const FlatTransition &ft = fm.transitions[ti];
            std::vector<std::vector<Literal>> dnf;
            if (!ToDnf(ft.guard, 32, &dnf)) {
                report.dropped.push_back(
                    {ElementKind::Transition, ft.desc, ft.label, ft.id,
                     "not translated",
                     "its condition needs more than 32 Animator transitions "
                     "in disjunctive normal form",
                     PortableRule::Target});
                continue;
            }
            std::vector<std::vector<Condition>> lists;
            for (const auto &term : dnf) {
                std::vector<std::vector<Condition>> partial{{}};
                for (const Literal &l : term) {
                    std::vector<std::vector<Condition>> alts;
                    literalConditions(l, &alts);
                    std::vector<std::vector<Condition>> next;
                    for (const auto &p : partial)
                        for (const auto &a : alts) {
                            std::vector<Condition> both = p;
                            both.insert(both.end(), a.begin(), a.end());
                            next.push_back(both);
                        }
                    partial.swap(next);
                }
                lists.insert(lists.end(), partial.begin(), partial.end());
            }
            for (size_t k = 0; k < lists.size(); ++k) {
                UnityTransition ut;
                ut.name = ft.name;
                ut.fileId = ids.Get("transition:" + ft.id + "#" + std::to_string(k));
                ut.to = ft.to;
                ut.conditions = lists[k];
                if (ft.minTicks > 0)
                    ut.conditions.push_back(
                        {kGreater, tickParams[ft.gate], float(ft.minTicks - 1)});
                if (ut.conditions.empty())
                    ut.conditions.push_back({kIf, kTrue, 0});
                ut.duration = double(ft.blendTicks) / brain.tickRate;
                ut.interruptible = ft.interruptible;
                stateTransitions[f].push_back(ut);
            }
        }
    }
    for (const FlatTransition &ft : fm.transitions)
        if (ft.from == ft.to)
            report.lossy.push_back(
                {ElementKind::Transition, ft.desc, ft.label, ft.id, "self transition",
                 "the Animator re-enters the state, but the glue sees no state "
                 "change, so the state's minimum duration and onExit outputs "
                 "are not re-armed",
                 PortableRule::Target});
    if (fm.present && desc.machines[fm.desc].maxTransitionsPerTick > 1)
        report.notes.push_back("the Animator takes one transition per update");
    if (clampedThreshold)
        report.lossy.push_back(
            {ElementKind::Node, 0, "(conditions)", "", "threshold at FLT_MAX",
             "a <=, >= or == comparison needs a strict threshold beyond "
             "+-FLT_MAX, which is an infinity; it is FLT_MAX, so the "
             "condition differs when the parameter is exactly +-FLT_MAX",
             PortableRule::Target});

    // --- the controller -------------------------------------------------------
    const int64_t controllerId = 9100000;
    std::string y = "%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n";
    const auto header = [&](int classId, int64_t fileId, const char *type) {
        y += "--- !u!" + std::to_string(classId) + " &" + std::to_string(fileId) +
             "\n" + type + ":\n";
    };
    const auto common = [&](bool hidden) {
        y += std::string("  m_ObjectHideFlags: ") + (hidden ? "1" : "0") + "\n"
             "  m_CorrespondingSourceObject: {fileID: 0}\n"
             "  m_PrefabInstance: {fileID: 0}\n"
             "  m_PrefabAsset: {fileID: 0}\n";
    };
    struct LayerOut {
        std::string name;
        int64_t machine = 0;
        std::vector<std::pair<int64_t, std::string>> states;
    };
    std::vector<LayerOut> layers;
    LayerOut baseLayer;
    baseLayer.name = "Base Layer";
    baseLayer.machine = ids.Get("machine:" + (fm.present ? fm.id : brain.id));
    for (const FlatState &s : fm.states)
        baseLayer.states.emplace_back(ids.Get("state:" + s.id), s.name);
    if (baseLayer.states.empty())
        baseLayer.states.emplace_back(ids.Get("state:" + brain.id + "#idle"), "Idle");
    layers.push_back(baseLayer);
    for (const PLayer &l : brain.layers) {
        LayerOut lo;
        lo.name = l.name;
        lo.machine = ids.Get("machine:" + l.id);
        lo.states.emplace_back(ids.Get("state:" + l.id), l.name);
        layers.push_back(lo);
    }

    header(91, controllerId, "AnimatorController");
    common(false);
    y += "  m_Name: " + Scalar(base) + "\n  serializedVersion: 5\n";
    y += "  m_AnimatorParameters:\n";
    for (const UnityParam &p : params) {
        y += "  - m_Name: " + Scalar(p.name) + "\n    m_Type: " +
             std::to_string(p.type) + "\n    m_DefaultFloat: " +
             (p.type == kFloat ? Float(float(p.initial)) : std::string("0")) +
             "\n    m_DefaultInt: " +
             (p.type == kInt ? std::to_string(int64_t(p.initial)) : std::string("0")) +
             "\n    m_DefaultBool: " +
             (p.type == kBool && p.initial != 0 ? "1" : "0") +
             "\n    m_Controller: {fileID: " + std::to_string(controllerId) + "}\n";
    }
    y += "  m_AnimatorLayers:\n";
    for (size_t i = 0; i < layers.size(); ++i) {
        y += "  - serializedVersion: 5\n    m_Name: " + Scalar(layers[i].name) +
             "\n    m_StateMachine: {fileID: " + std::to_string(layers[i].machine) +
             "}\n    m_Mask: {fileID: 0}\n    m_Motions: []\n    m_Behaviours: []\n"
             "    m_BlendingMode: 0\n    m_SyncedLayerIndex: -1\n"
             "    m_DefaultWeight: " +
             std::string(i == 0 ? "1" : "0") +
             "\n    m_IKPass: 0\n    m_SyncedLayerAffectsTiming: 0\n"
             "    m_Controller: {fileID: " +
             std::to_string(controllerId) + "}\n";
    }
    for (size_t i = 0; i < layers.size(); ++i) {
        const LayerOut &lo = layers[i];
        header(1107, lo.machine, "AnimatorStateMachine");
        y += "  serializedVersion: 6\n";
        common(true);
        y += "  m_Name: " + Scalar(lo.name) + "\n  m_ChildStates:\n";
        for (size_t s = 0; s < lo.states.size(); ++s)
            y += "  - serializedVersion: 1\n    m_State: {fileID: " +
                 std::to_string(lo.states[s].first) + "}\n    m_Position: {x: " +
                 std::to_string(300 + 250 * (s % 4)) + ", y: " +
                 std::to_string(100 * (s / 4)) + ", z: 0}\n";
        y += "  m_ChildStateMachines: []\n  m_AnyStateTransitions: []\n"
             "  m_EntryTransitions: []\n  m_StateMachineTransitions: {}\n"
             "  m_StateMachineBehaviours: []\n"
             "  m_AnyStatePosition: {x: 50, y: 20, z: 0}\n"
             "  m_EntryPosition: {x: 50, y: 120, z: 0}\n"
             "  m_ExitPosition: {x: 800, y: 120, z: 0}\n"
             "  m_ParentStateMachinePosition: {x: 800, y: 20, z: 0}\n";
        const int64_t initial =
            i == 0 && fm.present && fm.initial != kNone ? lo.states[fm.initial].first
                                                        : lo.states.front().first;
        y += "  m_DefaultState: {fileID: " + std::to_string(initial) + "}\n";
        for (size_t s = 0; s < lo.states.size(); ++s) {
            header(1102, lo.states[s].first, "AnimatorState");
            y += "  serializedVersion: 6\n";
            common(true);
            y += "  m_Name: " + Scalar(lo.states[s].second) +
                 "\n  m_Speed: 1\n  m_CycleOffset: 0\n";
            const std::vector<UnityTransition> *list =
                i == 0 && s < stateTransitions.size() ? &stateTransitions[s] : nullptr;
            if (!list || list->empty()) {
                y += "  m_Transitions: []\n";
            } else {
                y += "  m_Transitions:\n";
                for (const UnityTransition &t : *list)
                    y += "  - {fileID: " + std::to_string(t.fileId) + "}\n";
            }
            y += "  m_StateMachineBehaviours: []\n  m_Position: {x: 50, y: 50, z: 0}\n"
                 "  m_IKOnFeet: 0\n  m_WriteDefaultValues: 1\n  m_Mirror: 0\n"
                 "  m_SpeedParameterActive: 0\n  m_MirrorParameterActive: 0\n"
                 "  m_CycleOffsetParameterActive: 0\n  m_TimeParameterActive: 0\n"
                 "  m_Motion: {fileID: 0}\n  m_Tag: ''\n  m_SpeedParameter: ''\n"
                 "  m_MirrorParameter: ''\n  m_CycleOffsetParameter: ''\n"
                 "  m_TimeParameter: ''\n";
            if (!list)
                continue;
            for (const UnityTransition &t : *list) {
                header(1101, t.fileId, "AnimatorStateTransition");
                common(true);
                y += "  m_Name: " + Scalar(t.name) + "\n  m_Conditions:\n";
                for (const Condition &c : t.conditions)
                    y += "  - m_ConditionMode: " + std::to_string(c.mode) +
                         "\n    m_ConditionEvent: " + Scalar(c.param) +
                         "\n    m_EventTreshold: " + Float(c.threshold) + "\n";
                y += "  m_DstStateMachine: {fileID: 0}\n  m_DstState: {fileID: " +
                     std::to_string(lo.states[t.to].first) +
                     "}\n  m_Solo: 0\n  m_Mute: 0\n  m_IsExit: 0\n"
                     "  serializedVersion: 3\n  m_TransitionDuration: " +
                     FormatNumber(t.duration) +
                     "\n  m_TransitionOffset: 0\n  m_ExitTime: 0\n"
                     "  m_HasExitTime: 0\n  m_HasFixedDuration: 1\n"
                     "  m_InterruptionSource: " +
                     std::string(t.interruptible ? "2" : "0") +
                     "\n  m_OrderedInterruption: 1\n  m_CanTransitionToSelf: 1\n";
            }
        }
    }

    // --- the glue's data ---------------------------------------------------------
    const auto stateLabel = [&](uint32_t s) { return desc.states[s].label; };
    const auto holders = [&](const Holders &h) {
        Json item = Json::Object();
        item.Set("always", Json::Bool(h.always));
        Json hold = Json::Array(), exit = Json::Array();
        for (uint32_t s : h.hold)
            hold.Push(Json::String(stateLabel(s)));
        for (uint32_t s : h.onExit)
            exit.Push(Json::String(stateLabel(s)));
        item.Set("hold", hold);
        item.Set("onExit", exit);
        return item;
    };
    Json glue = Json::Object();
    glue.Set("usdbrainGlue", Json::Int(1));
    glue.Set("brain", Json::String(desc.label));
    glue.Set("brainId", Json::String(brain.id));
    glue.Set("tickRate", Json::Number(brain.tickRate));
    glue.Set("controller", Json::String(base + ".controller"));
    Json states = Json::Array();
    for (const FlatState &s : fm.states) {
        Json item = Json::Object();
        item.Set("name", Json::String(s.name));
        item.Set("label", Json::String(s.label));
        Json chain = Json::Array();
        for (uint32_t ds : s.chain)
            chain.Push(Json::String(stateLabel(ds)));
        item.Set("chain", chain);
        states.Push(item);
    }
    glue.Set("states", states);
    glue.Set("initial", Json::Int(fm.present && fm.initial != kNone ? int64_t(fm.initial) : -1));
    Json transitions = Json::Array();
    std::set<std::string> seen;
    for (const FlatTransition &ft : fm.transitions) {
        if (!seen.insert(ft.name).second)
            continue;
        Json item = Json::Object();
        item.Set("name", Json::String(ft.name));
        item.Set("label", Json::String(ft.label));
        item.Set("blendTicks", Json::Int(ft.blendTicks));
        item.Set("curve", Json::Int(int(ft.curve)));
        item.Set("interruptible", Json::Bool(ft.interruptible));
        transitions.Push(item);
    }
    glue.Set("transitions", transitions);
    Json gates = Json::Array();
    for (const auto &[state, name] : tickParams) {
        Json item = Json::Object();
        item.Set("parameter", Json::String(name));
        item.Set("state", Json::String(stateLabel(state)));
        gates.Push(item);
    }
    glue.Set("stateTicks", gates);
    glue.Set("conditions", glueConditions);
    Json gParams = Json::Array();
    for (uint32_t i = 0; i < brain.params.size(); ++i) {
        const Param &p = brain.params[i];
        Json item = Json::Object();
        item.Set("name", Json::String(p.name));
        item.Set("label", Json::String(p.label));
        item.Set("type", Json::String(brain::ValueTypeName(p.type)));
        Json comps = Json::Array();
        for (const std::string &n : paramNames[i])
            comps.Push(Json::String(n));
        item.Set("animatorParameters", comps);
        item.Set("feed", Json::String(ParamFeedName(p.feed)));
        gParams.Push(item);
    }
    glue.Set("parameters", gParams);
    Json gActions = Json::Array();
    for (const PAction &a : brain.actions) {
        if (a.param == kNone)
            continue;
        Json item = Json::Object();
        item.Set("name", Json::String(a.name));
        item.Set("label", Json::String(a.label));
        item.Set("parameter", Json::String(brain.params[a.param].name));
        item.Set("type", Json::String(brain::ValueTypeName(a.type)));
        Json def = Json::Array();
        for (int k = 0; k < std::max(1, brain::ValueTypeFloatCount(a.type)); ++k)
            def.Push(Json::Number(brain::ValueTypeFloatCount(a.type)
                                      ? double(a.defaultValue.f[k])
                                      : double(a.defaultValue.i)));
        item.Set("default", def);
        item.Set("hasRange", Json::Bool(a.hasRange));
        item.Set("rangeMin", Json::Number(a.rangeMin));
        item.Set("rangeMax", Json::Number(a.rangeMax));
        gActions.Push(item);
    }
    glue.Set("actions", gActions);
    Json gLayers = Json::Array();
    for (size_t i = 0; i < brain.layers.size(); ++i) {
        const PLayer &l = brain.layers[i];
        Json item = Json::Object();
        item.Set("name", Json::String(l.name));
        item.Set("label", Json::String(l.label));
        item.Set("layerIndex", Json::Int(int64_t(i + 1)));
        item.Set("source", Json::String(l.sourceParam == kNone ? "" : brain.params[l.sourceParam].name));
        item.Set("value", Json::Number(l.value));
        item.Set("rangeMin", Json::Number(l.rangeMin));
        item.Set("rangeMax", Json::Number(l.rangeMax));
        item.Set("fadeTicks", Json::Int(l.fadeTicks));
        item.Set("holders", holders(l.holders));
        gLayers.Push(item);
    }
    glue.Set("layers", gLayers);
    Json gEvents = Json::Array();
    for (const PEvent &e : brain.events) {
        Json item = Json::Object();
        item.Set("name", Json::String(e.name));
        item.Set("label", Json::String(e.label));
        std::vector<std::vector<Literal>> dnf;
        Json terms = Json::Array();
        if (ToDnf(e.trigger, kEventDnfTerms, &dnf)) {
            for (const auto &term : dnf) {
                Json literals = Json::Array();
                for (const Literal &l : term) {
                    Json lj = Json::Object();
                    if (l.kind == Literal::Kind::BoolParam) {
                        lj.Set("param", Json::String(brain.params[l.param].name));
                        lj.Set("op", Json::String(l.value ? "true" : "false"));
                    } else if (l.kind == Literal::Kind::CmpConst) {
                        lj.Set("param", Json::String(brain.params[l.param].name));
                        lj.Set("op", Json::String(CmpOpSymbol(l.op)));
                        lj.Set("value", Json::Number(double(l.number)));
                    } else if (l.kind == Literal::Kind::CmpParams) {
                        lj.Set("param", Json::String(brain.params[l.param].name));
                        lj.Set("op", Json::String(CmpOpSymbol(l.op)));
                        lj.Set("other", Json::String(brain.params[l.param2].name));
                    } else {
                        lj.Set("op", Json::String(l.kind == Literal::Kind::True ? "always" : "never"));
                    }
                    literals.Push(lj);
                }
                Json t = Json::Object();
                t.Set("literals", literals);
                terms.Push(t);
            }
        }
        item.Set("terms", terms);
        item.Set("edge", Json::String(e.edge == brain::EventEdge::Rising ? "rising"
                                      : e.edge == brain::EventEdge::Falling ? "falling"
                                                                            : "level"));
        item.Set("windowTicks", Json::Int(e.windowTicks));
        item.Set("holders", holders(e.holders));
        gEvents.Push(item);
    }
    glue.Set("events", gEvents);
    Json gLoco = Json::Array();
    for (const PLocomotion &m : brain.locomotion) {
        Json item = Json::Object();
        item.Set("name", Json::String(m.name));
        item.Set("label", Json::String(m.label));
        item.Set("mode", Json::String(m.mode == brain::LocomotionMode::Capsule ? "capsule" : "rootMotion"));
        item.Set("move", Json::String(m.moveParam == kNone ? "" : brain.params[m.moveParam].name));
        item.Set("maxSpeed", Json::Number(m.maxSpeed));
        item.Set("maxAccel", Json::Number(m.maxAccel));
        item.Set("holders", holders(m.holders));
        gLoco.Push(item);
    }
    glue.Set("locomotion", gLoco);
    Json axisMap = Json::Object();
    Json axisList = Json::Array(), signList = Json::Array();
    for (int k = 0; k < 3; ++k) {
        axisList.Push(Json::Int(axes.axis[k]));
        signList.Push(Json::Int(axes.sign[k]));
    }
    axisMap.Set("axis", axisList);
    axisMap.Set("sign", signList);
    axisMap.Set("metreScale", Json::Number(axes.metreScale));
    glue.Set("axisMap", axisMap);

    // --- Input System actions --------------------------------------------------
    Json asset = Json::Object();
    asset.Set("name", Json::String(base));
    Json maps = Json::Array();
    // One action map per context, and "Always" for bindings in none.
    std::vector<std::string> mapNames;
    for (const PContext &c : brain.contexts)
        mapNames.push_back(c.name);
    mapNames.push_back("Always");
    bool anyBinding = false;
    for (size_t m = 0; m < mapNames.size(); ++m) {
        const uint32_t contextIndex = m < brain.contexts.size() ? uint32_t(m) : kNone;
        Json map = Json::Object();
        map.Set("name", Json::String(mapNames[m]));
        map.Set("id", Json::String(Guid("map:" + brain.id + ":" + mapNames[m])));
        Json actions = Json::Array(), bindings = Json::Array();
        for (const PAction &a : brain.actions) {
            std::vector<const PBinding *> mine;
            for (const PBinding &b : a.bindings)
                if ((b.context < brain.contexts.size() ? b.context : kNone) == contextIndex)
                    mine.push_back(&b);
            if (mine.empty())
                continue;
            const bool button = a.type == brain::ValueType::Bool ||
                                a.type == brain::ValueType::Event;
            Json action = Json::Object();
            action.Set("name", Json::String(a.name));
            action.Set("type", Json::String(button ? "Button" : "Value"));
            action.Set("id", Json::String(Guid("action:" + a.id + ":" + mapNames[m])));
            action.Set("expectedControlType",
                       Json::String(button ? "Button"
                                    : a.type == brain::ValueType::Float2 ? "Vector2"
                                    : a.type == brain::ValueType::Float3 ? "Vector3"
                                                                         : "Axis"));
            action.Set("processors", Json::String(""));
            action.Set("interactions", Json::String(""));
            action.Set("initialStateCheck", Json::Bool(!button));
            Json bindingList = Json::Array();
            for (const PBinding *b : mine) {
                std::vector<std::string> paths;
                bool composite = false;
                const bool known = DevicePaths(b->device, &paths, &composite);
                if (!known || (composite && a.type != brain::ValueType::Float2)) {
                    report.dropped.push_back(
                        {ElementKind::InputBinding, a.channel, a.label + ":" + b->name,
                         a.id, "not translated",
                         known ? "device '" + b->device + "' does not fit a " +
                                     brain::ValueTypeName(a.type) + " channel"
                               : "device '" + b->device +
                                     "' is not in the Unity device table",
                         PortableRule::Input});
                    continue;
                }
                std::string interactions;
                if (b->trigger == "pressed")
                    interactions = "Press(behavior=0)";
                else if (b->trigger == "released")
                    interactions = "Press(behavior=1)";
                else if (b->trigger == "held")
                    interactions = "Hold(duration=" + FormatFloat(b->holdTime) + ")";
                else if (b->trigger == "tap")
                    interactions = "Tap(duration=" + FormatFloat(b->tapTime) + ")";
                std::string processors;
                const auto addProcessor = [&](const std::string &p) {
                    processors += (processors.empty() ? "" : ",") + p;
                };
                if (a.type == brain::ValueType::Float2 && !composite)
                    addProcessor("StickDeadzone(min=" + FormatFloat(b->deadzone) + ")");
                else if (a.type == brain::ValueType::Float)
                    addProcessor("AxisDeadzone(min=" + FormatFloat(b->deadzone) + ")");
                for (const std::string &mod : b->modifiers) {
                    if (mod == "negate")
                        addProcessor(a.type == brain::ValueType::Float2 ? "InvertVector2"
                                                                        : "Invert");
                    else if (mod == "normalize" && a.type == brain::ValueType::Float2)
                        addProcessor("NormalizeVector2");
                    else
                        report.lossy.push_back(
                            {ElementKind::InputBinding, a.channel, a.label + ":" + b->name,
                             a.id, "modifier " + mod,
                             "no Input System processor matches it; not applied",
                             PortableRule::Input});
                }
                const std::string bindingId = Guid("binding:" + a.id + ":" + b->name);
                const auto binding = [&](const std::string &name, const std::string &path,
                                         bool isComposite, bool part, const std::string &id) {
                    Json item = Json::Object();
                    item.Set("name", Json::String(name));
                    item.Set("id", Json::String(id));
                    item.Set("path", Json::String(path));
                    item.Set("interactions", Json::String(part ? "" : interactions));
                    item.Set("processors", Json::String(part ? "" : processors));
                    item.Set("groups", Json::String(""));
                    item.Set("action", Json::String(a.name));
                    item.Set("isComposite", Json::Bool(isComposite));
                    item.Set("isPartOfComposite", Json::Bool(part));
                    return item;
                };
                if (composite) {
                    bindings.Push(binding(b->name, "2DVector", true, false, bindingId));
                    static const char *const parts[4] = {"up", "down", "left", "right"};
                    for (int k = 0; k < 4; ++k)
                        bindings.Push(binding(parts[k], paths[k], false, true,
                                              Guid("binding:" + a.id + ":" + b->name +
                                                   ":" + parts[k])));
                } else {
                    bindings.Push(binding("", paths[0], false, false, bindingId));
                }
                anyBinding = true;
                bindingList.Push(Json::String(b->name));
            }
            actions.Push(action);
        }
        if (actions.Size() == 0)
            continue;
        map.Set("actions", actions);
        map.Set("bindings", bindings);
        maps.Push(map);
    }
    asset.Set("maps", maps);
    asset.Set("controlSchemes", Json::Array());
    if (!brain.contexts.empty())
        report.lossy.push_back(
            {ElementKind::InputContext, 0, brain.contexts[0].label, brain.contexts[0].id,
             "contexts as action maps",
             "each context is an action map the glue enables while the context is "
             "active; context priority and consumes have no Input System "
             "equivalent and are not translated",
             PortableRule::Input});
    Json gContexts = Json::Array();
    for (const PContext &c : brain.contexts) {
        Json item = Json::Object();
        item.Set("map", Json::String(c.name));
        item.Set("active", Json::Bool(c.active));
        item.Set("activeWhen", Json::String(c.activeWhenParam == kNone ? "" : brain.params[c.activeWhenParam].name));
        gContexts.Push(item);
    }
    glue.Set("contexts", gContexts);

    // --- report ------------------------------------------------------------------
    report.notes.push_back(
        "the Animator follows the brain's rules through its own transitions: "
        "one transition per update, list order for priority, interruption "
        "source Destination for interruptible blends and None for the others, "
        "fixed durations in whole ticks; minimum durations are Int conditions "
        "on usdbrain_ticks_* parameters the glue (UsdBrainAnimatorGlue) "
        "writes; set the Animator's update mode to Animate Physics and the "
        "fixed timestep to 1/" + FormatNumber(brain.tickRate) + " s");
    if (!brain.layers.empty())
        report.notes.push_back("layer weights are set by the glue each tick "
                               "(the brain's fade and cross-fade rules)");
    if (!brain.events.empty())
        report.notes.push_back(
            "events are the glue's OnBrainEvent C# event (name, phase) on the "
            "brain's ticks, not Animation Events, which fire on clip time");
    report.unverified.push_back(
        "Unity: the .controller YAML layout (class ids 91, 1107, 1102, 1101, "
        "serializedVersion values, field names) is written from Unity's "
        "documented serialization and Unity-saved files seen before; no Unity "
        "editor imported it here");
    report.unverified.push_back(
        "Unity: the Input System importer's script GUID "
        "8404be70184654265930450def6a9037 in the .inputactions .meta");
    report.unverified.push_back(
        "Unity: Animator semantics (one transition per update, list order, "
        "interruption sources, fixed-duration transitions in Animate Physics "
        "mode) are checked against a model of the documented behaviour "
        "(translators/tests/unity_model.py), not in Unity");

    // --- assets --------------------------------------------------------------------
    const auto meta = [&](const std::string &path, const std::string &importer) {
        return "fileFormatVersion: 2\nguid: " + Guid("asset:" + brain.id + ":" + path) +
               "\n" + importer;
    };
    const auto add = [&](const std::string &path, std::string bytes, const char *role) {
        Asset a;
        a.path = path;
        a.bytes = std::move(bytes);
        a.role = role;
        result->assets.push_back(std::move(a));
    };
    add(controllerPath, y, "Animator Controller");
    add(controllerPath + ".meta",
        meta(controllerPath, "NativeFormatImporter:\n  externalObjects: {}\n"
                             "  mainObjectFileID: 9100000\n  userData: ''\n"
                             "  assetBundleName: ''\n  assetBundleVariant: ''\n"),
        "meta");
    add(gluePath, glue.Write(true), "glue data (TextAsset)");
    add(gluePath + ".meta",
        meta(gluePath, "TextScriptImporter:\n  externalObjects: {}\n  userData: ''\n"
                       "  assetBundleName: ''\n  assetBundleVariant: ''\n"),
        "meta");
    add(scriptPath, EmbeddedTemplate("unity/UsdBrainAnimatorGlue.cs"), "glue behaviour");
    add(scriptPath + ".meta",
        "fileFormatVersion: 2\nguid: " + Guid("script:UsdBrainAnimatorGlue") +
            "\nMonoImporter:\n  externalObjects: {}\n  serializedVersion: 2\n"
            "  defaultReferences: []\n  executionOrder: 0\n  icon: {instanceID: 0}\n"
            "  userData: ''\n  assetBundleName: ''\n  assetBundleVariant: ''\n",
        "meta");
    if (anyBinding) {
        add(actionsPath, asset.Write(true), "Input System actions");
        add(actionsPath + ".meta",
            meta(actionsPath,
                 "ScriptedImporter:\n  internalIDToNameTable: []\n  externalObjects: {}\n"
                 "  serializedVersion: 2\n  userData: ''\n  assetBundleName: ''\n"
                 "  assetBundleVariant: ''\n  script: {fileID: 11500000, guid: "
                 "8404be70184654265930450def6a9037, type: 3}\n"
                 "  generateWrapperCode: 0\n  wrapperCodePath: ''\n"
                 "  wrapperClassName: ''\n  wrapperCodeNamespace: ''\n"),
            "meta");
    }

    std::vector<ManifestEntry> entries;
    ModelManifestEntries(brain, controllerPath, &entries);
    for (ManifestEntry &e : entries) {
        if (e.kind == "IntentChannel" || e.kind == "InputContext")
            e.asset = actionsPath;
        else if (e.kind == "Event" || e.kind == "Locomotion" || e.kind == "RigBinding")
            e.asset = gluePath;
    }
    return FinishTranslate(context, kEngine, std::move(entries), result);
}

} // namespace

std::unique_ptr<BrainTranslator>
MakeUnityTranslator()
{
    return std::make_unique<UnityTranslator>();
}

} // namespace brainXlate
