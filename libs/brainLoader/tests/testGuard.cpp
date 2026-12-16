// Several brains on one stage: examples/guard has a mind and a body, the
// body's Ai source naming the mind with brain:upstream. LoadBrains orders
// the mind first and reports the link; the two compiled programs are then
// run linked. An upstream cycle is refused. examples/robot compiles with
// its robot prims reported as not compiled.
#include "testSupport.h"

#include "brainBinary/binary.h"
#include "brainLoader/rigResolver.h"
#include "brainRuntime/runtime.h"

#include <memory>

PXR_NAMESPACE_USING_DIRECTIVE
using namespace brain;
using namespace brainLoader;

namespace {

class NullHost : public Host {
public:
    bool SetRigInput(uint32_t, uint8_t, const void *) override { return true; }
    bool ResetRigInput(uint32_t) override { return true; }
    void CommitRigInputs() override {}
    bool QuerySensor(uint32_t, Value *, float *) override { return false; }
    void EmitEvent(uint32_t, EventPhase, const Value *, size_t) override {}
    void MoveCapsule(const float velocity[3], float) override
    {
        speed = velocity[0] * velocity[0] + velocity[1] * velocity[1] +
                velocity[2] * velocity[2];
    }
    float speed = 0;
};

/// Two brains that feed each other, and a third fed by the second.
const char kCycle[] = R"(#usda 1.0
def Xform "World"
{
    def BrainRoot "A"
    {
        def BrainIntentSource "FromB" {
            rel brain:upstream = </World/B>
        }
    }
    def BrainRoot "B"
    {
        def BrainIntentSource "FromA" {
            rel brain:upstream = </World/A>
        }
    }
    def BrainRoot "C"
    {
        def BrainIntentSource "FromB" {
            rel brain:upstream = </World/B>
        }
    }
    def BrainRoot "Alone"
    {
    }
}
)";

/// A chain authored body first: Body <- Mid <- Top, and a free brain.
const char kChain[] = R"(#usda 1.0
def Xform "World"
{
    def BrainRoot "Body"
    {
        def BrainIntentSource "Player" { }
        def BrainIntentSource "Ai" {
            rel brain:upstream = </World/Mid>
        }
        def BrainIntentChannel "Move" {
            uniform token brain:valueType = "float2"
            rel brain:slot = </World/Body/M.slot:move>
        }
        def BrainIntentChannel "Fire" {
            uniform token brain:valueType = "bool"
            rel brain:slot = </World/Body/M.slot:fire>
        }
        def BrainBlackboard "M" { float2 slot:move = (0, 0)
            bool slot:fire = false
        }
    }
    def BrainRoot "Free"
    {
    }
    def BrainRoot "Mid"
    {
        def BrainIntentSource "Boss" {
            rel brain:upstream = </World/Top>
        }
        def BrainIntentChannel "Move" {
            uniform token brain:valueType = "float2"
            uniform token brain:direction = "out"
            rel brain:slot = </World/Mid/M.slot:move>
        }
        def BrainIntentChannel "Fire" {
            uniform token brain:valueType = "float"
            uniform token brain:direction = "out"
            rel brain:slot = </World/Mid/M.slot:fire>
        }
        def BrainBlackboard "M" { float2 slot:move = (0, 0)
            float slot:fire = 0
        }
    }
    def BrainRoot "Top"
    {
    }
}
)";

} // namespace

