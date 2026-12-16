// A brain compiled from its authored layer against a real baked rig:
// examples/ball/ball_brain.usda and usdRig's tutorial rolling ball as a
// .rigexec. RigexecResolver resolves the bindings' targets to the host
// inputs the file names; the program's pin passes CheckRigPin against the
// reader; and the full loop (brain.Tick -> reader.Execute) moves the rig.
#include "testSupport.h"

#include "brainBinary/binary.h"
#include "brainBinary/hostKinds.h"
#include "brainLoader/rigexecResolver.h"
#include "brainRig/rigBinding.h"
#include "brainRuntime/runtime.h"

#include "rigExecBuiltins/builtins.h"
#include "rigExecRuntime/runtime.h"

#include <cmath>
#include <memory>

PXR_NAMESPACE_USING_DIRECTIVE
using namespace brain;
using namespace brainLoader;

namespace {

const char kRootJoint[] = "/BallAsset/Rig/Joints/Root";

class EventHost : public Host {
public:
    bool SetRigInput(uint32_t, uint8_t, const void *) override { return false; }
    bool ResetRigInput(uint32_t) override { return false; }
    void CommitRigInputs() override {}
    bool QuerySensor(uint32_t, Value *, float *) override { return false; }
    void EmitEvent(uint32_t output, EventPhase, const Value *payload,
                   size_t payloadCount) override
    {
        ++events;
        lastOutput = output;
        if (payloadCount)
            lastPayload = payload[0];
    }
    void MoveCapsule(const float[3], float) override {}
    int events = 0;
    uint32_t lastOutput = kNone;
    Value lastPayload;
};

bool
RootTranslation(const rigExec::RigExecRuntimeReader &reader, double *x, double *y)
{
    for (const auto &joint : reader.GetJointPoseMatrices())
        if (joint.path == kRootJoint) {
            *x = double(joint.matrix._mtx[3][0]);
            *y = double(joint.matrix._mtx[3][1]);
            return true;
        }
    return false;
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc < 3) {
        std::printf("usage: %s <ball_brain.usda> <tutorial_rolling_ball.rigexec>\n",
                    argv[0]);
        return 2;
    }
    std::string error;
    const UsdStageRefPtr stage = UsdStage::Open(argv[1]);
    std::unique_ptr<RigexecResolver> resolver =
        RigexecResolver::Open(argv[2], &error);
    if (!resolver)
        std::printf("%s\n", error.c_str());
    CHECK(stage && resolver);
    if (!stage || !resolver)
        return loaderTest::Finish("brainLoaderBall");
    const rigExec::RigExecRuntimeReader &reader = resolver->GetReader();

    BrainDesc desc;
    BrainPaths paths;
    std::vector<LoadDiagnostic> diags;
    const bool loaded = LoadBrain(stage, SdfPath("/BallAsset/Brain"),
                                  resolver.get(), &desc, &diags, &paths);
    if (!loaded)
        loaderTest::Print(diags);
    CHECK(loaded);
    CHECK_EQ(loaderTest::Count(diags, Severity::Error), 0u);
    if (!loaded)
        return loaderTest::Finish("brainLoaderBall");

    // The targets resolved to the host inputs the reader finds by name.
    size_t tx = 0, ty = 0;
    CHECK(reader.FindHostInput("/BallAsset/Rig/Controls/Move.avars:tx", &tx));
    CHECK(reader.FindHostInput("/BallAsset/Rig/Controls/Move.avars:ty", &ty));
    size_t tz = 0;
    CHECK(reader.FindHostInput("/BallAsset/Rig/Controls/Move.avars:tz", &tz));
    CHECK_EQ(desc.outputs.size(), 4u);
    // The third avar of the translate, from the Lift channel: a float3
    // position bound through three per-avar RigBindings.
    CHECK(desc.outputs[3].label == "MoveTz");
    CHECK_EQ(desc.outputs[3].rigInput, uint32_t(tz));
    CHECK(desc.outputs[3].source.kind == DescRef::Kind::Slot);
    CHECK(desc.outputs[0].label == "MoveTx");
    CHECK_EQ(desc.outputs[0].rigInput, uint32_t(tx));
    CHECK_EQ(desc.outputs[0].hostKind, kHostKindDouble);
    CHECK(desc.outputs[0].targetKind == TargetKind::HostInput);
    CHECK_EQ(desc.outputs[1].rigInput, uint32_t(ty));
    CHECK(desc.outputs[0].source.kind == DescRef::Kind::NodeOutput &&
          desc.outputs[0].source.output == 0);
    CHECK(desc.outputs[1].source.kind == DescRef::Kind::NodeOutput &&
          desc.outputs[1].source.output == 1); // Split.outputs:y
    CHECK_EQ(desc.rigInputCount, uint32_t(reader.GetHostInputCount()));
    CHECK_EQ(desc.rigOpOutputCount, uint32_t(reader.GetOpOutputCount()));
    CHECK(desc.manipHeldSlot != kNone);
    CHECK(desc.manipReleaseBlend == 0.1);
    CHECK_EQ(desc.seed, 1u);

    auto program = std::make_shared<Program>();
    std::vector<LoadDiagnostic> compileDiags;
    const bool compiled = CompileBrain(desc, paths, program.get(), &compileDiags);
    if (!compileDiags.empty())
        loaderTest::Print(compileDiags);
    CHECK(compiled);
    CHECK_EQ(loaderTest::Count(compileDiags, Severity::Error), 0u);
    if (!compiled)
        return loaderTest::Finish("brainLoaderBall");

