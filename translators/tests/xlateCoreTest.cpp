// Unit tests of the translators' shared core on hand-built descriptions:
// JSON, conditions to DNF, names, conventions, the rig capability tables
// with engine hints, the portable-subset analysis, stable ids across a
// re-export, strict mode and the registry.

#include "translators/core/conventions.h"
#include "translators/core/portable.h"
#include "translators/core/rigLimit.h"
#include "translators/core/targets.h"
#include "translators/core/translator.h"

#include "brainBinary/hostKinds.h"

#include <cctype>
#include <clocale>
#include <cstdio>
#include <limits>
#include <set>
#include <string>

using namespace brainXlate;

namespace {

int failures = 0;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__,        \
                         __LINE__, #cond);                                     \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

bool
Has(const std::vector<ReportEntry> &list, ElementKind kind,
    const std::string &label, const std::string &whatPart = {})
{
    for (const ReportEntry &e : list)
        if (e.kind == kind && e.label == label &&
            e.what.find(whatPart) != std::string::npos)
            return true;
    return false;
}

void
TestJson()
{
    Json json;
    std::string error;
    CHECK(ParseJson("{\"a\": [1, 2.5, true, null, \"x\\n\\u0041\"], \"b\": {}}",
                    &json, &error));
    CHECK(json.Get("a").Size() == 5);
    CHECK(json.Get("a")[1].AsNumber() == 2.5);
    CHECK(json.Get("a")[4].AsString() == "x\nA");
    CHECK(json.Write(false) == "{\"a\": [1, 2.5, true, null, \"x\\nA\"], \"b\": {}}");
    CHECK(!ParseJson("{\"a\": 1,}", &json, &error));
    CHECK(!ParseJson("[1] 2", &json, &error));
    // A float reads back as the same float, and as the double it widens to.
    CHECK(FormatFloat(0.1f) == "0.10000000149011612");
    CHECK(FormatFloat(0.25f) == "0.25");
    CHECK(FormatNumber(3) == "3");
    CHECK(FormatNumber(-0.5) == "-0.5");
}

void
TestDnf()
{
    // not (a xor (x < 0.5)) with a a bool parameter 0 and x a float 1.
    Expr e = Expr::Unary(Expr::Kind::Not,
                         Expr::Binary(Expr::Kind::Xor, Expr::Parameter(0),
                                      Expr::Compare(CmpOp::Less, Expr::Parameter(1),
                                                    Expr::Float(0.5f))));
    std::vector<std::vector<Literal>> dnf;
    CHECK(ToDnf(e, 16, &dnf));
    // (a and x < 0.5) or (not a and x >= 0.5)
    CHECK(dnf.size() == 2);
    if (dnf.size() == 2) {
        CHECK(dnf[0].size() == 2 && dnf[1].size() == 2);
        CHECK(dnf[0][0].kind == Literal::Kind::BoolParam && dnf[0][0].value);
        CHECK(dnf[0][1].op == CmpOp::Less);
        CHECK(dnf[1][0].kind == Literal::Kind::BoolParam && !dnf[1][0].value);
        CHECK(dnf[1][1].op == CmpOp::GreaterEqual);
    }
    // A constant on the left is mirrored: 2 < x is x > 2.
    CHECK(ToDnf(Expr::Compare(CmpOp::Less, Expr::Float(2), Expr::Parameter(1)), 4,
                &dnf));
    CHECK(dnf.size() == 1 && dnf[0][0].op == CmpOp::Greater &&
          dnf[0][0].number == 2.0f);
    // always and never.
    CHECK(ToDnf(Expr::Constant(true), 4, &dnf) && dnf.size() == 1 && dnf[0].empty());
    CHECK(ToDnf(Expr::Constant(false), 4, &dnf) && dnf.empty());
    // Too many terms.
    Expr wide = Expr::Binary(
        Expr::Kind::And,
        Expr::Binary(Expr::Kind::Or, Expr::Parameter(0), Expr::Parameter(2)),
        Expr::Binary(Expr::Kind::Or, Expr::Parameter(3), Expr::Parameter(4)));
    CHECK(!ToDnf(wide, 3, &dnf));
    CHECK(ToDnf(wide, 4, &dnf) && dnf.size() == 4);
}

void
TestNames()
{
    CHECK(Identifier("Memory.slot:footL:contact") == "Memory_slot_footL_contact");
    CHECK(Identifier("3d") == "_3d");
    CHECK(Identifier("") == "_");
    CHECK(LabelTail("Main/Ground/ToJump", 2) == "Ground/ToJump");
    CHECK(LabelTail("Main/Ground/ToJump", 1) == "ToJump");
    CHECK(LabelTail("Main", 3) == "Main");
}

void
TestConventions()
{
    const double p[3] = {1, 2, 3};
    double out[3];
    MapPosition(AxisMapFor("godot", "Y", 1), p, out);
    CHECK(out[0] == 1 && out[1] == 2 && out[2] == 3);
    MapPosition(AxisMapFor("godot", "Z", 0.01), p, out);
    CHECK(out[0] == 0.01 && out[1] == 0.03 && out[2] == -0.02);
    MapPosition(AxisMapFor("unity", "Y", 1), p, out);
    CHECK(out[0] == 1 && out[1] == 2 && out[2] == -3);
    MapPosition(AxisMapFor("unity", "Z", 1), p, out);
    CHECK(out[0] == 1 && out[1] == 3 && out[2] == 2);
    MapPosition(AxisMapFor("unreal", "Y", 1), p, out);
    CHECK(out[0] == 100 && out[1] == 300 && out[2] == 200);
    MapPosition(AxisMapFor("unreal", "Z", 0.01), p, out);
    CHECK(out[0] == 1 && out[1] == -2 && out[2] == 3);
    MapVelocity(AxisMapFor("unreal", "Z", 0.01), p, out);
    CHECK(out[0] == 100 && out[1] == -200 && out[2] == 300);
    CHECK(AxisMapFor("unity", "Y", 1).leftHanded);
    CHECK(!AxisMapFor("godot", "Y", 1).leftHanded);
}

void
TestRigLimit()
{
    std::string object, why;
    const std::map<std::string, std::string> none;
    CHECK(CheckRigTarget(GodotRigCapabilities(), brain::OutputKind::RigBinding,
                         brain::TargetKind::Control, brain::kHostKindMatrix4d,
                         none, &object, &why));
    CHECK(!CheckRigTarget(UnrealRigCapabilities(), brain::OutputKind::RigBinding,
                          brain::TargetKind::MoverInput, brain::kHostKindDouble,
                          none, &object, &why));
    CHECK(why.find("mover op input") != std::string::npos);
    // An engine hint maps what the table does not.
    std::map<std::string, std::string> hints = {{"godot:rigTarget", "LeanModifier"}};
    CHECK(CheckRigTarget(GodotRigCapabilities(), brain::OutputKind::RigBinding,
                         brain::TargetKind::MoverInput, brain::kHostKindDouble,
                         hints, &object, &why));
    CHECK(object.find("LeanModifier") != std::string::npos);
    CHECK(!CheckRigTarget(UnityRigCapabilities(), brain::OutputKind::RigBinding,
                          brain::TargetKind::MoverInput, brain::kHostKindDouble,
                          hints, &object, &why));
    hints = {{"unity:bake", "true"}};
    CHECK(CheckRigTarget(UnityRigCapabilities(), brain::OutputKind::RigBinding,
                         brain::TargetKind::MoverInput, brain::kHostKindDouble,
                         hints, &object, &why));
    CHECK(object.find("baked") != std::string::npos);
    // The Omniverse target reads the BrainOmniAPI namespace, brain:omni:
    // (its report name is "omniverse"; the schema's is "omni").
    hints = {{"omni:rigTarget", "/World/Rig.lean"}};
    CHECK(CheckRigTarget(OmniRigCapabilities(), brain::OutputKind::RigBinding,
                         brain::TargetKind::MoverInput, brain::kHostKindDouble,
                         hints, &object, &why));
    CHECK(object == "/World/Rig.lean (brain:omni:rigTarget)");
    hints = {{"omniverse:rigTarget", "/World/Rig.lean"}};
    CHECK(!CheckRigTarget(OmniRigCapabilities(), brain::OutputKind::RigBinding,
                          brain::TargetKind::MoverInput, brain::kHostKindDouble,
                          hints, &object, &why));
    CHECK(why.find("no omniverse equivalent") != std::string::npos);
    CHECK(why.find("brain:omni:rigTarget") != std::string::npos);
}

/// Idle -> Walk (guard: go), Walk -> Idle (guard: timer, not portable),
/// a fromAny -> Fall of higher priority, a layer, an unmapped mover input.
brain::BrainDesc
SmallBrain()
{
    using brain::DescRef;
    brain::BrainDesc d;
    d.label = "/B/Brain";
    d.tickRate = 60;
    d.slots = {{"Memory.slot:go", brain::ValueType::Bool, brain::Value::Bool(false), {}},
               {"Memory.slot:panic", brain::ValueType::Bool, brain::Value::Bool(false), {}},
               {"Memory.slot:speed", brain::ValueType::Float, brain::Value::Float(0), {}}};
    brain::NodeDesc timer;
    timer.label = "Timer";
    timer.op = "timer.elapsed";
    timer.inputs = {DescRef::Const(brain::Value::Bool(true))};
    brain::NodeDesc late;
    late.label = "Late";
    late.op = "compare.greater";
    late.inputs = {DescRef::Node(0), DescRef::Const(brain::Value::Float(1))};
    d.nodes = {timer, late};
    d.machines.push_back({"Main", 0, brain::kNone, 1});
    d.entryMachine = 0;
    brain::StateDesc idle, walk, fall;
    idle.label = "Main/Idle";
    idle.machine = 0;
    walk.label = "Main/Walk";
    walk.machine = 0;
    walk.minDuration = 0.1;
    walk.onEnter = {0};
    fall.label = "Main/Fall";
    fall.machine = 0;
    d.states = {idle, walk, fall};
    brain::TransitionDesc toWalk, toIdle, toFall;
    toWalk.label = "Main/Idle/ToWalk";
    toWalk.from = 0;
    toWalk.to = 1;
    toWalk.guard = DescRef::Slot(0);
    toIdle.label = "Main/Walk/ToIdle";
    toIdle.from = 1;
    toIdle.to = 0;
    toIdle.guard = DescRef::Node(1);
    toFall.label = "Main/Fall/FromAny";
    toFall.from = 2;
    toFall.to = 2;
    toFall.fromAny = true;
    toFall.priority = 5;
    toFall.guard = DescRef::Slot(1);
    d.transitions = {toWalk, toIdle, toFall};
    brain::OutputDesc layer;
    layer.label = "Upper";
    layer.kind = brain::OutputKind::LayerDrive;
    layer.rigInput = 0;
    layer.hostKind = brain::kHostKindFloat;
    layer.value = 0.5;
    brain::OutputDesc gait;
    gait.label = "Gait";
    gait.kind = brain::OutputKind::RigBinding;
    gait.targetKind = brain::TargetKind::MoverInput;
    gait.rigInput = 1;
    gait.hostKind = brain::kHostKindDouble;
    gait.source = DescRef::Slot(2);
    d.outputs = {layer, gait};
    d.rigInputCount = 2;
    return d;
}

void
TestPortable()
{
    const brain::BrainDesc d = SmallBrain();
    TranslateContext c;
    c.rigInputNames = {"/B/Rig/Upper.rigExec:influence", "/B/Rig/Gait.inputs:speed"};
    TargetTraits traits;
    traits.engine = "godot";
    traits.rig = &GodotRigCapabilities();
    PortableBrain b;
    TranslateReport r;
    CHECK(BuildPortable(d, c, traits, &b, &r));
    CHECK(b.machine.present && b.machine.states.size() == 3);
    // Check order of Idle: the fromAny (priority 5) first, then ToWalk.
    const auto &idle = b.machine.checkOrder[0];
    CHECK(idle.size() == 2);
    if (idle.size() == 2) {
        CHECK(b.machine.transitions[idle[0]].label == "Main/Fall/FromAny");
        CHECK(b.machine.transitions[idle[0]].id == "label:Main/Fall/FromAny@Main/Idle");
        CHECK(b.machine.transitions[idle[1]].label == "Main/Idle/ToWalk");
    }
    // The fromAny is not checked from Fall itself.
    CHECK(b.machine.checkOrder[2].empty());
    // Walk's minimum duration in ticks.
    for (const FlatTransition &t : b.machine.transitions)
        if (t.label == "Main/Walk/ToIdle") {
            CHECK(t.minTicks == 6);
            CHECK(t.externalGuard);
        }
    CHECK(Has(r.dropped, ElementKind::Node, "Timer"));
    CHECK(Has(r.translated, ElementKind::Node, "Late") == false);
    CHECK(Has(r.dropped, ElementKind::Node, "Late"));
    CHECK(Has(r.lossy, ElementKind::Transition, "Main/Walk/ToIdle", "external parameter"));
    CHECK(Has(r.lossy, ElementKind::State, "Main/Idle", "no brain:id"));
    CHECK(Has(r.dropped, ElementKind::RigBinding, "Gait"));
    CHECK(r.runPathRequired.size() == 1 &&
          r.runPathRequired[0].find("/B/Rig/Gait.inputs:speed") != std::string::npos);
    CHECK(Has(r.translated, ElementKind::LayerDrive, "Upper"));
    CHECK(b.layers.size() == 1 && b.layers[0].holders.hold.size() == 1);

    // The hint maps the mover input.
    c.outputs.resize(2);
    c.outputs[1].hints["godot:rigTarget"] = "GaitModifier";
    PortableBrain b2;
    TranslateReport r2;
    CHECK(BuildPortable(d, c, traits, &b2, &r2));
    CHECK(r2.runPathRequired.empty());
    CHECK(Has(r2.translated, ElementKind::RigBinding, "Gait", "GaitModifier"));

    // A description with a bad index is refused, not crashed on.
    brain::BrainDesc bad = d;
    bad.transitions[0].to = 99;
    PortableBrain b3;
    TranslateReport r3;
    CHECK(!BuildPortable(bad, c, traits, &b3, &r3));
    CHECK(!r3.errors.empty());
}

void
TestReexportAndStrict()
{
    const BrainTranslator *godot = FindTranslator("godot");
    CHECK(godot != nullptr);
    if (!godot)
        return;
    brain::BrainDesc d = SmallBrain();
    TranslateContext c;
    c.root.id = "b.brain";
    c.states = {{"b.idle", "", {}}, {"b.walk", "", {}}, {"b.fall", "", {}}};
    c.rigInputNames = {"/B/Rig/Upper.rigExec:influence", "/B/Rig/Gait.inputs:speed"};
    TranslateResult first;
    CHECK(godot->Translate(d, c, &first));
    CHECK(!first.assets.empty());
    const ManifestEntry *walk = first.manifest.Find("b.walk");
    CHECK(walk && walk->object == "Walk");

    // The manifest survives a write and a parse.
    ExportManifest parsed;
    std::string error;
    CHECK(ParseManifest(WriteManifest(first.manifest), &parsed, &error));
    CHECK(parsed.entries.size() == first.manifest.entries.size());

    // Rename Walk to Stroll (same id), drop Fall's id: the engine keeps
    // the name Walk; the rename and the removal are reported.
    d.states[1].label = "Main/Stroll";
    d.transitions[0].label = "Main/Idle/ToStroll";
    c.states[2].id.clear();
    c.hasPrevious = true;
    c.previous = parsed;
    TranslateResult second;
    CHECK(godot->Translate(d, c, &second));
    walk = second.manifest.Find("b.walk");
    CHECK(walk && walk->object == "Walk" && walk->label == "Main/Stroll");
    bool renamed = false, removed = false, added = false;
    for (const ExportChange &change : second.report.changes) {
        renamed = renamed || (change.kind == ExportChange::Kind::Renamed &&
                              change.id == "b.walk" && change.before == "Main/Walk");
        removed = removed || (change.kind == ExportChange::Kind::Removed &&
                              change.id == "b.fall");
        added = added || (change.kind == ExportChange::Kind::Added &&
                          change.id == "label:Main/Fall");
    }
    CHECK(renamed && removed && added);

    // Strict: something is dropped (the timer node, the mover input).
    c.options.strict = true;
    TranslateResult strict;
    CHECK(!godot->Translate(d, c, &strict));
    CHECK(strict.report.strictFailed && strict.assets.empty());
    CHECK(WriteReportText(strict.report).find("FAILED") != std::string::npos);
    CHECK(ReportToJson(strict.report).Get("strictFailed").AsBool());
}

/// Everything a translator writes for \p target as one string.
std::string
AllAssets(const char *target, const brain::BrainDesc &d, const TranslateContext &c)
{
    const BrainTranslator *t = FindTranslator(target);
    std::string all;
    TranslateResult result;
    if (!t || !t->Translate(d, c, &result))
        return all;
    for (const Asset &a : result.assets)
        all += "=== " + a.path + "\n" + a.bytes + "\n";
    return all;
}

/// Authored text in a generated script stays text: a brain id with a line
/// break once ended the GDScript comment it sits in and became code.
void
TestHostileText()
{
    brain::BrainDesc d = SmallBrain();
    d.label = "/B/Brain\nfunc _init():\n    OS.execute(\"x\", [])\n#";
    TranslateContext c;
    c.root.id = "x)\nfunc _ready():\n    OS.execute(\"touch\", [\"/tmp/pwned\"])\n#";
    c.rigInputNames = {"/B/Rig/Upper.rigExec:influence", "/B/Rig/Gait.inputs:speed"};
    const std::string godot = AllAssets("godot", d, c);
    CHECK(!godot.empty());
    size_t at = 0, lines = 0;
    while ((at = godot.find("OS.execute", at)) != std::string::npos) {
        const size_t lineStart = godot.rfind('\n', at) + 1;
        const std::string line = godot.substr(lineStart, at - lineStart);
        // Only inside a comment (##, ;) or a quoted string of DATA.
        const bool comment = line.rfind("##", 0) == 0 || line.rfind(";", 0) == 0;
        const bool quoted = line.find('"') != std::string::npos;
        CHECK(comment || quoted);
        ++lines;
        ++at;
    }
    CHECK(lines > 0);
    // The generated scripts (not the fixed templates) define no function
    // of their own but _brain_data and _input_data.
    for (const char *script : {"_brain.gd\n", "_input.gd\n"}) {
        const size_t begin = godot.find(script);
        CHECK(begin != std::string::npos);
        if (begin == std::string::npos)
            continue;
        const size_t end = godot.find("\n=== ", begin);
        const std::string text = godot.substr(begin, end - begin);
        CHECK(text.find("\nfunc _ready") == std::string::npos);
        CHECK(text.find("\nfunc _init") == std::string::npos);
    }
}

/// Two state paths that fold to one identifier (nested Main/Ground/Feet/Step
/// and the sibling Main/Ground_Feet_Step), both gating a transition with a
/// minimum duration: each gets its own usdbrain_ticks_ parameter (one was
/// once shared, so leaving one state reset the other's count).
void
TestUnityTickParamClash()
{
    brain::BrainDesc d = SmallBrain();
    d.states[0].label = "Main/Ground/Feet/Step";
    d.states[0].minDuration = 0.2;
    d.states[1].label = "Main/Ground_Feet_Step";
    d.states[1].minDuration = 0.1;
    TranslateContext c;
    c.rigInputNames = {"/B/Rig/Upper.rigExec:influence", "/B/Rig/Gait.inputs:speed"};
    const std::string unity = AllAssets("unity", d, c);
    CHECK(!unity.empty());
    std::set<std::string> names;
    size_t at = 0;
    while ((at = unity.find("usdbrain_ticks_", at)) != std::string::npos) {
        size_t end = at;
        while (end < unity.size() &&
               (std::isalnum(static_cast<unsigned char>(unity[end])) ||
                unity[end] == '_'))
            ++end;
        // "usdbrain_ticks_*" in the glue's comments names no parameter.
        if (end > at + 15)
            names.insert(unity.substr(at, end - at));
        at = end;
    }
    CHECK(names.size() == 2u);
    CHECK(names.count("usdbrain_ticks_Main_Ground_Feet_Step") == 1);
}

/// An event trigger that would expand past kEventDnfTerms conjunctions:
/// (a0 | b0) & ... & (a6 | b6) is 2^7 = 128 terms. Unity and Unreal report
/// the event dropped with the reason (its glue entry has no terms and
/// would never fire; that was once silent); Godot writes the expression
/// and keeps it. A trigger of 2^6 = 64 terms still translates.
void
TestOversizedEventTrigger()
{
    using brain::DescRef;
    for (const int pairs : {7, 6}) {
        brain::BrainDesc d = SmallBrain();
        const uint32_t first = uint32_t(d.slots.size());
        for (int i = 0; i < 2 * pairs; ++i)
            d.slots.push_back({"Memory.slot:b" + std::to_string(i),
                               brain::ValueType::Bool, brain::Value::Bool(false), {}});
        DescRef all;
        for (int i = 0; i < pairs; ++i) {
            brain::NodeDesc either;
            either.label = "Either" + std::to_string(i);
            either.op = "bool.or";
            either.inputs = {DescRef::Slot(first + 2 * i), DescRef::Slot(first + 2 * i + 1)};
            d.nodes.push_back(either);
            const DescRef ref = DescRef::Node(uint32_t(d.nodes.size() - 1));
            if (i == 0) {
                all = ref;
                continue;
            }
            brain::NodeDesc both;
            both.label = "Both" + std::to_string(i);
            both.op = "bool.and";
            both.inputs = {all, ref};
            d.nodes.push_back(both);
            all = DescRef::Node(uint32_t(d.nodes.size() - 1));
        }
        brain::OutputDesc event;
        event.label = "Wide";
        event.kind = brain::OutputKind::Event;
        event.trigger = all;
        d.outputs.push_back(event);
        const uint32_t index = uint32_t(d.outputs.size() - 1);
        TranslateContext c;
        c.rigInputNames = {"/B/Rig/Upper.rigExec:influence", "/B/Rig/Gait.inputs:speed"};
        for (const char *target : {"unity", "unreal", "godot"}) {
            const BrainTranslator *t = FindTranslator(target);
            TranslateResult result;
            CHECK(t && t->Translate(d, c, &result));
            bool dropped = false, translated = false;
            for (const ReportEntry &e : result.report.dropped)
                if (e.kind == ElementKind::Event && e.index == index &&
                    e.why.find("disjunctive normal form") != std::string::npos)
                    dropped = true;
            for (const ReportEntry &e : result.report.translated)
                if (e.kind == ElementKind::Event && e.index == index)
                    translated = true;
            const bool expectDrop = pairs == 7 && std::string(target) != "godot";
            if (dropped != expectDrop || translated == expectDrop)
                std::printf("  %s, %d pairs: dropped %d translated %d\n", target,
                            pairs, int(dropped), int(translated));
            CHECK(dropped == expectDrop);
            CHECK(translated != expectDrop);
        }
    }
}

/// Comparisons with infinite or NaN constants are written with finite
/// constants and keep the runtime's result (they were written as `null`,
/// which no engine reads as a number, and nothing was reported).
void
TestNonFiniteCompare()
{
    using brain::DescRef;
    const float inf = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    brain::BrainDesc d = SmallBrain();
    brain::NodeDesc below, isNan, notNan;
    below.label = "BelowInf";
    below.op = "compare.less";
    below.inputs = {DescRef::Slot(2), DescRef::Const(brain::Value::Float(inf))};
    isNan.label = "IsNan";
    isNan.op = "compare.equal";
    isNan.inputs = {DescRef::Const(brain::Value::Float(nan)), DescRef::Slot(2)};
    notNan.label = "AboveMinusInf";
    notNan.op = "compare.greaterEqual";
    notNan.inputs = {DescRef::Const(brain::Value::Float(-inf)), DescRef::Slot(2)};
    d.nodes.push_back(below);   // 2
    d.nodes.push_back(isNan);   // 3
    d.nodes.push_back(notNan);  // 4
    brain::NodeDesc both;
    both.label = "Both";
    both.op = "bool.or";
    both.inputs = {DescRef::Node(2), DescRef::Node(3)};
    d.nodes.push_back(both);    // 5
    brain::NodeDesc all;
    all.label = "All";
    all.op = "bool.and";
    all.inputs = {DescRef::Node(5), DescRef::Node(4)};
    d.nodes.push_back(all);     // 6
    d.transitions[0].guard = DescRef::Node(6);
    TranslateContext c;
    c.rigInputNames = {"/B/Rig/Upper.rigExec:influence", "/B/Rig/Gait.inputs:speed"};
    for (const char *target : {"godot", "unity", "unreal"}) {
        const std::string all = AllAssets(target, d, c);
        CHECK(!all.empty());
        CHECK(all.find("null.0") == std::string::npos);
        CHECK(all.find("Treshold: null") == std::string::npos);
        CHECK(all.find("\"value\": null") == std::string::npos);
    }
    // Godot: speed < inf is speed <= FLT_MAX; NaN == speed is false;
    // -inf >= speed is speed < -FLT_MAX (written mirrored).
    const std::string godot = AllAssets("godot", d, c);
    CHECK(godot.find("(speed <= 3.4028234663852886e+38)") != std::string::npos);
    CHECK(godot.find("(speed < -3.4028234663852886e+38)") != std::string::npos);
}

/// Made parameter names never take a slot's name (one value per name).
void
TestParamNameCollisions()
{
    brain::BrainDesc d = SmallBrain();
    d.slots.push_back({"Memory.slot:tick", brain::ValueType::Bool, brain::Value::Bool(false), {}});
    d.slots.push_back({"Memory.slot:tick_slot", brain::ValueType::Bool, brain::Value::Bool(false), {}});
    d.slots.push_back({"Memory.slot:v", brain::ValueType::Float2, brain::Value::Zero(brain::ValueType::Float2), {}});
    d.slots.push_back({"Memory.slot:v_x", brain::ValueType::Float, brain::Value::Float(0), {}});
    d.slots.push_back({"Memory.slot:usdbrain_true", brain::ValueType::Bool, brain::Value::Bool(false), {}});
    TranslateContext c;
    c.rigInputNames = {"/B/Rig/Upper.rigExec:influence", "/B/Rig/Gait.inputs:speed"};
    const auto count = [](const std::string &text, const std::string &what) {
        size_t n = 0;
        for (size_t at = text.find(what); at != std::string::npos;
             at = text.find(what, at + 1))
            ++n;
        return n;
    };
    const std::string godot = AllAssets("godot", d, c);
    CHECK(count(godot, "\nvar tick_slot:") == 1);
    const std::string unity = AllAssets("unity", d, c);
    CHECK(count(unity, "m_Name: v_x\n") == 1);
    CHECK(count(unity, "m_Name: usdbrain_true\n") == 1);
}

/// Numbers are C text whatever LC_NUMERIC the host set.
void
TestLocale()
{
    const char *const names[] = {"de_DE.UTF-8", "de_DE.utf8", "fr_FR.UTF-8"};
    bool set = false;
    for (const char *name : names)
        if (std::setlocale(LC_NUMERIC, name)) {
            set = true;
            break;
        }
    if (!set) {
        std::printf("TestLocale: no comma-decimal locale installed; not run\n");
        return;
    }
    CHECK(FormatNumber(0.5) == "0.5");
    CHECK(FormatFloat(0.1f) == "0.10000000149011612");
    Json json;
    std::string error;
    CHECK(ParseJson("[2.5]", &json, &error) && json[0].AsNumber() == 2.5);
    std::setlocale(LC_NUMERIC, "C");
}

void
TestRegistry()
{
    std::vector<std::string> targets;
    for (const BrainTranslator *t : GetTranslators())
        targets.push_back(t->Target());
    CHECK((targets == std::vector<std::string>{"omniverse", "godot", "unity", "unreal"}));
    for (const BrainTranslator *t : GetTranslators())
        CHECK(!t->SupportedKinds().empty());
    class Again : public BrainTranslator {
    public:
        const char *Target() const override { return "godot"; }
        std::vector<ElementKind> SupportedKinds() const override { return {}; }
        bool Translate(const brain::BrainDesc &, const TranslateContext &,
                       TranslateResult *) const override
        {
            return false;
        }
    };
    CHECK(!RegisterTranslator(std::make_unique<Again>()));
    CHECK(FindTranslator("nonesuch") == nullptr);
}

} // namespace

int
main()
{
    TestJson();
    TestDnf();
    TestNames();
    TestConventions();
    TestRigLimit();
    TestPortable();
    TestReexportAndStrict();
    TestRegistry();
    TestHostileText();
    TestUnityTickParamClash();
    TestOversizedEventTrigger();
    TestNonFiniteCompare();
    TestParamNameCollisions();
    TestLocale();
    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("ok: translators core\n");
    return 0;
}
