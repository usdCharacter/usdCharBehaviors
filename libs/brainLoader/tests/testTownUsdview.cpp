// The host-free townsperson of examples/usdview: town_npc_usdview.usda, an
// over on /Biped, composed here with town_set.usda over a stand-in of the
// biped's controls (the inputs of examples/usdview/biped_rig_table.json)
// and compiled against that table. It runs with a
// host that answers nothing (no sensor, no capsule, no pushed input), as
// usdview does under brainImaging. One day of ticks: the clock runs from
// 05:36, the errands follow the hour, the body walks itself to each place
// that town_set.usda marks, and RootX and RootZ carry the position.
#include "testSupport.h"

#include "brainBinary/binary.h"
#include "brainLoader/rigResolver.h"
#include "brainRuntime/runtime.h"

#include <pxr/base/gf/vec2d.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/types.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/stage.h>

#include <cmath>
#include <memory>
#include <string>

PXR_NAMESPACE_USING_DIRECTIVE
using namespace brain;
using namespace brainLoader;

namespace {

// A viewer: rig writes are taken, nothing else is answered.
class ViewerHost : public Host {
public:
    bool SetRigInput(uint32_t, uint8_t, const void *) override { return true; }
    bool ResetRigInput(uint32_t) override { return true; }
    void CommitRigInputs() override {}
    bool QuerySensor(uint32_t, Value *, float *) override
    {
        ++queries;
        return false;
    }
    void EmitEvent(uint32_t, EventPhase, const Value *payload, size_t count) override
    {
        ++events;
        lastPayload = count ? payload[0].f[0] : NAN;
    }
    void MoveCapsule(const float[3], float) override { ++capsuleMoves; }

    int queries = 0, events = 0, capsuleMoves = 0;
    float lastPayload = NAN;
};

template <class Defs>
uint32_t
Find(const Defs &defs, const std::string &label)
{
    for (size_t i = 0; i < defs.size(); ++i)
        if (defs[i].label == label)
            return uint32_t(i);
    return kNone;
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc < 4) {
        std::printf("usage: %s <town_npc_usdview.usda> <town_set.usda> "
                    "<biped_rig_table.json>\n", argv[0]);
        return 2;
    }
    const char *name = "brainLoaderTownUsdview";
    std::string error;

    // The brain is an over: give it a /Biped to sit on, as Biped.usda does.
    const SdfLayerRefPtr root = SdfLayer::CreateAnonymous(".usda");
    root->SetSubLayerPaths({argv[1], argv[2]});
    const UsdStageRefPtr stage = UsdStage::Open(root);
    CHECK(stage);
    if (!stage)
        return loaderTest::Finish(name);
    stage->DefinePrim(SdfPath("/Biped"));
    // And a stand-in of the biped's controls, as town_npc.usda carries: one
    // typeless prim per control, with the double avars the rig table names.
    std::string table;
    CHECK(loaderTest::ReadFile(argv[3], &table));
    for (size_t at = table.find("\"name\": \""); at != std::string::npos;
         at = table.find("\"name\": \"", at + 1)) {
        const size_t begin = at + 9, end = table.find('"', begin);
        const SdfPath input(table.substr(begin, end - begin));
        if (!input.IsPropertyPath())
            continue;
        stage->DefinePrim(input.GetPrimPath())
            .CreateAttribute(input.GetNameToken(), SdfValueTypeNames->Double);
    }

    // The five places town_set.usda marks, in errand order (0 Home ... 4).
    const char *placeNames[] = {"Home", "Well", "Market", "Smithy", "Tavern"};
    GfVec2d places[5];
    for (int i = 0; i < 5; ++i) {
        const UsdPrim place = stage->GetPrimAtPath(SdfPath("/Town").AppendChild(TfToken(placeNames[i])));
        const VtValue v = place ? place.GetCustomDataByKey(TfToken("townPlace")) : VtValue();
        CHECK(v.IsHolding<GfVec2d>());
        places[i] = v.IsHolding<GfVec2d>() ? v.UncheckedGet<GfVec2d>() : GfVec2d(NAN);
    }

    const std::unique_ptr<TableResolver> resolver = TableResolver::Open(argv[3], &error);
    if (!resolver)
        std::printf("%s\n", error.c_str());
    CHECK(resolver != nullptr);
    if (!resolver)
        return loaderTest::Finish(name);

    BrainDesc desc;
    BrainPaths paths;
    std::vector<LoadDiagnostic> diags;
    const bool loaded =
        LoadBrain(stage, SdfPath("/Biped/Brain"), resolver.get(), &desc, &diags, &paths);
    if (!diags.empty())
        loaderTest::Print(diags);
    CHECK(loaded);
    CHECK_EQ(loaderTest::Count(diags, Severity::Error), 0u);
    if (!loaded)
        return loaderTest::Finish(name);

    auto program = std::make_shared<Program>();
    std::vector<LoadDiagnostic> compileDiags;
    const bool compiled = CompileBrain(desc, paths, program.get(), &compileDiags);
    if (!compileDiags.empty())
        loaderTest::Print(compileDiags);
    CHECK(compiled);
    CHECK_EQ(loaderTest::Count(compileDiags, Severity::Error), 0u);
    if (!compiled)
        return loaderTest::Finish(name);