int
main(int argc, char **argv)
{
    if (argc < 5) {
        std::printf("usage: %s <guard.usda> <guard_rig_table.json> "
                    "<g1_safety.usda> <g1_rig_table.json>\n", argv[0]);
        return 2;
    }
    std::string error;

    // --- the guard --------------------------------------------------------
    {
        const UsdStageRefPtr stage = UsdStage::Open(argv[1]);
        const std::unique_ptr<TableResolver> resolver =
            TableResolver::Open(argv[2], &error);
        CHECK(stage && resolver);
        if (!stage || !resolver)
            return loaderTest::Finish("brainLoaderGuard");
        // On the stage the body comes first (it arrives by reference),
        // the mind second.
        const std::vector<SdfPath> roots =
            FindBrainRoots(stage, SdfPath::AbsoluteRootPath());
        CHECK(roots == (std::vector<SdfPath>{SdfPath("/Guard/Brain"),
                                             SdfPath("/Guard/Mind")}));
        CHECK(FindBrainRoots(stage, SdfPath("/Guard/Mind")) ==
              std::vector<SdfPath>{SdfPath("/Guard/Mind")});
        CHECK(FindBrainRoots(stage, SdfPath("/Bench")).empty());

        LoadedBrains loaded;
        std::vector<LoadDiagnostic> diags;
        std::vector<SdfPath> askedRigs;
        const bool ok = LoadBrains(
            stage, SdfPath::AbsoluteRootPath(),
            [&](const SdfPath &, const SdfPath &rig) -> RigResolver * {
                askedRigs.push_back(rig);
                return resolver.get();
            },
            &loaded, &diags);
        CHECK(ok);
        if (!ok)
            loaderTest::Print(diags);
        CHECK_EQ(loaderTest::Count(diags, Severity::Error), 0u);
        CHECK(askedRigs == (std::vector<SdfPath>{SdfPath("/Guard/Rig"),
                                                 SdfPath("/Guard/Rig")}));
        // The bench's InteractionPoint is outside every brain.
        CHECK(loaderTest::Has(diags, Severity::Warning, "not-compiled",
                              "/Bench/Seat", "BrainInteractionPoint"));
        // Tick order: the mind before the body it feeds.
        CHECK_EQ(loaded.brains.size(), 2u);
        if (loaded.brains.size() != 2)
            return loaderTest::Finish("brainLoaderGuard");
        CHECK(loaded.brains[0].paths.root == SdfPath("/Guard/Mind"));
        CHECK(loaded.brains[1].paths.root == SdfPath("/Guard/Brain"));
        CHECK(loaded.brains[0].ok && loaded.brains[1].ok);
        CHECK_EQ(loaded.links.size(), 1u);
        if (loaded.links.size() != 1)
            return loaderTest::Finish("brainLoaderGuard");
        const UpstreamLink &link = loaded.links[0];
        CHECK_EQ(link.body, 1u);
        CHECK_EQ(link.mind, 0u);
        CHECK_EQ(link.source, 1u); // the body's Ai source
        const BrainDesc &mindDesc = loaded.brains[0].desc;
        const BrainDesc &bodyDesc = loaded.brains[1].desc;
        CHECK(bodyDesc.sources[1].label == "Ai" && bodyDesc.sources[1].upstream);
        CHECK(!bodyDesc.sources[0].upstream);
        CHECK(loaded.brains[1].paths.upstream[1] == SdfPath("/Guard/Mind"));
        CHECK(link.channels ==
              (std::vector<std::pair<uint32_t, uint32_t>>{{0u, 0u}}));
        CHECK(mindDesc.channels[0].label == "Move" &&
              mindDesc.channels[0].direction == ChannelDirection::Out);

        // The mind: sensors with resolved origins, goals, a slot write.
        CHECK_EQ(mindDesc.sensors.size(), 2u);
        CHECK(mindDesc.sensors[0].label == "Eyes");
        CHECK(mindDesc.sensors[0].kind == SensorKind::Sight);
        CHECK(mindDesc.sensors[0].range == 20 && mindDesc.sensors[0].fov == 120);
        CHECK(mindDesc.sensors[0].filterTags ==
              std::vector<std::string>{"player"});
        uint32_t head = kNone, rootCtrl = kNone;
        uint8_t kind = 0;
        CHECK(resolver->FindHostInput(SdfPath("/Guard/Rig/Head_jnt"),
                                      RigTargetHint::SensorOrigin, &head, &kind,
                                      &error));
        CHECK(resolver->FindHostInput(SdfPath("/Guard/Rig/Root_ctrl"),
                                      RigTargetHint::SensorOrigin, &rootCtrl,
                                      &kind, &error));
        CHECK_EQ(mindDesc.sensors[0].originInput, head);
        CHECK(mindDesc.sensors[1].kind == SensorKind::Proximity);
        CHECK_EQ(mindDesc.sensors[1].originInput, rootCtrl);
        CHECK_EQ(mindDesc.goals.size(), 2u);
        CHECK(mindDesc.goals[0].score.kind == DescRef::Kind::Slot);
        CHECK(mindDesc.goals[1].score.kind == DescRef::Kind::NodeOutput);
        CHECK(mindDesc.goals[1].commitTime == 2);
        CHECK_EQ(mindDesc.goals[0].enterState, 0u);
        CHECK_EQ(mindDesc.goals[1].enterState, 1u);
        CHECK_EQ(mindDesc.slotWrites.size(), 1u);
        CHECK(mindDesc.slotWrites[0].source.kind == DescRef::Kind::NodeOutput);
        CHECK(loaded.brains[0].paths.slotWrites[0] ==
              SdfPath("/Guard/Mind/Memory.slot:move"));

        // Compile both and run them linked: the mind's Move reaches the
        // body's move slot through the Ai source, in the same tick.
        auto mindProgram = std::make_shared<Program>();
        auto bodyProgram = std::make_shared<Program>();
        std::vector<LoadDiagnostic> compileDiags;
        CHECK(CompileBrain(mindDesc, loaded.brains[0].paths, mindProgram.get(),
                           &compileDiags));
        CHECK(CompileBrain(bodyDesc, loaded.brains[1].paths, bodyProgram.get(),
                           &compileDiags));
        CHECK_EQ(loaderTest::Count(compileDiags, Severity::Error), 0u);
        if (loaderTest::Count(compileDiags, Severity::Error))
            loaderTest::Print(compileDiags);
        CHECK(mindProgram->rig.tableHash == bodyProgram->rig.tableHash);
        CHECK(bodyProgram->sources[1].upstream);

        NullHost mindHost, bodyHost;
        auto mind = Brain::Create(mindProgram, &mindHost, 0, &error);
        auto body = Brain::Create(bodyProgram, &bodyHost, 0, &error);
        if (!mind || !body)
            std::printf("Brain::Create: %s\n", error.c_str());
        CHECK(mind && body);
        if (mind && body) {
            const bool linked = body->SetUpstream(link.source, mind.get(), &error);
            if (!linked)
                std::printf("SetUpstream: %s\n", error.c_str());
            CHECK(linked);
            uint32_t bodyMove = 0;
            for (size_t i = 0; i < bodyProgram->slots.size(); ++i)
                if (bodyProgram->slots[i].label == "Memory.slot:move")
                    bodyMove = uint32_t(i);
            for (int tick = 0; tick < 5; ++tick) {
                mind->Tick(); // tick order: mind first
                body->Tick();
            }
            Value published;
            CHECK(mind->GetOutChannel(link.channels[0].first, &published));
            // Steer = (0, 1 - clamp(awake * 0.01)): a patrol speed just
            // under 1 after a few ticks.
            CHECK(published.type == ValueType::Float2);
            CHECK(published.f[0] == 0.0f);
            CHECK(published.f[1] > 0.9f && published.f[1] < 1.0f);
            const Value moved = body->GetSlot(bodyMove);
            CHECK(moved.f[1] > 0.9f && moved.f[1] < 1.0f);
            CHECK(bodyHost.speed > 0);
        }
    }

    // --- a cycle is refused ----------------------------------------------
    {
        const UsdStageRefPtr stage = loaderTest::StageFromText(kCycle);
        CHECK(stage);
        LoadedBrains loaded;
        std::vector<LoadDiagnostic> diags;
        CHECK(!LoadBrains(stage, SdfPath::AbsoluteRootPath(), nullptr, &loaded,
                          &diags));
        // Both links of the cycle are named; the brain that merely hangs
        // off it, and the one outside it, are not.
        CHECK(loaderTest::Has(diags, Severity::Error, "upstream-cycle",
                              "/World/A/FromB.brain:upstream"));
        CHECK(loaderTest::Has(diags, Severity::Error, "upstream-cycle",
                              "/World/B/FromA.brain:upstream"));
        CHECK(!loaderTest::Has(diags, Severity::Error, "upstream-cycle",
                               "/World/C/FromB.brain:upstream"));
        CHECK_EQ(loaded.brains.size(), 4u);
        // LoadBrain alone does not look at other brains.
        BrainDesc desc;
        std::vector<LoadDiagnostic> one;
        CHECK(LoadBrain(stage, SdfPath("/World/A"), nullptr, &desc, &one));
        CHECK(desc.sources.size() == 1 && desc.sources[0].upstream);
    }

    // --- a chain orders minds first whatever the authored order ---------
    {
        const UsdStageRefPtr stage = loaderTest::StageFromText(kChain);
        CHECK(stage);
        LoadedBrains loaded;
        std::vector<LoadDiagnostic> diags;
        const bool ok = LoadBrains(stage, SdfPath::AbsoluteRootPath(), nullptr,
                                   &loaded, &diags);
        // Fire is bool in the body and float in the mind.
        CHECK(!ok);
        CHECK(loaderTest::Has(diags, Severity::Error, "upstream-type",
                              "/World/Body/Ai.brain:upstream", "'Fire'"));
        // Top feeds Mid nothing it has an in channel for.
        CHECK(loaderTest::Has(diags, Severity::Warning, "upstream-no-channel",
                              "/World/Mid/Boss.brain:upstream"));
        CHECK_EQ(loaded.brains.size(), 4u);
        if (loaded.brains.size() == 4) {
            // Free is ready first and keeps its place before the chain's
            // later members; Top, Mid, Body follow their links.
            CHECK(loaded.brains[0].paths.root == SdfPath("/World/Free"));
            CHECK(loaded.brains[1].paths.root == SdfPath("/World/Top"));
            CHECK(loaded.brains[2].paths.root == SdfPath("/World/Mid"));
            CHECK(loaded.brains[3].paths.root == SdfPath("/World/Body"));
        }
        CHECK_EQ(loaded.links.size(), 2u);
        if (loaded.links.size() == 2) {
            CHECK(loaded.links[0].body == 2 && loaded.links[0].mind == 1);
            CHECK(loaded.links[1].body == 3 && loaded.links[1].mind == 2 &&
                  loaded.links[1].source == 1);
            CHECK(loaded.links[1].channels ==
                  (std::vector<std::pair<uint32_t, uint32_t>>{{0u, 0u}}));
        }
        // Loading under one brain: its mind is outside.
        LoadedBrains under;
        std::vector<LoadDiagnostic> outside;
        CHECK(!LoadBrains(stage, SdfPath("/World/Body"), nullptr, &under,
                          &outside));
        CHECK(loaderTest::Has(outside, Severity::Error, "upstream-outside",
                              "/World/Body/Ai.brain:upstream"));
    }

    // --- the robot --------------------------------------------------------
    {
        const UsdStageRefPtr stage = UsdStage::Open(argv[3]);
        const std::unique_ptr<TableResolver> resolver =
            TableResolver::Open(argv[4], &error);
        CHECK(stage && resolver);
        if (stage && resolver) {
            BrainDesc desc;
            BrainPaths paths;
            std::vector<LoadDiagnostic> diags;
            CHECK(LoadBrain(stage, SdfPath("/G1/Brain"), resolver.get(), &desc,
                            &diags, &paths));
            CHECK(desc.tickRate == 50);
            CHECK(desc.entryMachine == kNone);
            CHECK_EQ(desc.outputs.size(), 2u);
            CHECK(desc.outputs[0].targetKind == TargetKind::IkGoal);
            CHECK(desc.outputs[0].smoothing == 0.1);
            CHECK_EQ(desc.outputs[0].rigInput, 0u);
            CHECK_EQ(desc.outputs[1].rigInput, 1u);
            // What the program cannot hold yet is said, prim by prim.
            CHECK(loaderTest::Has(diags, Severity::Warning, "not-compiled",
                                  "/G1/Brain/Safety", "BrainSafety"));
            CHECK(loaderTest::Has(diags, Severity::Warning, "not-compiled",
                                  "/G1/Brain/Ros2", "BrainHardwareBridge"));
            CHECK(loaderTest::Has(diags, Severity::Warning, "not-compiled",
                                  "/G1/Brain.brain:innerRate"));
            Program program;
            std::vector<LoadDiagnostic> compileDiags;
            CHECK(CompileBrain(desc, paths, &program, &compileDiags));
            CHECK_EQ(loaderTest::Count(compileDiags, Severity::Error), 0u);
            CHECK(program.outputs.size() == 2 && program.outputs[0].always);
        }
    }
    return loaderTest::Finish("brainLoaderGuard");
}
