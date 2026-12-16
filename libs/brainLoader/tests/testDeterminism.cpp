// Determinism of the walk, and what "authored order" is.
//
// The same stage loaded and compiled twice gives the same bytes. The
// order prims are numbered in is the composed child order, and that order
// decides exactly what the spec says it decides: ties. Transitions of
// equal priority are checked in child order; nodes with no dependency
// between them run in child order. A priority, or a dependency, beats
// child order. A stronger layer's `reorder nameChildren` is part of the
// composed order, so it counts.
#include "testSupport.h"

#include "brainBinary/binary.h"
#include "brainLoader/descText.h"
#include "brainLoader/rigResolver.h"

#include <memory>

PXR_NAMESPACE_USING_DIRECTIVE
using namespace brain;
using namespace brainLoader;

namespace {

/// Loads and compiles every brain of the stage at \p path from scratch
/// and returns the files, in tick order, with the description texts.
bool
Build(const std::string &stagePath, const std::string &tablePath,
      std::vector<std::vector<uint8_t>> *files, std::string *descText)
{
    std::string error;
    const std::unique_ptr<TableResolver> resolver =
        TableResolver::Open(tablePath, &error);
    const UsdStageRefPtr stage = UsdStage::Open(stagePath);
    if (!resolver || !stage)
        return false;
    LoadedBrains loaded;
    std::vector<LoadDiagnostic> diags;
    if (!LoadBrains(stage, SdfPath::AbsoluteRootPath(),
                    [&](const SdfPath &, const SdfPath &) -> RigResolver * {
                        return resolver.get();
                    },
                    &loaded, &diags))
        return false;
    for (const LoadedBrain &brain : loaded.brains) {
        Program program;
        if (!CompileBrain(brain.desc, brain.paths, &program, &diags))
            return false;
        std::vector<uint8_t> bytes;
        if (!WriteProgram(program, &bytes, &error))
            return false;
        files->push_back(std::move(bytes));
        *descText += DescToText(brain.desc);
    }
    return true;
}

const char kHead[] = R"(#usda 1.0
def BrainRoot "B"
{
    rel brain:entry = </B/M>
    def BrainIntentSource "P" { }
    def BrainIntentChannel "X"
    {
        rel brain:slot = </B/Mem.slot:x>
    }
    def BrainBlackboard "Mem"
    {
        float slot:x = 0
    }
)";

const char kNodeN1[] = R"(
    def BrainLogicNode "N1"
    {
        uniform token brain:op = "compare.greater"
        float inputs:a.connect = </B/Mem.slot:x>
        float inputs:b = 1
        bool outputs:result
    }
)";

const char kNodeN2[] = R"(
    def BrainLogicNode "N2"
    {
        uniform token brain:op = "compare.less"
        float inputs:a.connect = </B/Mem.slot:x>
        float inputs:b = -1
        bool outputs:result
    }
)";

/// N3 reads N1: it runs after N1 wherever it is authored.
const char kNodeN3[] = R"(
    def BrainLogicNode "N3"
    {
        uniform token brain:op = "bool.not"
        bool inputs:a.connect = </B/N1.outputs:result>
        bool outputs:result
    }
)";

std::string
Machine(const std::string &first, const std::string &second)
{
    return R"(
    def BrainStateMachine "M"
    {
        rel brain:initial = </B/M/A>
        def BrainState "A"
        {
)" + first + second + R"(        }
        def BrainState "Up"
        {
        }
        def BrainState "Down"
        {
        }
    }
)";
}

std::string
Transition(const char *name, const char *to, const char *guard, int priority)
{
    return std::string("            def BrainTransition \"") + name +
           "\"\n            {\n                rel brain:to = </B/M/" + to +
           ">\n                rel brain:guard = </B/" + guard +
           ".outputs:result>\n                uniform int brain:priority = " +
           std::to_string(priority) + "\n            }\n";
}

/// The compiled program of the one brain in \p text.
bool
Compile(const std::string &text, Program *program,
        const std::string &overLayer = std::string())
{
    SdfLayerRefPtr layer = loaderTest::LayerFromText(text);
    if (!layer)
        return false;
    UsdStageRefPtr stage;
    SdfLayerRefPtr root;
    if (overLayer.empty()) {
        stage = UsdStage::Open(layer);
    } else {
        const SdfLayerRefPtr over = loaderTest::LayerFromText(overLayer);
        root = SdfLayer::CreateAnonymous(".usda");
        root->SetSubLayerPaths({over->GetIdentifier(), layer->GetIdentifier()});
        stage = UsdStage::Open(root);
    }
    BrainDesc desc;
    BrainPaths paths;
    std::vector<LoadDiagnostic> diags;
    const bool ok = LoadBrain(stage, SdfPath("/B"), nullptr, &desc, &diags,
                              &paths) &&
                    CompileBrain(desc, paths, program, &diags);
    if (!ok)
        loaderTest::Print(diags);
    return ok;
}

std::vector<std::string>
OpLabels(const Program &p)
{
    std::vector<std::string> labels;
    for (const OpDef &op : p.ops)
        labels.push_back(op.label);
    return labels;
}