    std::vector<uint8_t> bytes;
    CHECK(WriteProgram(*program, &bytes, &error));
    auto shipped = std::make_shared<Program>();
    CHECK(ReadProgram(bytes.data(), bytes.size(), shipped.get(), &error));
    const Program &p = *shipped;

    // Nothing for a host to answer or push.
    CHECK(p.sensors.empty());
    CHECK(p.sources.empty());
    CHECK(Find(p.channels, "Clock") == kNone);
    CHECK(Find(p.channels, "Velocity") == kNone);
    CHECK_EQ(p.machines.size(), 6u);

    const uint32_t day = Find(p.machines, "Day");
    const uint32_t slotX = Find(p.slots, "Memory.slot:posX");
    const uint32_t slotZ = Find(p.slots, "Memory.slot:posZ");
    const uint32_t slotClock = Find(p.slots, "Memory.slot:clock");
    const uint32_t chErrand = Find(p.channels, "Errand");
    const uint32_t outX = Find(p.outputs, "RootX");
    const uint32_t outZ = Find(p.outputs, "RootZ");
    const uint32_t outHeading = Find(p.outputs, "Heading");
    CHECK(day != kNone && slotX != kNone && slotZ != kNone && slotClock != kNone &&
          chErrand != kNone && outX != kNone && outZ != kNone && outHeading != kNone);
    if (day == kNone || slotX == kNone || slotZ == kNone || slotClock == kNone ||
        chErrand == kNone || outX == kNone || outZ == kNone || outHeading == kNone)
        return loaderTest::Finish(name);
    const uint32_t inX = p.outputs[outX].rigInput;
    const uint32_t inZ = p.outputs[outZ].rigInput;
    CHECK(inX != kNone && inZ != kNone && inX != inZ);
    CHECK(inX != p.outputs[outHeading].rigInput);

    ViewerHost host;
    auto brain = Brain::Create(shipped, &host, p.seed, &error);
    if (!brain)
        std::printf("Brain::Create: %s\n", error.c_str());
    CHECK(brain != nullptr);
    if (!brain)
        return loaderTest::Finish(name);

    auto slot = [&](uint32_t s) { return brain->GetSlot(s).f[0]; };
    auto written = [&](uint32_t input) {
        Value v;
        return brain->GetLastRigWrite(input, &v) ? v.f[0] : NAN;
    };
    auto errand = [&]() {
        Value v;
        return brain->GetOutChannel(chErrand, &v) ? int(std::lround(v.f[0])) : -1;
    };
    auto working = [&]() {
        const uint32_t place = brain->GetActiveState(day);
        if (place == kNone)
            return false;
        for (size_t m = 0; m < p.machines.size(); ++m) {
            const uint32_t s = brain->GetActiveState(uint32_t(m));
            if (m != day && s != kNone && p.states[s].label == p.states[place].label + "/Errand/Work")
                return true;
        }
        return false;
    };

    // A day at 60 ticks a second: 05:36 to past 22:00 is 83 s.
    const int ticks = 60 * 84;
    int order[8], visits = 0, lastErrand = -1;
    bool reached[5] = {};
    float maxSpeed = 0, prevX = 0, prevZ = 0;
    for (int t = 1; t <= ticks; ++t) {
        brain->Tick();
        const float x = slot(slotX), z = slot(slotZ);
        maxSpeed = std::max(maxSpeed, std::hypot(x - prevX, z - prevZ) * 60.0f);
        prevX = x;
        prevZ = z;
        const int e = errand();
        if (e != lastErrand && visits < 8)
            order[visits++] = e;
        lastErrand = e;
        if (e >= 0 && e < 5 && working() && !reached[e]) {
            // Arrives inside 1.2 m of the place town_set.usda marks.
            const double d = std::hypot(places[e][0] - x, places[e][1] - z);
            if (d > 125)
                std::printf("errand %d: working %.0f cm from the place\n", e, d);
            CHECK(d <= 125);
            reached[e] = true;
        }
        if (t == 60 * 30) {
            // The clock: 05:36 plus 0.2 game hours a second.
            CHECK(std::fabs(slot(slotClock) - (5.6f + 0.2f * 30.0f)) < 0.01f);
            // The rig gets the position the blackboard shows.
            CHECK(std::fabs(written(inX) - x) < 0.01f);
            CHECK(std::fabs(written(inZ) - z) < 0.01f);
        }
    }
    // Home (asleep at the start), Well, Market, Smithy, Tavern, Home.
    CHECK_EQ(visits, 6);
    const int expected[] = {0, 1, 2, 3, 4, 0};
    for (int i = 0; i < 6 && i < visits; ++i)
        CHECK_EQ(order[i], expected[i]);
    for (int i = 0; i < 5; ++i)
        CHECK(reached[i]);
    CHECK(maxSpeed <= 140.5f && maxSpeed > 120); // a stroll, as the capsule's
    CHECK(std::fabs(slot(slotClock) - (5.6f + 0.2f * 84.0f)) < 0.01f);
    CHECK_EQ(host.queries, 0);
    CHECK_EQ(host.capsuleMoves, 0);
    CHECK(host.events >= 10); // Arrived and Departed at each place
    return loaderTest::Finish(name);
}
