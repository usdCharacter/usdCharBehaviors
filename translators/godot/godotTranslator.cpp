// The Godot translator: an AnimationTree with a state machine, InputMap
// actions, and the glue scripts for what Godot's nodes do not express.
// See translators/README.md, "Godot".

#include "translators/core/conventions.h"
#include "translators/core/rigLimit.h"
#include "translators/core/targets.h"
#include "translators/core/templates.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

namespace brainXlate {

namespace {

const char kEngine[] = "godot";

/// Names a generated property may not take on the brain node: GDScript
/// keywords, Node properties and the glue's own members.
const std::set<std::string> &
Reserved()
{
    static const std::set<std::string> names = {
        "if", "elif", "else", "for", "while", "match", "break", "continue",
        "pass", "return", "class", "class_name", "extends", "is", "in", "as",
        "self", "signal", "func", "static", "const", "enum", "var", "await",
        "preload", "true", "false", "null", "not", "and", "or", "PI", "TAU",
        "INF", "NAN", "void", "super", "breakpoint", "assert", "yield", "when",
        "name", "owner", "process_mode", "process_priority",
        "process_physics_priority", "process_thread_group",
        "editor_description", "multiplayer", "unique_name_in_owner",
        "scene_file_path", "script", "tick", "autotick", "tree_path",
        "body_path", "gate", "set", "get", "push_channel", "set_parameter",
        "brain_tick", "current_state", "current_state_label"};
    return names;
}

std::string
GdString(const std::string &text)
{
    return JsonQuote(text);
}

/// Text for a one-line comment of a generated script or resource. Labels
/// and ids are authored strings: a line break in one would end the comment
/// and make the rest code (a GDScript statement, a resource key), so every
/// control character becomes '?'.
std::string
GdComment(const std::string &text)
{
    std::string out;
    for (const char c : text)
        out += (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) ? '?' : c;
    return out;
}

std::string
GdFloat(double value)
{
    std::string text = FormatNumber(value);
    if (text.find_first_of(".eE") == std::string::npos)
        text += ".0";
    return text;
}

std::string
TypeName(brain::ValueType type)
{
    return brain::ValueTypeName(type);
}

Json
ValueJson(const brain::Value &v)
{
    switch (v.type) {
    case brain::ValueType::Bool:
    case brain::ValueType::Event: return Json::Bool(v.i != 0);
    case brain::ValueType::Int: return Json::Int(v.i);
    case brain::ValueType::Float: return Json::Number(double(v.f[0]));
    default: {
        Json array = Json::Array();
        for (int k = 0; k < brain::ValueTypeFloatCount(v.type); ++k)
            array.Push(Json::Number(double(v.f[k])));
        return array;
    }
    }
}

std::string
GdDeclaration(const Param &p)
{
    const brain::Value &v = p.initial;
    switch (p.type) {
    case brain::ValueType::Bool:
    case brain::ValueType::Event:
        return "var " + p.name + ": bool = " + (v.i ? "true" : "false");
    case brain::ValueType::Int:
        return "var " + p.name + ": int = " + std::to_string(v.i);
    case brain::ValueType::Float:
        return "var " + p.name + ": float = " + GdFloat(v.f[0]);
    case brain::ValueType::Float2:
        return "var " + p.name + ": Vector2 = Vector2(" + GdFloat(v.f[0]) +
               ", " + GdFloat(v.f[1]) + ")";
    case brain::ValueType::Float3:
        return "var " + p.name + ": Vector3 = Vector3(" + GdFloat(v.f[0]) +
               ", " + GdFloat(v.f[1]) + ", " + GdFloat(v.f[2]) + ")";
    case brain::ValueType::Quatf:
        return "var " + p.name + ": Quaternion = Quaternion(" +
               GdFloat(v.f[0]) + ", " + GdFloat(v.f[1]) + ", " +
               GdFloat(v.f[2]) + ", " + GdFloat(v.f[3]) + ")";
    }
    return "var " + p.name;
}

/// One InputMap event as Godot's project.godot text writes it.
struct GdEvent {
    enum class Kind { JoyAxis, JoyButton, Key, Mouse } kind = Kind::JoyButton;
    int code = 0;
    double axisValue = 1;
};

std::string
EventText(const GdEvent &e)
{
    const std::string head = "\"resource_local_to_scene\":false,\"resource_name\":\"\",\"device\":-1,";
    switch (e.kind) {
    case GdEvent::Kind::JoyAxis:
        return "Object(InputEventJoypadMotion," + head + "\"axis\":" +
               std::to_string(e.code) + ",\"axis_value\":" + GdFloat(e.axisValue) +
               ",\"script\":null)";
    case GdEvent::Kind::JoyButton:
        return "Object(InputEventJoypadButton," + head + "\"button_index\":" +
               std::to_string(e.code) + ",\"pressure\":0.0,\"pressed\":false,\"script\":null)";
    case GdEvent::Kind::Key:
        return "Object(InputEventKey," + head +
               "\"window_id\":0,\"alt_pressed\":false,\"shift_pressed\":false,"
               "\"ctrl_pressed\":false,\"meta_pressed\":false,\"pressed\":false,"
               "\"keycode\":0,\"physical_keycode\":" +
               std::to_string(e.code) +
               ",\"key_label\":0,\"unicode\":0,\"location\":0,\"echo\":false,\"script\":null)";
    case GdEvent::Kind::Mouse:
        return "Object(InputEventMouseButton," + head +
               "\"window_id\":0,\"alt_pressed\":false,\"shift_pressed\":false,"
               "\"ctrl_pressed\":false,\"meta_pressed\":false,\"button_mask\":0,"
               "\"position\":Vector2(0, 0),\"global_position\":Vector2(0, 0),"
               "\"factor\":1.0,\"button_index\":" +
               std::to_string(e.code) +
               ",\"canceled\":false,\"pressed\":false,\"double_click\":false,\"script\":null)";
    }
    return "null";
}

/// The device table: a brain device id to Godot events. A 2D control gives
/// four events (negative x, positive x, negative y, positive y; stick up
/// is positive y); a 1D or button control one.
bool
DeviceEvents(const std::string &device, std::vector<GdEvent> *out)
{
    using K = GdEvent::Kind;
    const auto axis = [](int code, double value) {
        GdEvent e;
        e.kind = K::JoyAxis;
        e.code = code;
        e.axisValue = value;
        return e;
    };
    const auto button = [](K kind, int code) {
        GdEvent e;
        e.kind = kind;
        e.code = code;
        return e;
    };
    static const std::map<std::string, int> buttons = {
        {"south", 0}, {"east", 1}, {"west", 2}, {"north", 3}, {"select", 4},
        {"guide", 5}, {"start", 6}, {"leftStickPress", 7},
        {"rightStickPress", 8}, {"leftShoulder", 9}, {"rightShoulder", 10},
        {"dpadUp", 11}, {"dpadDown", 12}, {"dpadLeft", 13}, {"dpadRight", 14}};
    static const std::map<std::string, int> keys = {
        {"space", 32}, {"enter", 4194309}, {"escape", 4194305},
        {"tab", 4194306}, {"shift", 4194325}, {"ctrl", 4194326},
        {"alt", 4194328}, {"up", 4194320}, {"down", 4194322},
        {"left", 4194319}, {"right", 4194321}};
    out->clear();
    const size_t colon = device.find(':');
    if (colon == std::string::npos)
        return false;
    const std::string family = device.substr(0, colon);
    const std::string control = device.substr(colon + 1);
    if (family == "gamepad") {
        if (control == "leftStick" || control == "rightStick") {
            const int x = control == "leftStick" ? 0 : 2;
            *out = {axis(x, -1), axis(x, 1), axis(x + 1, 1), axis(x + 1, -1)};
            return true;
        }
        if (control == "leftTrigger" || control == "rightTrigger") {
            *out = {axis(control == "leftTrigger" ? 4 : 5, 1)};
            return true;
        }
        const auto b = buttons.find(control);
        if (b == buttons.end())
            return false;
        *out = {button(K::JoyButton, b->second)};
        return true;
    }
    if (family == "keyboard") {
        if (control == "wasd") {
            *out = {button(K::Key, 'A'), button(K::Key, 'D'),
                    button(K::Key, 'S'), button(K::Key, 'W')};
            return true;
        }
        if (control == "arrows") {
            *out = {button(K::Key, 4194319), button(K::Key, 4194321),
                    button(K::Key, 4194322), button(K::Key, 4194320)};
            return true;
        }
        if (control.size() == 1 && ((control[0] >= 'a' && control[0] <= 'z') ||
                                    (control[0] >= '0' && control[0] <= '9'))) {
            *out = {button(K::Key, std::toupper(control[0]))};
            return true;
        }
        const auto k = keys.find(control);
        if (k == keys.end())
            return false;
        *out = {button(K::Key, k->second)};
        return true;
    }
    if (family == "mouse") {
        static const std::map<std::string, int> mouse = {
            {"left", 1}, {"right", 2}, {"middle", 3}};
        const auto m = mouse.find(control);
        if (m == mouse.end())
            return false;
        *out = {button(K::Mouse, m->second)};
        return true;
    }
    return false;
}

/// Godot Curve data for a brain blend curve: cubic Hermite with these end
/// tangents is exactly linear, smoothstep, t^2 and 1 - (1 - t)^2.
std::string
CurveData(brain::BlendCurve curve)
{
    double m0 = 0, m1 = 0;
    switch (curve) {
    case brain::BlendCurve::Linear: m0 = 1; m1 = 1; break;
    case brain::BlendCurve::Smoothstep: break;
    case brain::BlendCurve::EaseIn: m1 = 2; break;
    case brain::BlendCurve::EaseOut: m0 = 2; break;
    }
    return "_data = [Vector2(0, 0), 0.0, " + GdFloat(m0) +
           ", 0, 0, Vector2(1, 1), " + GdFloat(m1) + ", 0.0, 0, 0]\npoint_count = 2\n";
}

class GodotTranslator : public BrainTranslator {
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

struct GodotTransition {
    uint32_t from = kNone, to = kNone;
    int priority = 0;
    std::string expression;
    double xfade = 0;
    brain::BlendCurve curve = brain::BlendCurve::Smoothstep;
};

bool
GodotTranslator::Translate(const brain::BrainDesc &desc,
                           const TranslateContext &context,
                           TranslateResult *result) const
{
    *result = TranslateResult();
    TranslateReport &report = result->report;
    TargetTraits traits;
    traits.engine = kEngine;
    traits.rig = &GodotRigCapabilities();
    PortableBrain brain;
    if (!BuildPortable(desc, context, traits, &brain, &report))
        return FinishTranslate(context, kEngine, {}, result);

    // Property names on the brain node may not shadow Godot's.
    // The suffixed name must not be another slot's (tick and tick_slot).
    {
        std::set<std::string> used;
        for (const Param &p : brain.params)
            used.insert(p.name);
        for (Param &p : brain.params)
            if (Reserved().count(p.name)) {
                std::string name = p.name + "_slot";
                for (int k = 2; used.count(name) || Reserved().count(name); ++k)
                    name = p.name + "_slot_" + std::to_string(k);
                used.insert(name);
                p.name = name;
            }
    }

    const std::string stem = AssetStem(desc, context, kEngine);
    const size_t slash = stem.rfind('/');
    const std::string dir = slash == std::string::npos ? "" : stem.substr(0, slash + 1);
    const std::string base = slash == std::string::npos ? stem : stem.substr(slash + 1);
    const std::string treePath = stem + "_tree.tres";
    const std::string clipsPath = stem + "_clips.tres";
    const std::string scenePath = stem + ".tscn";
    const std::string brainScript = stem + "_brain.gd";
    const std::string inputScript = stem + "_input.gd";
    const std::string inputMapPath = stem + "_project_input.godot";
    const AxisMap axes = AxisMapFor(kEngine, brain.upAxis, brain.metersPerUnit);
    const FlatMachine &fm = brain.machine;
    const ExprSyntax syntax;

    const auto stateLabel = [&](uint32_t s) { return desc.states[s].label; };

    // --- transitions: one Godot transition per (from, to) ------------------
    std::vector<GodotTransition> gdTransitions;
    std::vector<std::string> guardTexts(fm.transitions.size());
    for (size_t i = 0; i < fm.transitions.size(); ++i)
        guardTexts[i] = PrintExpr(fm.transitions[i].guard, brain, syntax);
    for (uint32_t f = 0; f < fm.states.size(); ++f) {
        const std::vector<uint32_t> &order = fm.checkOrder[f];
        std::vector<uint32_t> destinations;
        for (uint32_t ti : order) {
            const uint32_t to = fm.transitions[ti].to;
            if (to != f &&
                std::find(destinations.begin(), destinations.end(), to) ==
                    destinations.end())
                destinations.push_back(to);
        }
        for (uint32_t to : destinations) {
            GodotTransition gt;
            gt.from = f;
            gt.to = to;
            size_t first = order.size();
            std::vector<std::string> terms;
            for (size_t pos = 0; pos < order.size(); ++pos) {
                const FlatTransition &ft = fm.transitions[order[pos]];
                if (ft.to != to)
                    continue;
                if (first == order.size()) {
                    first = pos;
                    gt.priority = int(pos);
                    // The brain's blend in whole ticks, as the runtime
                    // counts it, so Godot's fade ends on the same tick.
                    gt.xfade = double(ft.blendTicks) / brain.tickRate;
                    gt.curve = ft.curve;
                }
                std::string term = "(gate(" + std::to_string(order[pos]) +
                                   ") and " + guardTexts[order[pos]];
                // Transitions the brain checks first that Godot would not
                // prefer: self transitions anywhere before, and others to
                // another state between the first instance and this one.
                for (size_t j = 0; j < pos; ++j) {
                    const FlatTransition &other = fm.transitions[order[j]];
                    if (other.to == to)
                        continue;
                    if (other.to == f || j > first)
                        term += " and not (gate(" + std::to_string(order[j]) +
                                ") and " + guardTexts[order[j]] + ")";
                }
                term += ")";
                terms.push_back(term);
                if (gt.xfade != double(ft.blendTicks) / brain.tickRate ||
                    gt.curve != ft.curve)
                    report.lossy.push_back(
                        {ElementKind::Transition, ft.desc, ft.label, ft.id,
                         "blend of a merged transition",
                         "Godot keeps one transition per pair of states; this "
                         "one shares the cross-fade time and curve of the "
                         "first transition to the same state (layer weights "
                         "and events still follow its own)",
                         PortableRule::Target});
            }
            for (size_t k = 0; k < terms.size(); ++k)
                gt.expression += (k ? " or " : "") + terms[k];
            gdTransitions.push_back(gt);
        }
    }
    bool interrupts = false;
    for (const FlatTransition &ft : fm.transitions)
        interrupts = interrupts || (ft.blendTicks > 0 && ft.interruptible);
    if (interrupts)
        report.lossy.push_back(
            {ElementKind::Machine, fm.desc, fm.label, fm.id,
             "interrupting a cross-fade",
             "Godot's state machine takes no transition while it cross-fades; "
             "when the brain would (interruptible blends), the brain node "
             "starts the new state directly (AnimationNodeStateMachinePlayback"
             ".start), so the state and its tick match but the pose cuts "
             "instead of blending from the blend",
             PortableRule::Target});
    for (const FlatTransition &ft : fm.transitions)
        if (ft.to == ft.from)
            report.lossy.push_back(
                {ElementKind::Transition, ft.desc, ft.label, ft.id,
                 "self transition",
                 "Godot's state machine cannot re-enter the state it is in: the "
                 "transition is not taken (no exit, re-entry or blend), but it "
                 "still blocks the transitions the brain checks after it",
                 PortableRule::Target});

    // --- the AnimationTree (a blend tree around the state machine) ------
    std::string tree = "[gd_resource type=\"AnimationNodeBlendTree\" format=3]\n\n";
    tree += "; usdBrain: brain '" + GdComment(desc.label) + "' -- written by brainxlate; "
            "a re-export updates it in place by brain:id\n\n";
    std::set<brain::BlendCurve> curves;
    for (const GodotTransition &gt : gdTransitions)
        if (gt.xfade > 0)
            curves.insert(gt.curve);
    const auto curveId = [](brain::BlendCurve c) {
        static const char *const names[4] = {"Curve_linear", "Curve_smoothstep",
                                             "Curve_easeIn", "Curve_easeOut"};
        return std::string(names[uint8_t(c) & 3]);
    };
    for (brain::BlendCurve c : curves)
        tree += "[sub_resource type=\"Curve\" id=\"" + curveId(c) + "\"]\n" +
                CurveData(c) + "\n";
    for (uint32_t f = 0; f < fm.states.size(); ++f)
        tree += "[sub_resource type=\"AnimationNodeAnimation\" id=\"State_" +
                std::to_string(f) + "\"]\nanimation = &\"brain/" +
                fm.states[f].name + "\"\n\n";
    if (fm.present && fm.initial != kNone)
        tree += "[sub_resource type=\"AnimationNodeStateMachineTransition\" "
                "id=\"Transition_start\"]\nadvance_mode = 2\n\n";
    for (size_t i = 0; i < gdTransitions.size(); ++i) {
        const GodotTransition &gt = gdTransitions[i];
        tree += "[sub_resource type=\"AnimationNodeStateMachineTransition\" id=\"Transition_" +
                std::to_string(i) + "\"]\n";
        if (gt.xfade > 0) {
            tree += "xfade_time = " + GdFloat(gt.xfade) + "\n";
            tree += "xfade_curve = SubResource(\"" + curveId(gt.curve) + "\")\n";
        }
        tree += "priority = " + std::to_string(gt.priority) + "\n";
        tree += "advance_mode = 2\n";
        tree += "advance_expression = " + GdString(gt.expression) + "\n\n";
    }
    tree += "[sub_resource type=\"AnimationNodeStateMachine\" id=\"StateMachine\"]\n";
    for (uint32_t f = 0; f < fm.states.size(); ++f) {
        const std::string &name = fm.states[f].name;
        tree += "states/" + name + "/node = SubResource(\"State_" +
                std::to_string(f) + "\")\n";
        tree += "states/" + name + "/position = Vector2(" +
                std::to_string(200 + 200 * (f % 4)) + ", " +
                std::to_string(100 * (f / 4)) + ")\n";
    }
    tree += "transitions = [";
    bool firstTransition = true;
    if (fm.present && fm.initial != kNone) {
        tree += "\"Start\", " + GdString(fm.states[fm.initial].name) +
                ", SubResource(\"Transition_start\")";
        firstTransition = false;
    }
    for (size_t i = 0; i < gdTransitions.size(); ++i) {
        tree += std::string(firstTransition ? "" : ", ") +
                GdString(fm.states[gdTransitions[i].from].name) + ", " +
                GdString(fm.states[gdTransitions[i].to].name) +
                ", SubResource(\"Transition_" + std::to_string(i) + "\")";
        firstTransition = false;
    }
    tree += "]\n\n";
    for (size_t l = 0; l < brain.layers.size(); ++l) {
        tree += "[sub_resource type=\"AnimationNodeAnimation\" id=\"LayerClip_" +
                std::to_string(l) + "\"]\nanimation = &\"brain/layer_" +
                brain.layers[l].name + "\"\n\n";
        tree += "[sub_resource type=\"AnimationNodeBlend2\" id=\"Layer_" +
                std::to_string(l) + "\"]\n\n";
    }
    tree += "[resource]\n";
    tree += "nodes/States/node = SubResource(\"StateMachine\")\n";
    tree += "nodes/States/position = Vector2(0, 0)\n";
    std::string connections;
    std::string previous = "States";
    for (size_t l = 0; l < brain.layers.size(); ++l) {
        const std::string node = "Layer_" + brain.layers[l].name;
        const std::string clip = "LayerClip_" + brain.layers[l].name;
        tree += "nodes/" + node + "/node = SubResource(\"Layer_" +
                std::to_string(l) + "\")\n";
        tree += "nodes/" + node + "/position = Vector2(" +
                std::to_string(300 + 300 * l) + ", 0)\n";
        tree += "nodes/" + clip + "/node = SubResource(\"LayerClip_" +
                std::to_string(l) + "\")\n";
        tree += "nodes/" + clip + "/position = Vector2(" +
                std::to_string(100 + 300 * l) + ", 200)\n";
        connections += ", &\"" + node + "\", 0, &\"" + previous + "\", &\"" +
                       node + "\", 1, &\"" + clip + "\"";
        previous = node;
    }
    tree += "node_connections = [&\"output\", 0, &\"" + previous + "\"" +
            connections + "]\n";

    // --- the clip library: placeholder clips to replace with the character's
    std::string clips = "[gd_resource type=\"AnimationLibrary\" format=3]\n\n";
    clips += "; usdBrain placeholder clips: one per state and layer. Replace "
             "each with the character's animation of the same name.\n\n";
    std::vector<std::string> clipNames;
    for (const FlatState &s : fm.states)
        clipNames.push_back(s.name);
    for (const PLayer &l : brain.layers)
        clipNames.push_back("layer_" + l.name);
    for (size_t i = 0; i < clipNames.size(); ++i)
        clips += "[sub_resource type=\"Animation\" id=\"Clip_" + std::to_string(i) +
                 "\"]\nresource_name = " + GdString(clipNames[i]) +
                 "\nloop_mode = 1\n"
                 // An empty method track on the brain node: Godot's mixer
                 // does not advance time through clips that have no track
                 // at all, and this is where event method calls would go.
                 "tracks/0/type = \"method\"\ntracks/0/imported = false\n"
                 "tracks/0/enabled = true\ntracks/0/path = NodePath(\"Brain\")\n"
                 "tracks/0/interp = 1\ntracks/0/loop_wrap = true\n"
                 "tracks/0/keys = {\n\"times\": PackedFloat32Array(),\n"
                 "\"transitions\": PackedFloat32Array(),\n\"values\": []\n}\n\n";
    clips += "[resource]\n_data = {\n";
    for (size_t i = 0; i < clipNames.size(); ++i)
        clips += "&" + GdString(clipNames[i]) + ": SubResource(\"Clip_" +
                 std::to_string(i) + "\")" +
                 (i + 1 < clipNames.size() ? ",\n" : "\n");
    clips += "}\n";

    // --- the brain node's script: parameters and the data -----------------
    Json data = Json::Object();
    data.Set("brain", Json::String(desc.label));
    data.Set("brain_id", Json::String(brain.id));
    data.Set("tick_rate", Json::Number(brain.tickRate));
    data.Set("initial", Json::Int(fm.present && fm.initial != kNone ? int64_t(fm.initial) : -1));
    Json states = Json::Array();
    for (const FlatState &s : fm.states) {
        Json item = Json::Object();
        item.Set("name", Json::String(s.name));
        item.Set("label", Json::String(s.label));
        item.Set("id", Json::String(s.id));
        Json chain = Json::Array();
        for (uint32_t ds : s.chain)
            chain.Push(Json::String(stateLabel(ds)));
        item.Set("chain", chain);
        states.Push(item);
    }
    data.Set("states", states);
    Json transitions = Json::Array();
    for (const FlatTransition &ft : fm.transitions) {
        Json item = Json::Object();
        item.Set("label", Json::String(ft.label));
        item.Set("from", Json::Int(ft.from));
        item.Set("to", Json::Int(ft.to));
        item.Set("gate", Json::String(stateLabel(ft.gate)));
        item.Set("min_ticks", Json::Int(ft.minTicks));
        item.Set("blend_ticks", Json::Int(ft.blendTicks));
        item.Set("curve", Json::Int(int(ft.curve)));
        item.Set("interruptible", Json::Bool(ft.interruptible));
        item.Set("guard", Json::String(PrintExpr(ft.guard, brain, syntax)));
        transitions.Push(item);
    }
    data.Set("transitions", transitions);
    Json order = Json::Array();
    for (const auto &list : fm.checkOrder) {
        Json item = Json::Array();
        for (uint32_t i : list)
            item.Push(Json::Int(i));
        order.Push(item);
    }
    data.Set("check_order", order);
    Json params = Json::Array();
    for (const Param &p : brain.params) {
        Json item = Json::Object();
        item.Set("name", Json::String(p.name));
        item.Set("label", Json::String(p.label));
        item.Set("type", Json::String(TypeName(p.type)));
        item.Set("initial", ValueJson(p.initial));
        item.Set("feed", Json::String(ParamFeedName(p.feed)));
        params.Push(item);
    }
    data.Set("params", params);
    Json actions = Json::Array();
    for (const PAction &a : brain.actions) {
        if (a.param == kNone)
            continue;
        Json item = Json::Object();
        item.Set("name", Json::String(a.name));
        item.Set("label", Json::String(a.label));
        item.Set("param", Json::String(brain.params[a.param].name));
        item.Set("type", Json::String(TypeName(a.type)));
        item.Set("default", ValueJson(a.defaultValue));
        item.Set("has_range", Json::Bool(a.hasRange));
        item.Set("range_min", Json::Number(a.rangeMin));
        item.Set("range_max", Json::Number(a.rangeMax));
        actions.Push(item);
    }
    data.Set("actions", actions);
    const auto holders = [&](const Holders &h) {
        Json item = Json::Object();
        item.Set("always", Json::Bool(h.always));
        Json hold = Json::Array(), exit = Json::Array();
        for (uint32_t s : h.hold)
            hold.Push(Json::String(stateLabel(s)));
        for (uint32_t s : h.onExit)
            exit.Push(Json::String(stateLabel(s)));
        item.Set("hold", hold);
        item.Set("on_exit", exit);
        return item;
    };
    Json layers = Json::Array();
    for (const PLayer &l : brain.layers) {
        Json item = Json::Object();
        item.Set("name", Json::String(l.name));
        item.Set("label", Json::String(l.label));
        item.Set("parameter", Json::String("parameters/Layer_" + l.name + "/blend_amount"));
        item.Set("source", Json::String(l.sourceParam == kNone ? "" : brain.params[l.sourceParam].name));
        item.Set("value", Json::Number(l.value));
        item.Set("range_min", Json::Number(l.rangeMin));
        item.Set("range_max", Json::Number(l.rangeMax));
        item.Set("fade_ticks", Json::Int(l.fadeTicks));
        item.Set("holders", holders(l.holders));
        layers.Push(item);
    }
    data.Set("layers", layers);
    Json events = Json::Array();
    for (const PEvent &e : brain.events) {
        Json item = Json::Object();
        item.Set("name", Json::String(e.name));
        item.Set("label", Json::String(e.label));
        item.Set("trigger", Json::String(PrintExpr(e.trigger, brain, syntax)));
        item.Set("edge", Json::String(e.edge == brain::EventEdge::Rising
                                          ? "rising"
                                          : e.edge == brain::EventEdge::Falling
                                                ? "falling"
                                                : "level"));
        item.Set("window_ticks", Json::Int(e.windowTicks));
        item.Set("holders", holders(e.holders));
        events.Push(item);
    }
    data.Set("events", events);
    Json locomotion = Json::Array();
    bool capsule = false;
    for (const PLocomotion &m : brain.locomotion) {
        Json item = Json::Object();
        item.Set("name", Json::String(m.name));
        item.Set("label", Json::String(m.label));
        item.Set("mode", Json::String(m.mode == brain::LocomotionMode::Capsule ? "capsule" : "rootMotion"));
        item.Set("move", Json::String(m.moveParam == kNone ? "" : brain.params[m.moveParam].name));
        item.Set("max_speed", Json::Number(m.maxSpeed));
        item.Set("max_accel", Json::Number(m.maxAccel));
        item.Set("holders", holders(m.holders));
        locomotion.Push(item);
        capsule = capsule || m.mode == brain::LocomotionMode::Capsule;
    }
    data.Set("locomotion", locomotion);
    Json axisMap = Json::Object();
    Json axisList = Json::Array(), signList = Json::Array();
    for (int k = 0; k < 3; ++k) {
        axisList.Push(Json::Int(axes.axis[k]));
        signList.Push(Json::Int(axes.sign[k]));
    }
    axisMap.Set("axis", axisList);
    axisMap.Set("sign", signList);
    data.Set("axis_map", axisMap);

    std::string script = "extends \"usdbrain_glue.gd\"\n";
    script += "## Brain '" + GdComment(desc.label) + "' (" + GdComment(brain.id) +
              "), written by brainxlate. One property per blackboard slot; the\n"
              "## AnimationTree's advance expressions read them.\n\n";
    for (const Param &p : brain.params)
        script += GdDeclaration(p) + "\n";
    script += "\nconst DATA = " + data.Write(true) + "\n\n";
    script += "func _brain_data() -> Dictionary:\n    return DATA\n";

    // --- input actions and the contexts script ------------------------------
    std::string inputMap = "; usdBrain input actions of brain '" + GdComment(desc.label) +
                           "', written by brainxlate.\n; Merge the [input] "
                           "section into project.godot. One action per binding "
                           "(and per direction of a 2D control);\n; the "
                           "contexts script reads them.\n\n[input]\n\n";
    Json inputData = Json::Object();
    Json contextList = Json::Array();
    for (const PContext &c : brain.contexts) {
        Json item = Json::Object();
        item.Set("name", Json::String(c.name));
        item.Set("label", Json::String(c.label));
        item.Set("priority", Json::Int(c.priority));
        item.Set("consumes", Json::Bool(c.consumes));
        item.Set("active", Json::Bool(c.active));
        item.Set("active_when", Json::String(
            c.activeWhenParam == kNone ? "" : brain.params[c.activeWhenParam].name));
        contextList.Push(item);
    }
    inputData.Set("contexts", contextList);
    Json inputActions = Json::Array();
    std::vector<std::string> actionNames;
    for (const PAction &a : brain.actions) {
        Json item = Json::Object();
        item.Set("name", Json::String(a.name));
        item.Set("type", Json::String(TypeName(a.type)));
        // Bindings, higher context priority first (context-free ones last).
        std::vector<const PBinding *> sorted;
        for (const PBinding &b : a.bindings)
            sorted.push_back(&b);
        const auto prio = [&](const PBinding *b) {
            return b->context < brain.contexts.size()
                       ? int64_t(brain.contexts[b->context].priority)
                       : int64_t(-2147483648LL);
        };
        std::stable_sort(sorted.begin(), sorted.end(),
                         [&](const PBinding *x, const PBinding *y) {
                             return prio(x) > prio(y);
                         });
        Json bindings = Json::Array();
        for (const PBinding *b : sorted) {
            std::vector<GdEvent> gdEvents;
            const bool known = DeviceEvents(b->device, &gdEvents);
            const bool twoD = a.type == brain::ValueType::Float2;
            if (!known || (twoD != (gdEvents.size() == 4))) {
                report.dropped.push_back(
                    {ElementKind::InputBinding, a.channel,
                     a.label + ":" + b->name, a.id, "not translated",
                     known ? "device '" + b->device + "' does not fit a " +
                                 TypeName(a.type) + " channel"
                           : "device '" + b->device +
                                 "' is not in the Godot device table",
                     PortableRule::Input});
                continue;
            }
            Json names = Json::Array();
            static const char *const suffix[4] = {"_neg_x", "_pos_x", "_neg_y", "_pos_y"};
            for (size_t k = 0; k < gdEvents.size(); ++k) {
                const std::string action = Identifier(
                    "brain_" + a.name + "__" + b->name +
                    (gdEvents.size() == 4 ? suffix[k] : ""));
                actionNames.push_back(action);
                names.Push(Json::String(action));
                inputMap += action + "={\n\"deadzone\": " + GdFloat(b->deadzone) +
                            ",\n\"events\": [" + EventText(gdEvents[k]) + "\n]\n}\n";
            }
            for (const std::string &m : b->modifiers)
                if (m == "scale")
                    report.lossy.push_back(
                        {ElementKind::InputBinding, a.channel,
                         a.label + ":" + b->name, a.id, "modifier scale",
                         "the schema has no scale factor; not applied",
                         PortableRule::Input});
            Json bj = Json::Object();
            bj.Set("binding", Json::String(b->name));
            bj.Set("device", Json::String(b->device));
            bj.Set("actions", names);
            bj.Set("trigger", Json::String(b->trigger));
            bj.Set("hold_time", Json::Number(b->holdTime));
            bj.Set("tap_time", Json::Number(b->tapTime));
            bj.Set("context", Json::Int(b->context < brain.contexts.size() ? int64_t(b->context) : -1));
            bj.Set("priority", Json::Int(prio(b) == int64_t(-2147483648LL) ? -1000000 : prio(b)));
            Json mods = Json::Array();
            for (const std::string &m : b->modifiers)
                mods.Push(Json::String(m));
            bj.Set("modifiers", mods);
            bindings.Push(bj);
        }
        item.Set("bindings", bindings);
        inputActions.Push(item);
    }
    inputData.Set("actions", inputActions);
    std::string input = "extends \"usdbrain_input.gd\"\n";
    input += "## Input contexts of brain '" + GdComment(desc.label) + "', written by brainxlate.\n\n";
    input += "const DATA = " + inputData.Write(true) + "\n\n";
    input += "func _input_data() -> Dictionary:\n    return DATA\n";
    if (!brain.contexts.empty())
        report.lossy.push_back(
            {ElementKind::InputContext, 0, brain.contexts[0].label,
             brain.contexts[0].id, "contexts as a script",
             "Godot has no mapping contexts: they are the generated script " +
                 inputScript,
             PortableRule::Input});

    // --- the scene -------------------------------------------------------------
    std::string scene = "[gd_scene format=3]\n\n";
    scene += "[ext_resource type=\"Script\" path=\"" + base + "_brain.gd\" id=\"1_brain\"]\n";
    scene += "[ext_resource type=\"Script\" path=\"" + base + "_input.gd\" id=\"2_input\"]\n";
    scene += "[ext_resource type=\"AnimationNodeBlendTree\" path=\"" + base + "_tree.tres\" id=\"3_tree\"]\n";
    scene += "[ext_resource type=\"AnimationLibrary\" path=\"" + base + "_clips.tres\" id=\"4_clips\"]\n";
    if (capsule)
        scene += "[ext_resource type=\"Script\" path=\"usdbrain_movement.gd\" id=\"5_move\"]\n";
    scene += "\n[node name=" + GdString(Identifier(base)) + " type=\"" +
             (capsule ? "CharacterBody3D" : "Node3D") + "\"]\n";
    if (capsule)
        scene += "script = ExtResource(\"5_move\")\n";
    scene += "\n[node name=\"AnimationTree\" type=\"AnimationTree\" parent=\".\"]\n";
    scene += "callback_mode_process = 2\n";
    scene += "libraries/brain = ExtResource(\"4_clips\")\n";
    scene += "tree_root = ExtResource(\"3_tree\")\n";
    scene += "advance_expression_base_node = NodePath(\"../Brain\")\n";
    for (const PLayer &l : brain.layers)
        scene += "parameters/Layer_" + l.name + "/blend_amount = 0.0\n";
    scene += "\n[node name=\"Brain\" type=\"Node\" parent=\".\"]\n";
    scene += "script = ExtResource(\"1_brain\")\n";
    scene += "\n[node name=\"Input\" type=\"Node\" parent=\".\"]\n";
    scene += "script = ExtResource(\"2_input\")\n";

    // --- report: what Godot adds or changes ------------------------------------
    report.lossy.push_back(
        {ElementKind::Slot, 0, "(every slot)", "", "AnimationTree parameters",
         "slots are properties of the brain node that the AnimationTree's "
         "advance expressions read (advance_expression_base_node), not "
         "AnimationTree parameters, which expressions cannot read",
         PortableRule::Blackboard});
    if (!brain.events.empty())
        report.notes.push_back(
            "events are the brain node's brain_event signal (name, phase), "
            "emitted on the brain's own ticks; no method call track is "
            "written, because a track fires on animation time, not on the "
            "event's trigger");
    if (!brain.layers.empty())
        report.notes.push_back(
            "layer weights are computed by the brain node (the brain's fade "
            "and cross-fade rules) and written to the Blend2 amounts");
    report.notes.push_back(
        "drive the scene at the brain's fixed step: "
        "Engine.physics_ticks_per_second = " +
        FormatNumber(brain.tickRate) + ", or call brain_tick() yourself");
    for (const PRigTarget &t : brain.rigTargets)
        report.notes.push_back("RigBinding '" + t.label + "' maps to " +
                               t.engineObject + ": add it to the Skeleton3D "
                               "and read parameter '" +
                               (t.sourceParam == kNone
                                    ? std::string("-")
                                    : brain.params[t.sourceParam].name) +
                               "' from the brain node");

    // --- assets and manifest ---------------------------------------------------
    const auto add = [&](const std::string &path, std::string bytes,
                         const char *role) {
        Asset asset;
        asset.path = path;
        asset.bytes = std::move(bytes);
        asset.role = role;
        result->assets.push_back(std::move(asset));
    };
    add(treePath, tree, "AnimationTree root (state machine and layers)");
    add(clipsPath, clips, "AnimationLibrary (placeholder clips)");
    add(scenePath, scene, "character scene");
    add(brainScript, script, "brain node script");
    add(inputScript, input, "input contexts script");
    add(inputMapPath, inputMap, "InputMap actions (project settings fragment)");
    add(dir + "usdbrain_glue.gd", EmbeddedTemplate("godot/usdbrain_glue.gd"), "glue");
    add(dir + "usdbrain_input.gd", EmbeddedTemplate("godot/usdbrain_input.gd"), "glue");
    add(dir + "usdbrain_movement.gd", EmbeddedTemplate("godot/usdbrain_movement.gd"), "glue");

    std::vector<ManifestEntry> entries;
    ModelManifestEntries(brain, treePath, &entries);
    for (ManifestEntry &e : entries) {
        if (e.kind == "IntentChannel")
            e.asset = inputMapPath;
        else if (e.kind == "InputContext")
            e.asset = inputScript;
        else if (e.kind == "BlackboardSlot" || e.kind == "Event" ||
                 e.kind == "Locomotion" || e.kind == "RigBinding")
            e.asset = brainScript;
    }
    return FinishTranslate(context, kEngine, std::move(entries), result);
}

} // namespace

std::unique_ptr<BrainTranslator>
MakeGodotTranslator()
{
    return std::make_unique<GodotTranslator>();
}

} // namespace brainXlate
