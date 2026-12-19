// The town NPC: examples/town/town_npc.usda compiled against the stand-in
// tables of usdRig's biped (examples/town/biped_rig_table.json), then run in
// a small flat town that plays the engine's part. The host answers the
// navQuery sensors with straight lines to five tagged places and moves the
// body with the capsule's velocity. The test walks one day: the errand
// follows the hour, the NPC walks to it, arrives, works, and the walk and
// the gestures reach the biped's controls.
#include "testSupport.h"

#include "brainBinary/binary.h"
#include "brainLoader/rigResolver.h"
#include "brainRuntime/runtime.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>

PXR_NAMESPACE_USING_DIRECTIVE
using namespace brain;
using namespace brainLoader;

namespace {

struct Place {
    const char *tag;
    float x, z; // centimetres
};

// A small town, in the stage's centimetres. Home is where the NPC starts.
const Place kPlaces[] = {
    {"home", 0, 0},
    {"well", 1200, 400},
    {"market", 1500, 2200},
    {"smithy", -900, 1800},
    {"tavern", -1400, -600},
};

// The engine's side: a flat world without obstacles.
class TownHost : public Host {
public:
    explicit TownHost(const Program *program) : _program(program) {}
    bool SetRigInput(uint32_t, uint8_t, const void *) override { return true; }
    bool ResetRigInput(uint32_t) override { return true; }
    void CommitRigInputs() override {}
    bool QuerySensor(uint32_t sensor, Value *result, float *confidence) override
    {
        const SensorDef &def = _program->sensors[sensor];
        if (def.kind != SensorKind::NavQuery || def.filterTags.empty())
            return false;
        for (const Place &place : kPlaces) {
            if (def.filterTags[0] != place.tag)
                continue;
            const float dx = place.x - x, dz = place.z - z;
            *confidence = 1;
            if (_program->slots[def.resultSlot].type == ValueType::Float3)
                *result = Value::Float3(dx, 0, dz);
            else
                *result = Value::Float(std::sqrt(dx * dx + dz * dz));
            ++queries;
            return true;
        }
        return false;
    }
    void EmitEvent(uint32_t output, EventPhase, const Value *payload,
                   size_t count) override
    {
        const std::string &label = _program->outputs[output].label;
        ++events[label];
        lastPayload[label] = count ? payload[0].f[0] : NAN;
    }
    void MoveCapsule(const float v[3], float dt) override
    {
        vx = v[0];
        vz = v[2];
        x += v[0] * dt;
        z += v[2] * dt;
    }
    float Distance(const char *tag) const
    {
        for (const Place &place : kPlaces)
            if (std::string(place.tag) == tag)
                return std::hypot(place.x - x, place.z - z);
        return NAN;
    }

    std::map<std::string, int> events;
    std::map<std::string, float> lastPayload;
    float x = 0, z = 0, vx = 0, vz = 0;
    int queries = 0;

private:
    const Program *_program;
};

template <class Defs>
uint32_t
Find(const Defs &defs, const std::string &label, const char *what)
{
    for (size_t i = 0; i < defs.size(); ++i)
        if (defs[i].label == label)
            return uint32_t(i);
    std::printf("no %s %s\n", what, label.c_str());
    return kNone;
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc < 3) {
        std::printf("usage: %s <town_npc.usda> <biped_rig_table.json>\n", argv[0]);
        return 2;
    }
    const char *name = "brainLoaderTownNpc";
    std::string error;
    const UsdStageRefPtr stage = UsdStage::Open(argv[1]);
    const std::unique_ptr<TableResolver> resolver = TableResolver::Open(argv[2], &error);
    if (!resolver)
        std::printf("%s\n", error.c_str());
    CHECK(stage && resolver);
    if (!stage || !resolver)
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