    // Through the file format, as an engine would get it.
    std::vector<uint8_t> bytes;
    CHECK(WriteProgram(*program, &bytes, &error));
    auto shipped = std::make_shared<Program>();
    CHECK(ReadProgram(bytes.data(), bytes.size(), shipped.get(), &error));

    // The pin: this rig, this rigExec.
    const bool pinned = CheckRigPin(*shipped, reader, &error);
    if (!pinned)
        std::printf("CheckRigPin: %s\n", error.c_str());
    CHECK(pinned);
    CHECK(shipped->rig.tableHash == MakeRigPin(MakeRigTable(reader)).tableHash);
    {
        // Another table is refused.
        RigTable other = MakeRigTable(reader);
        other.inputs.pop_back();
        std::string why;
        CHECK(!CheckRigPin(*shipped, &other, shipped->rig.rigexecFormatVersion,
                           shipped->rig.registryAbiVersion, &why));
    }

    // --- the loop ---------------------------------------------------------
    // A second reader: the resolver's is const, and an engine opens its own.
    std::string fileText;
    CHECK(loaderTest::ReadFile(argv[2], &fileText));
    std::vector<uint8_t> rigBytes(fileText.begin(), fileText.end());
    auto rig = rigExec::RigExecRuntimeReader::Open(
        rigBytes.data(), rigBytes.size(),
        rigExec::RigExecBuiltinRegistrations(), &error);
    if (!rig)
        std::printf("open: %s\n", error.c_str());
    CHECK(rig);
    if (!rig)
        return loaderTest::Finish("brainLoaderBall");
    EventHost events;
    RigHost host(rig.get(), &events);
    auto brain = Brain::Create(shipped, &host, shipped->seed, &error);
    auto taps = TapReader::Create(*shipped, *rig, &error);
    if (!brain || !taps)
        std::printf("create: %s\n", error.c_str());
    CHECK(brain && taps);
    if (!brain || !taps)
        return loaderTest::Finish("brainLoaderBall");
    CHECK_EQ(taps->GetTapCount(), 0u);

    const uint32_t machine = 0, idle = 0, rolling = 1;
    const uint32_t chMove = 0, player = 0;
    CHECK(shipped->states[idle].label == "Main/Idle");
    CHECK(shipped->states[rolling].label == "Main/Rolling");

    CHECK(rig->Execute(&error));
    double x0 = 0, y0 = 0;
    CHECK(RootTranslation(*rig, &x0, &y0));

    // Still: nothing moves, the machine idles.
    for (int i = 0; i < 3; ++i) {
        brain->Tick();
        CHECK(rig->Execute(&error));
    }
    CHECK_EQ(host.GetFailureCount(), 0u);
    if (host.GetFailureCount())
        std::printf("rig write: %s\n", host.GetLastError().c_str());
    CHECK_EQ(brain->GetActiveState(machine), idle);
    double x = 0, y = 0;
    CHECK(RootTranslation(*rig, &x, &y));
    CHECK(std::fabs(x - x0) < 1e-9 && std::fabs(y - y0) < 1e-9);
    CHECK_EQ(events.events, 0);

    // Push the intent: the bindings write tx and ty, the rig follows, and
    // the machine goes Rolling.
    const uint32_t chLift = 1;
    CHECK(shipped->channels[chLift].label == "Lift");
    for (int i = 0; i < 4; ++i) {
        CHECK(brain->PushInput(chMove, player, Value::Float2(2.0f, 0.75f)));
        CHECK(brain->PushInput(chLift, player, Value::Float(0.5f)));
        brain->Tick();
        CHECK(rig->Execute(&error));
    }
    CHECK_EQ(host.GetFailureCount(), 0u);
    CHECK(host.GetCommitCount() > 0);
    Value written;
    CHECK(brain->GetLastRigWrite(uint32_t(tx), &written));
    CHECK(written.f[0] == 2.0f);
    CHECK(brain->GetLastRigWrite(uint32_t(ty), &written));
    CHECK(written.f[0] == 0.75f);
    CHECK(brain->GetLastRigWrite(uint32_t(tz), &written));
    CHECK(written.f[0] == 0.5f);
    CHECK(RootTranslation(*rig, &x, &y));
    CHECK(std::fabs(x - 2.0) < 1e-5);
    CHECK(std::fabs(y - 0.75) < 1e-5);
    CHECK_EQ(brain->GetActiveState(machine), rolling);
    CHECK_EQ(events.events, 1); // StartedRolling, once, on the rising edge
    CHECK_EQ(events.lastOutput, 2u);
    CHECK(events.lastPayload == Value::Float2(2.0f, 0.75f));

    // Back home: the rig returns and the machine idles again.
    for (int i = 0; i < 4; ++i) {
        CHECK(brain->PushInput(chMove, player, Value::Float2(0, 0)));
        brain->Tick();
        CHECK(rig->Execute(&error));
    }
    CHECK(RootTranslation(*rig, &x, &y));
    CHECK(std::fabs(x) < 1e-5 && std::fabs(y) < 1e-5);
    CHECK_EQ(brain->GetActiveState(machine), idle);
    CHECK_EQ(events.events, 1);

    // --- what this rig cannot give yet: a tap -----------------------------
    uint32_t index = 0;
    ValueType type = ValueType::Bool;
    std::string why;
    CHECK(!resolver->FindOpOutput(
        SdfPath("/BallAsset/Rig/Movers/RollFromTravelX.outputs:value"),
        ValueType::Float, &index, &type, &why));
    CHECK(index == kNone);
    CHECK(why.find("publishes no op outputs") != std::string::npos);
    CHECK(why.find("the bake must publish") != std::string::npos);

    return loaderTest::Finish("brainLoaderBall");
}
