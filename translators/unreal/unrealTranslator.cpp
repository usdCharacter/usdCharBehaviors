// The Unreal translator. Unreal assets are binary (.uasset) and only the
// editor writes them, so this writes a neutral, deterministic JSON import
// description per asset (a StateTree for the logic, Enhanced Input actions
// and mapping contexts, a Blackboard, an Animation Blueprint for the
// cross-fades and layer weights the StateTree cannot blend) and an editor
// Python script, import_usdbrain.py, that builds them inside the editor.
// See translators/README.md, "Unreal".

#include "translators/core/conventions.h"
#include "translators/core/rigLimit.h"
#include "translators/core/targets.h"
#include "translators/core/templates.h"

#include <algorithm>
#include <map>
#include <set>

namespace brainXlate {

namespace {

const char kEngine[] = "unreal";

/// Enhanced Input key names of a brain device id; a 2D keyboard control
/// is four keys (up, down, left, right) with the modifiers Unreal's
/// templates use.
bool
DeviceKeys(const std::string &device, std::vector<std::string> *keys)
{
    static const std::map<std::string, std::string> gamepad = {
        {"leftStick", "Gamepad_Left2D"}, {"rightStick", "Gamepad_Right2D"},
        {"leftTrigger", "Gamepad_LeftTriggerAxis"}, {"rightTrigger", "Gamepad_RightTriggerAxis"},
        {"south", "Gamepad_FaceButton_Bottom"}, {"east", "Gamepad_FaceButton_Right"},
        {"west", "Gamepad_FaceButton_Left"}, {"north", "Gamepad_FaceButton_Top"},
        {"select", "Gamepad_Special_Left"}, {"start", "Gamepad_Special_Right"},
        {"leftShoulder", "Gamepad_LeftShoulder"}, {"rightShoulder", "Gamepad_RightShoulder"},
        {"leftStickPress", "Gamepad_LeftThumbstick"}, {"rightStickPress", "Gamepad_RightThumbstick"},
        {"dpadUp", "Gamepad_DPad_Up"}, {"dpadDown", "Gamepad_DPad_Down"},
        {"dpadLeft", "Gamepad_DPad_Left"}, {"dpadRight", "Gamepad_DPad_Right"}};
    static const std::map<std::string, std::string> named = {
        {"space", "SpaceBar"}, {"enter", "Enter"}, {"escape", "Escape"}, {"tab", "Tab"},
        {"shift", "LeftShift"}, {"ctrl", "LeftControl"}, {"alt", "LeftAlt"},
        {"up", "Up"}, {"down", "Down"}, {"left", "Left"}, {"right", "Right"}};
    keys->clear();
    const size_t colon = device.find(':');
    if (colon == std::string::npos)
        return false;
    const std::string family = device.substr(0, colon);
    const std::string control = device.substr(colon + 1);
    if (family == "gamepad") {
        const auto found = gamepad.find(control);
        if (found == gamepad.end())
            return false;
        keys->push_back(found->second);
        return true;
    }
    if (family == "keyboard") {
        if (control == "wasd") {
            *keys = {"W", "S", "A", "D"};
            return true;
        }
        if (control == "arrows") {
            *keys = {"Up", "Down", "Left", "Right"};
            return true;
        }
        if (control.size() == 1 && control[0] >= 'a' && control[0] <= 'z') {
            keys->push_back(std::string(1, char(control[0] - 'a' + 'A')));
            return true;
        }
        static const char *const digits[10] = {"Zero", "One", "Two", "Three", "Four",
                                               "Five", "Six", "Seven", "Eight", "Nine"};
        if (control.size() == 1 && control[0] >= '0' && control[0] <= '9') {
            keys->push_back(digits[control[0] - '0']);
            return true;
        }
        const auto found = named.find(control);
        if (found == named.end())
            return false;
        keys->push_back(found->second);
        return true;
    }
    if (family == "mouse") {
        if (control == "left" || control == "right" || control == "middle") {
            keys->push_back(std::string(control == "left" ? "Left" : control == "right" ? "Right" : "Middle") +
                            "MouseButton");
            return true;
        }
    }
    return false;
}

Json
Header(const char *kind, const brain::BrainDesc &desc, const PortableBrain &brain,
       const std::string &assetPath)
{
    Json json = Json::Object();
    json.Set("usdbrainUnreal", Json::Int(1));
    json.Set("kind", Json::String(kind));
    json.Set("brain", Json::String(desc.label));
    json.Set("brainId", Json::String(brain.id));
    json.Set("assetPath", Json::String(assetPath));
    return json;
}

class UnrealTranslator : public BrainTranslator {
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

bool
UnrealTranslator::Translate(const brain::BrainDesc &desc,
                            const TranslateContext &context,
                            TranslateResult *result) const
{
    *result = TranslateResult();
    TranslateReport &report = result->report;
    TargetTraits traits;
    traits.engine = kEngine;
    traits.rig = &UnrealRigCapabilities();
    PortableBrain brain;
    if (!BuildPortable(desc, context, traits, &brain, &report))
        return FinishTranslate(context, kEngine, {}, result);
    ReportOversizedEvents(brain, &report);

    const std::string stem = AssetStem(desc, context, kEngine);
    const size_t slash = stem.rfind('/');
    const std::string dir = slash == std::string::npos ? "" : stem.substr(0, slash + 1);
    const std::string base = slash == std::string::npos ? stem : stem.substr(slash + 1);
    const std::string package = "/Game/" + (dir.empty() ? std::string("UsdBrain/") : dir) + base;
    const FlatMachine &fm = brain.machine;
    const auto hint = [&](const std::string &key) {
        const auto found = context.root.hints.find(std::string(kEngine) + ":" + key);
        return found == context.root.hints.end() ? std::string() : found->second;
    };

    // --- Blackboard -----------------------------------------------------------
    Json blackboard = Header("BlackboardData", desc, brain, package + "/BB_" + base);
    Json keys = Json::Array();
    for (const Param &p : brain.params) {
        Json key = Json::Object();
        key.Set("name", Json::String(p.name));
        key.Set("id", Json::String(p.id));
        key.Set("label", Json::String(p.label));
        const char *type = "Float";
        switch (p.type) {
        case brain::ValueType::Bool:
        case brain::ValueType::Event: type = "Bool"; break;
        case brain::ValueType::Int: type = "Int"; break;
        case brain::ValueType::Float: type = "Float"; break;
        case brain::ValueType::Float2:
        case brain::ValueType::Float3: type = "Vector"; break;
        case brain::ValueType::Quatf: type = "Rotator"; break;
        }
        key.Set("keyType", Json::String(type));
        key.Set("brainType", Json::String(brain::ValueTypeName(p.type)));
        key.Set("writtenBy", Json::String(p.external ? "gameCode" : p.feed == ParamFeed::Channel ? "input" : "none"));
        key.Set("feed", Json::String(ParamFeedName(p.feed)));
        keys.Push(key);
        if (p.type == brain::ValueType::Quatf)
            report.lossy.push_back({ElementKind::Slot, p.slot, p.label, p.id, "quatf key",
                                    "a Blackboard has no quaternion key; a Rotator key holds it",
                                    PortableRule::Blackboard});
    }
    blackboard.Set("keys", keys);

    // --- StateTree ------------------------------------------------------------
    Json tree = Header("StateTree", desc, brain, package + "/ST_" + base);
    tree.Set("schema", Json::String("StateTreeComponentSchema"));
    tree.Set("blackboard", Json::String(package + "/BB_" + base));
    tree.Set("tickRate", Json::Number(brain.tickRate));
    Json states = Json::Array();
    for (uint32_t f = 0; f < fm.states.size(); ++f) {
        const FlatState &s = fm.states[f];
        Json state = Json::Object();
        state.Set("name", Json::String(s.name));
        state.Set("id", Json::String(s.id));
        state.Set("label", Json::String(s.label));
        Json transitions = Json::Array();
        for (uint32_t ti : fm.checkOrder[f]) {
            const FlatTransition &ft = fm.transitions[ti];
            Json t = Json::Object();
            t.Set("name", Json::String(ft.name));
            t.Set("id", Json::String(ft.id));
            t.Set("label", Json::String(ft.label));
            t.Set("to", Json::Int(ft.to));
            t.Set("trigger", Json::String("OnTick"));
            t.Set("priority", Json::String("Normal"));
            t.Set("condition", ExprJson(ft.guard, brain));
            Json gate = Json::Object();
            gate.Set("state", Json::String(desc.states[ft.gate].label));
            gate.Set("minTicks", Json::Int(ft.minTicks));
            t.Set("minDuration", gate);
            t.Set("blendTicks", Json::Int(ft.blendTicks));
            t.Set("curve", Json::Int(int(ft.curve)));
            t.Set("interruptible", Json::Bool(ft.interruptible));
            transitions.Push(t);
        }
        state.Set("transitions", transitions);
        states.Push(state);
    }
    tree.Set("states", states);
    tree.Set("initial", Json::Int(fm.present && fm.initial != kNone ? int64_t(fm.initial) : -1));
    Json rules = GlueDataJson(desc, brain, kEngine);
    tree.Set("brainRules", rules);
    tree.Set("tasks", [] {
        Json tasks = Json::Array();
        Json state = Json::Object();
        state.Set("name", Json::String("UsdBrainDriveAnimation"));
        state.Set("does", Json::String(
            "writes ActiveState and the layer weights to the Animation Blueprint, "
            "raises the events and moves the character, by brainRules"));
        tasks.Push(state);
        return tasks;
    }());

    // --- Animation Blueprint ------------------------------------------------
    Json anim = Header("AnimBlueprint", desc, brain, package + "/ABP_" + base);
    anim.Set("skeleton", Json::String(hint("skeleton")));
    Json animStates = Json::Array();
    for (const FlatState &s : fm.states)
        animStates.Push(Json::String(s.name));
    Json machine = Json::Object();
    machine.Set("name", Json::String(fm.present ? fm.name : std::string("Main")));
    machine.Set("states", animStates);
    Json animTransitions = Json::Array();
    std::set<std::pair<uint32_t, uint32_t>> pairs;
    for (const FlatTransition &ft : fm.transitions) {
        if (ft.from == ft.to || !pairs.insert({ft.from, ft.to}).second)
            continue;
        Json t = Json::Object();
        t.Set("from", Json::String(fm.states[ft.from].name));
        t.Set("to", Json::String(fm.states[ft.to].name));
        t.Set("rule", Json::String("ActiveState == " + fm.states[ft.to].name));
        t.Set("crossfadeSeconds", Json::Number(double(ft.blendTicks) / brain.tickRate));
        static const char *const blend[4] = {"Linear", "Cubic", "QuadraticInOut", "QuadraticInOut"};
        t.Set("blendOption", Json::String(blend[int(ft.curve) & 3]));
        animTransitions.Push(t);
    }
    machine.Set("transitions", animTransitions);
    anim.Set("stateMachine", machine);
    Json animLayers = Json::Array();
    for (const PLayer &l : brain.layers) {
        Json item = Json::Object();
        item.Set("name", Json::String(l.name));
        item.Set("node", Json::String("LayeredBlendPerBone"));
        item.Set("weightVariable", Json::String("Weight_" + l.name));
        item.Set("rigInput", Json::String(l.rigInputName));
        animLayers.Push(item);
    }
    anim.Set("layers", animLayers);
    Json controls = Json::Array();
    for (const PRigTarget &t : brain.rigTargets) {
        Json item = Json::Object();
        item.Set("name", Json::String(t.name));
        item.Set("label", Json::String(t.label));
        item.Set("maps", Json::String(t.engineObject));
        item.Set("rigInput", Json::String(t.rigInputName));
        item.Set("source", Json::String(t.sourceParam == kNone ? "" : brain.params[t.sourceParam].name));
        controls.Push(item);
    }
    anim.Set("controlRig", controls);
    Json variables = Json::Array();
    variables.Push(Json::String("ActiveState"));
    for (const PLayer &l : brain.layers)
        variables.Push(Json::String("Weight_" + l.name));
    anim.Set("variables", variables);
    if (!brain.layers.empty() || !fm.transitions.empty())
        report.lossy.push_back(
            {ElementKind::Machine, fm.desc, fm.label, fm.id, "states in two assets",
             "the StateTree holds the logic and does not blend poses; the "
             "Animation Blueprint mirrors its states for the cross-fades and "
             "layer weights and follows ActiveState, one tick behind in the "
             "pose on a real engine (the description is exact in states)",
             PortableRule::Target});

    // --- Enhanced Input -------------------------------------------------------
    Json input = Header("EnhancedInput", desc, brain, package + "/Input");
    Json inputActions = Json::Array();
    for (const PAction &a : brain.actions) {
        Json item = Json::Object();
        item.Set("name", Json::String("IA_" + a.name));
        item.Set("id", Json::String(a.id));
        item.Set("label", Json::String(a.label));
        const char *valueType = a.type == brain::ValueType::Float2   ? "Axis2D"
                                : a.type == brain::ValueType::Float3 ? "Axis3D"
                                : a.type == brain::ValueType::Float  ? "Axis1D"
                                                                     : "Boolean";
        item.Set("valueType", Json::String(valueType));
        item.Set("parameter", Json::String(a.param == kNone ? "" : brain.params[a.param].name));
        inputActions.Push(item);
    }
    input.Set("actions", inputActions);
    Json contexts = Json::Array();
    std::vector<std::string> contextNames;
    for (const PContext &c : brain.contexts)
        contextNames.push_back(c.name);
    contextNames.push_back("Always");
    for (size_t ci = 0; ci < contextNames.size(); ++ci) {
        const uint32_t index = ci < brain.contexts.size() ? uint32_t(ci) : kNone;
        Json ctx = Json::Object();
        ctx.Set("name", Json::String("IMC_" + contextNames[ci]));
        ctx.Set("id", Json::String(index == kNone ? brain.id + "#always" : brain.contexts[index].id));
        ctx.Set("priority", Json::Int(index == kNone ? 0 : brain.contexts[index].priority));
        ctx.Set("active", Json::Bool(index == kNone ? true : brain.contexts[index].active));
        ctx.Set("activeWhen", Json::String(index == kNone || brain.contexts[index].activeWhenParam == kNone
                                               ? ""
                                               : brain.params[brain.contexts[index].activeWhenParam].name));
        Json mappings = Json::Array();
        for (const PAction &a : brain.actions)
            for (const PBinding &b : a.bindings) {
                if ((b.context < brain.contexts.size() ? b.context : kNone) != index)
                    continue;
                std::vector<std::string> keyNames;
                const bool known = DeviceKeys(b.device, &keyNames);
                const bool composite = keyNames.size() == 4;
                if (!known || (composite && a.type != brain::ValueType::Float2)) {
                    report.dropped.push_back(
                        {ElementKind::InputBinding, a.channel, a.label + ":" + b.name, a.id,
                         "not translated",
                         known ? "device '" + b.device + "' does not fit a " +
                                     brain::ValueTypeName(a.type) + " channel"
                               : "device '" + b.device + "' is not in the Unreal key table",
                         PortableRule::Input});
                    continue;
                }
                Json triggers = Json::Array();
                Json trigger = Json::Object();
                if (b.trigger == "pressed")
                    trigger.Set("class", Json::String("Pressed"));
                else if (b.trigger == "released")
                    trigger.Set("class", Json::String("Released"));
                else if (b.trigger == "held") {
                    trigger.Set("class", Json::String("Hold"));
                    trigger.Set("HoldTimeThreshold", Json::Number(b.holdTime));
                } else if (b.trigger == "tap") {
                    trigger.Set("class", Json::String("Tap"));
                    trigger.Set("TapReleaseTimeThreshold", Json::Number(b.tapTime));
                }
                if (trigger.Find("class"))
                    triggers.Push(trigger);
                for (size_t k = 0; k < keyNames.size(); ++k) {
                    Json mapping = Json::Object();
                    mapping.Set("action", Json::String("IA_" + a.name));
                    mapping.Set("binding", Json::String(b.name));
                    mapping.Set("key", Json::String(keyNames[k]));
                    Json modifiers = Json::Array();
                    const auto modifier = [&](const char *cls) {
                        Json m = Json::Object();
                        m.Set("class", Json::String(cls));
                        return m;
                    };
                    if (!composite && a.type != brain::ValueType::Bool &&
                        a.type != brain::ValueType::Event) {
                        Json dead = modifier("DeadZone");
                        dead.Set("LowerThreshold", Json::Number(b.deadzone));
                        modifiers.Push(dead);
                    }
                    if (composite) {
                        // up, down, left, right: Unreal's 2D key pattern.
                        if (k <= 1)
                            modifiers.Push(modifier("SwizzleAxis"));
                        if (k == 1 || k == 2)
                            modifiers.Push(modifier("Negate"));
                    }
                    for (const std::string &m : b.modifiers) {
                        if (m == "negate")
                            modifiers.Push(modifier("Negate"));
                        else if (m == "swizzleYX")
                            modifiers.Push(modifier("SwizzleAxis"));
                        else if (k == 0)
                            report.lossy.push_back(
                                {ElementKind::InputBinding, a.channel, a.label + ":" + b.name,
                                 a.id, "modifier " + m,
                                 "no Enhanced Input modifier matches it; not applied",
                                 PortableRule::Input});
                    }
                    mapping.Set("modifiers", modifiers);
                    mapping.Set("triggers", triggers);
                    mappings.Push(mapping);
                }
            }
        if (mappings.Size() == 0)
            continue;
        ctx.Set("mappings", mappings);
        contexts.Push(ctx);
    }
    input.Set("mappingContexts", contexts);
    if (!brain.contexts.empty())
        report.lossy.push_back(
            {ElementKind::InputContext, 0, brain.contexts[0].label, brain.contexts[0].id,
             "consumes",
             "contexts become mapping contexts with their priority; brain:consumes "
             "has no per-context switch in Enhanced Input and is not translated",
             PortableRule::Input});

    // --- the index and the importer --------------------------------------------
    const std::string inputPath = stem + "_Input.json";
    const std::string bbPath = stem + "_Blackboard.json";
    const std::string treePath = stem + "_StateTree.json";
    const std::string animPath = stem + "_AnimBP.json";
    Json index = Header("Index", desc, brain, package);
    Json files = Json::Array();
    for (const std::string &p : {inputPath, bbPath, treePath, animPath})
        files.Push(Json::String(p.substr(dir.size())));
    index.Set("descriptions", files);
    const AxisMap axes = AxisMapFor(kEngine, brain.upAxis, brain.metersPerUnit);
    index.Set("conventions", Json::String(DescribeAxisMap(axes)));

    report.notes.push_back(
        "nothing here was run in Unreal: the JSON descriptions are validated "
        "against translators/unreal/usdbrain_import.schema.json and the "
        "StateTree's logic is checked against a model "
        "(translators/tests/unreal_model.py)");
    report.notes.push_back(
        "import in the editor: py \"" + dir + "import_usdbrain.py\" \"" +
        stem + "_import.json\" (InputAction, InputMappingContext and "
        "BlackboardData are created in full; the StateTree and the Animation "
        "Blueprint are created as assets whose states and graphs must be "
        "built by hand from the description: the importer logs them)");
    report.unverified.push_back(
        "Unreal: the importer's use of the unreal Python API (AssetTools "
        "create_asset with InputAction, InputMappingContext, BlackboardData, "
        "StateTree and AnimBlueprint factories; EditorAssetLibrary metadata "
        "tags) is written from the documented API and never run");
    report.unverified.push_back(
        "Unreal: StateTree semantics (OnTick transitions of the active state "
        "in order, conditions as an expression, one transition per tick) are "
        "checked against a model, not in Unreal");
    report.unverified.push_back("Unreal: Enhanced Input key names (Gamepad_Left2D, ...)");

    const auto add = [&](const std::string &path, std::string bytes, const char *role) {
        Asset a;
        a.path = path;
        a.bytes = std::move(bytes);
        a.role = role;
        result->assets.push_back(std::move(a));
    };
    add(stem + "_import.json", index.Write(true), "import index");
    add(inputPath, input.Write(true), "Enhanced Input description");
    add(bbPath, blackboard.Write(true), "Blackboard description");
    add(treePath, tree.Write(true), "StateTree description");
    add(animPath, anim.Write(true), "Animation Blueprint description");
    add(dir + "import_usdbrain.py", EmbeddedTemplate("unreal/import_usdbrain.py"),
        "editor importer (never run here)");

    std::vector<ManifestEntry> entries;
    ModelManifestEntries(brain, treePath, &entries);
    for (ManifestEntry &e : entries) {
        if (e.kind == "IntentChannel" || e.kind == "InputContext")
            e.asset = inputPath;
        else if (e.kind == "BlackboardSlot")
            e.asset = bbPath;
        else if (e.kind == "LayerDrive" || e.kind == "RigBinding")
            e.asset = animPath;
    }
    return FinishTranslate(context, kEngine, std::move(entries), result);
}

} // namespace

std::unique_ptr<BrainTranslator>
MakeUnrealTranslator()
{
    return std::make_unique<UnrealTranslator>();
}

} // namespace brainXlate