    // What an engine reads from the .brainexec: centimetres, Y up, the
    // stage's conventions; it round-trips.
    std::vector<uint8_t> bytes;
    CHECK(WriteProgram(*program, &bytes, &error));
    auto shipped = std::make_shared<Program>();
    CHECK(ReadProgram(bytes.data(), bytes.size(), shipped.get(), &error));
    const Program &p = *shipped;
    CHECK(p.metersPerUnit == 0.01);
    CHECK_EQ(p.sensors.size(), 10u);
    CHECK_EQ(p.machines.size(), 6u); // Day and one Errand per place

    const uint32_t chClock = Find(p.channels, "Clock", "channel");
    const uint32_t chVelocity = Find(p.channels, "Velocity", "channel");
    const uint32_t chErrand = Find(p.channels, "Errand", "channel");
    const uint32_t world = Find(p.sources, "World", "source");
    const uint32_t body = Find(p.sources, "Body", "source");
    const uint32_t day = Find(p.machines, "Day", "machine");
    CHECK(chClock != kNone && chVelocity != kNone && chErrand != kNone &&
          world != kNone && body != kNone && day != kNone);
    if (chClock == kNone || chVelocity == kNone || chErrand == kNone ||
        world == kNone || body == kNone || day == kNone)
        return loaderTest::Finish(name);
    CHECK(p.channels[chErrand].direction == ChannelDirection::Out);

    auto rigInputOf = [&](const char *output) {
        const uint32_t o = Find(p.outputs, output, "output");
        return o == kNone ? kNone : p.outputs[o].rigInput;
    };
    const uint32_t footL = rigInputOf("LFootForward");
    const uint32_t liftL = rigInputOf("LFootLift");
    const uint32_t heading = rigInputOf("Heading");
    const uint32_t armL = rigInputOf("ArmSwingL");
    const uint32_t armR = rigInputOf("ArmSwingR");
    const uint32_t armDownL = rigInputOf("ArmDownL");
    const uint32_t bodyY = rigInputOf("BodyBob");
    const uint32_t headX = rigInputOf("TavernNod");
    // The Well's gesture writes the same input as the walk's swing.
    CHECK_EQ(rigInputOf("WellArmL"), armL);
    CHECK_EQ(rigInputOf("SmithyArm"), armR);

    TownHost host(&p);
    auto brain = Brain::Create(shipped, &host, p.seed, &error);
    if (!brain)
        std::printf("Brain::Create: %s\n", error.c_str());
    CHECK(brain != nullptr);
    if (!brain)
        return loaderTest::Finish(name);

    auto written = [&](uint32_t input) {
        Value v;
        return input != kNone && brain->GetLastRigWrite(input, &v) ? v.f[0] : NAN;
    };
    auto active = [&](const std::string &label) {
        const uint32_t s = Find(p.states, label, "state");
        if (s == kNone)
            return false;
        return brain->GetActiveState(p.states[s].machine) == s &&
               (p.states[s].machine == day ||
                brain->GetActiveState(day) ==
                    Find(p.states, label.substr(0, label.find("/Errand")), "state"));
    };
    float clock = 6.5f;
    auto frame = [&]() {
        CHECK(brain->PushInput(chClock, world, Value::Float(clock)));
        CHECK(brain->PushInput(chVelocity, body, Value::Float2(host.vx, host.vz)));
        brain->Tick();
    };
    auto errand = [&]() {
        Value v;
        return brain->GetOutChannel(chErrand, &v) ? v.f[0] : NAN;
    };

    // 06:30: the Well. The goal forces Day/Well, whose Errand starts at Walk.
    for (int i = 0; i < 3; ++i)
        frame();
    CHECK(active("Day/Well"));
    CHECK(active("Day/Well/Errand/Walk"));
    CHECK_EQ(errand(), 1.0f);