/// The labels of state A's transitions, in check order.
std::vector<std::string>
CheckOrder(const Program &p)
{
    std::vector<std::string> labels;
    for (const StateDef &state : p.states)
        if (state.label == "M/A")
            for (const uint32_t t : state.transitions)
                labels.push_back(p.transitions[t].label);
    return labels;
}

using Labels = std::vector<std::string>;

} // namespace

int
main(int argc, char **argv)
{
    // --- the examples, twice ---------------------------------------------
    for (int i = 1; i + 1 < argc; i += 2) {
        std::vector<std::vector<uint8_t>> first, second;
        std::string firstText, secondText;
        CHECK(Build(argv[i], argv[i + 1], &first, &firstText));
        CHECK(Build(argv[i], argv[i + 1], &second, &secondText));
        CHECK(!first.empty());
        CHECK(first == second);
        CHECK(firstText == secondText);
        CHECK(!firstText.empty());
    }

    // --- ties break by authored order ------------------------------------
    const std::string up0 = Transition("ToUp", "Up", "N1", 0);
    const std::string down0 = Transition("ToDown", "Down", "N2", 0);
    const std::string down5 = Transition("ToDown", "Down", "N2", 5);
    const std::string n1 = kNodeN1, n2 = kNodeN2, n3 = kNodeN3;

    Program p;
    // Equal priority: child order is check order.
    CHECK(Compile(kHead + n1 + n2 + Machine(up0, down0) + "}\n", &p));
    CHECK(CheckOrder(p) == (Labels{"M/A/ToUp", "M/A/ToDown"}));
    CHECK(OpLabels(p) == (Labels{"N1", "N2"}));
    std::vector<uint8_t> base;
    std::string error;
    CHECK(WriteProgram(p, &base, &error));

    CHECK(Compile(kHead + n1 + n2 + Machine(down0, up0) + "}\n", &p));
    CHECK(CheckOrder(p) == (Labels{"M/A/ToDown", "M/A/ToUp"}));

    // A priority beats child order, whichever way the prims are authored.
    CHECK(Compile(kHead + n1 + n2 + Machine(up0, down5) + "}\n", &p));
    CHECK(CheckOrder(p) == (Labels{"M/A/ToDown", "M/A/ToUp"}));
    CHECK(Compile(kHead + n1 + n2 + Machine(down5, up0) + "}\n", &p));
    CHECK(CheckOrder(p) == (Labels{"M/A/ToDown", "M/A/ToUp"}));

    // Independent nodes run in child order.
    CHECK(Compile(kHead + n2 + n1 + Machine(up0, down0) + "}\n", &p));
    CHECK(OpLabels(p) == (Labels{"N2", "N1"}));
    // The check order of the transitions is untouched by that.
    CHECK(CheckOrder(p) == (Labels{"M/A/ToUp", "M/A/ToDown"}));

    // A dependency beats child order: N3 reads N1.
    CHECK(Compile(kHead + n3 + n2 + n1 + Machine(up0, down0) + "}\n", &p));
    CHECK(OpLabels(p) == (Labels{"N2", "N1", "N3"}));
    CHECK(Compile(kHead + n1 + n2 + n3 + Machine(up0, down0) + "}\n", &p));
    CHECK(OpLabels(p) == (Labels{"N1", "N2", "N3"}));

    // Moving prims of different kinds past each other changes nothing:
    // each kind is numbered on its own. The machine before the nodes
    // gives the very same file.
    CHECK(Compile(std::string(kHead) + Machine(up0, down0) + n1 + n2 + "}\n",
                  &p));
    std::vector<uint8_t> moved;
    CHECK(WriteProgram(p, &moved, &error));
    CHECK(moved == base);

    // A stronger layer's reorder is composed child order.
    const std::string reorder = R"(#usda 1.0
over "B"
{
    reorder nameChildren = ["N2", "N1"]
    over "M"
    {
        over "A"
        {
            reorder nameChildren = ["ToDown", "ToUp"]
        }
    }
}
)";
    CHECK(Compile(kHead + n1 + n2 + Machine(up0, down0) + "}\n", &p, reorder));
    CHECK(OpLabels(p) == (Labels{"N2", "N1"}));
    CHECK(CheckOrder(p) == (Labels{"M/A/ToDown", "M/A/ToUp"}));

    // Slots are numbered by property name, not by where they are typed.
    {
        const char *const body = R"(#usda 1.0
def BrainRoot "B"
{
    def BrainBlackboard "Mem"
    {
        %s
    }
}
)";
        char a[512], b[512];
        std::snprintf(a, sizeof(a), body,
                      "float slot:zeta = 0\n        bool slot:alpha = false");
        std::snprintf(b, sizeof(b), body,
                      "bool slot:alpha = false\n        float slot:zeta = 0");
        BrainDesc da, db;
        const UsdStageRefPtr sa = loaderTest::StageFromText(a);
        const UsdStageRefPtr sb = loaderTest::StageFromText(b);
        CHECK(LoadBrain(sa, SdfPath("/B"), nullptr, &da, nullptr));
        CHECK(LoadBrain(sb, SdfPath("/B"), nullptr, &db, nullptr));
        CHECK(da.slots.size() == 2 && da.slots[0].label == "Mem.slot:alpha" &&
              da.slots[1].label == "Mem.slot:zeta");
        CHECK(DescToText(da) == DescToText(db));
    }

    return loaderTest::Finish("brainLoaderDeterminism");
}