    // Walking: within 3 s up to a stroll, heading for the well (12 m east,
    // 4 m north), the feet stepping and the arms swinging.
    float minFoot = 1e9f, maxFoot = -1e9f, maxLift = 0, maxArm = 0;
    for (int i = 0; i < 180; ++i) {
        frame();
        minFoot = std::min(minFoot, written(footL));
        maxFoot = std::max(maxFoot, written(footL));
        maxLift = std::max(maxLift, written(liftL));
        maxArm = std::max(maxArm, std::fabs(written(armL)));
    }
    const float speed = std::hypot(host.vx, host.vz);
    CHECK(speed > 120 && speed <= 140.01f);
    const float wellHeading = std::atan2(1200.0f, 400.0f) * 57.29578f;
    CHECK(std::fabs(written(heading) - wellHeading) < 1);
    CHECK(maxFoot > 20 && maxFoot <= 22.01f);  // the clip's half stride
    CHECK(minFoot < -20 && minFoot >= -22.01f);
    CHECK(maxLift > 8 && maxLift <= 9.01f);    // the clip's 9 cm lift
    CHECK(maxArm > 12 && maxArm <= 14.01f);  // a gentle swing
    CHECK_EQ(written(armDownL), 38.0f);
    // Relaxed hands: every finger joint holds its small curl.
    const uint32_t curl = rigInputOf("CurlLMiddleMid");
    CHECK(curl != kNone);
    CHECK_EQ(written(curl), 34.0f);
    // The arms turn in so the palms face the thighs.
    const uint32_t twist = rigInputOf("ArmTwistL");
    CHECK(twist != kNone);
    CHECK_EQ(written(twist), 40.0f);
    CHECK(written(bodyY) < -2); // walking lowers the body

    // Arrives inside 1.2 m and works: the Arrived event carries the errand.
    int ticks = 0;
    while (!active("Day/Well/Errand/Work") && ticks < 60 * 30) {
        frame();
        ++ticks;
    }
    CHECK(active("Day/Well/Errand/Work"));
    CHECK(host.Distance("well") < 125);
    CHECK_EQ(host.events["Arrived"], 1);
    CHECK_EQ(host.lastPayload["Arrived"], 1.0f);
    for (int i = 0; i < 120; ++i)
        frame();
    CHECK(std::hypot(host.vx, host.vz) < 1); // stopped
    CHECK(std::fabs(written(footL)) < 0.5f);  // standing: feet together
    // Hauling: the arms are raised far past the walk's swing.
    float minHaul = 0;
    for (int i = 0; i < 120; ++i) {
        frame();
        minHaul = std::min(minHaul, written(armL));
    }
    CHECK(minHaul < -60);
    CHECK_EQ(host.events["Departed"], 0);

    // 08:00: the Market. It leaves the well and walks.
    clock = 8.0f;
    for (int i = 0; i < 3; ++i)
        frame();
    CHECK(active("Day/Market/Errand/Walk"));
    CHECK_EQ(errand(), 2.0f);
    CHECK_EQ(host.events["Departed"], 1);
    ticks = 0;
    while (!active("Day/Market/Errand/Work") && ticks < 60 * 40) {
        frame();
        ++ticks;
    }
    CHECK(active("Day/Market/Errand/Work"));
    CHECK(host.Distance("market") < 125);

    // 17:00: the Tavern, past the Smithy's hours. It nods along there.
    clock = 17.0f;
    ticks = 0;
    while (!active("Day/Tavern/Errand/Work") && ticks < 60 * 60) {
        frame();
        ++ticks;
    }
    CHECK(active("Day/Tavern/Errand/Work"));
    CHECK_EQ(errand(), 4.0f);
    float maxNod = 0;
    for (int i = 0; i < 180; ++i) {
        frame();
        maxNod = std::max(maxNod, std::fabs(written(headX)));
    }
    CHECK(maxNod > 6);

    // 22:00: home, where it sits and dozes.
    clock = 22.0f;
    ticks = 0;
    while (!active("Day/Home/Errand/Work") && ticks < 60 * 60) {
        frame();
        ++ticks;
    }
    CHECK(active("Day/Home/Errand/Work"));
    CHECK_EQ(errand(), 0.0f);
    for (int i = 0; i < 60; ++i)
        frame();
    CHECK(written(bodyY) < -30); // sitting low
    CHECK_EQ(host.events["Arrived"], 4);
    CHECK(host.queries > 0);

    return loaderTest::Finish(name);
}
