// Brains compiled from their authored layers against REAL baked usdRig
// rigs, then run with the rig (brainRig's RigHost and TapReader over a
// RigExecRuntimeReader):
//  - examples/ik: a float3 goal bound to the effector control prim HandIK
//    resolves to HandIK.posed:space; the solver's published ArmIK.out is
//    tapped back, and the machine changes state one tick after the rig
//    moved the hand;
//  - examples/layers: a LayerDrive on an anim layer's real influence input
//    changes the layered avars.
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

class NullHost : public Host {
public:
    bool SetRigInput(uint32_t, uint8_t, const void *) override { return false; }
    bool ResetRigInput(uint32_t) override { return false; }
    void CommitRigInputs() override {}
    bool QuerySensor(uint32_t, Value *, float *) override { return false; }
    void EmitEvent(uint32_t, EventPhase, const Value *, size_t) override {}
    void MoveCapsule(const float[3], float) override {}
};

/// Loads \p layer's brain at \p root against \p rigexec and compiles it.
std::shared_ptr<Program>
Compile(const char *layer, const char *root, const char *rigexec,
        std::unique_ptr<RigexecResolver> *resolver, BrainDesc *desc)
{
    std::string error;
    const UsdStageRefPtr stage = UsdStage::Open(layer);
    *resolver = RigexecResolver::Open(rigexec, &error);
    if (!*resolver)
        std::printf("%s\n", error.c_str());
    CHECK(stage && *resolver);
    if (!stage || !*resolver)
        return nullptr;
    BrainPaths paths;
    std::vector<LoadDiagnostic> diags;
    const bool loaded =
        LoadBrain(stage, SdfPath(root), resolver->get(), desc, &diags, &paths);
    auto program = std::make_shared<Program>();
    const bool compiled =
        loaded && CompileBrain(*desc, paths, program.get(), &diags);
    for (const LoadDiagnostic &diagnostic : diags)
        if (diagnostic.code != "id-not-compiled") {
            ++loaderTest::failures;
            std::printf("FAIL: unexpected %s\n",
                        FormatDiagnostic(diagnostic).c_str());
        }
    CHECK(compiled);
    if (!compiled)
        return nullptr;
    // Through the file format, as an engine gets it.
    std::vector<uint8_t> bytes;
    auto shipped = std::make_shared<Program>();
    CHECK(WriteProgram(*program, &bytes, &error));
    CHECK(ReadProgram(bytes.data(), bytes.size(), shipped.get(), &error));
    CHECK(CheckRigPin(*shipped, (*resolver)->GetReader(), &error));
    return shipped;
}

std::unique_ptr<rigExec::RigExecRuntimeReader>
OpenRig(const char *path, std::vector<uint8_t> *bytes)
{
    std::string text, error;
    CHECK(loaderTest::ReadFile(path, &text));
    bytes->assign(text.begin(), text.end());
    auto rig = rigExec::RigExecRuntimeReader::Open(
        bytes->data(), bytes->size(), rigExec::RigExecBuiltinRegistrations(),
        &error);
    if (!rig)
        std::printf("open: %s\n", error.c_str());
    CHECK(rig);
    return rig;
}

bool
PropertyValue(const rigExec::RigExecRuntimeReader &rig, const std::string &path,
              double *value)
{
    for (const rigExec::RigExecRuntimePropertyValue &entry :
         rig.GetPropertyValues())
        if (entry.path == path) {
            *value = entry.value.tag == rigExec::RrPropertyValue::Tag::Double
                         ? entry.value.f64
                         : double(entry.value.f32);
            return true;
        }
    return false;
}

void
Ik(const char *layer, const char *rigexec)
{
    std::unique_ptr<RigexecResolver> resolver;
    BrainDesc desc;
    const std::shared_ptr<Program> program =
        Compile(layer, "/IkAsset/Brain", rigexec, &resolver, &desc);
    if (!program)
        return;
    const rigExec::RigExecRuntimeReader &reader = resolver->GetReader();
    // The control prim target is the control's posed:space transform.
    size_t posed = 0;
    CHECK(reader.FindHostInput("/IkAsset/Rig/Controls/HandIK.posed:space",
                               &posed));
    CHECK_EQ(program->outputs.size(), 1u);
    CHECK_EQ(program->outputs[0].rigInput, uint32_t(posed));
    CHECK_EQ(program->outputs[0].hostKind, kHostKindMatrix4d);
    CHECK(program->outputs[0].targetKind == TargetKind::IkGoal);
    // The taps, by the bake's "<prim>.<port>" names.
    size_t armOut = 0, reachOut = 0;
    CHECK(reader.FindOpOutput("/IkAsset/Rig/Solvers/ArmIK.out", &armOut));
    CHECK(reader.FindOpOutput("/IkAsset/Rig/Movers/Signals/HandReach.out",
                              &reachOut));
    CHECK_EQ(program->taps.size(), 2u);
    CHECK_EQ(program->taps[0].rigOpOutput, uint32_t(armOut));
    CHECK_EQ(program->taps[1].rigOpOutput, uint32_t(reachOut));
    CHECK(desc.metersPerUnit == 0.01 && desc.upAxis == UpAxis::Y);
    CHECK_EQ(desc.rigJointCount, 3u);

    std::vector<uint8_t> bytes;
    auto rig = OpenRig(rigexec, &bytes);
    if (!rig)
        return;
    NullHost events;
    RigHost host(rig.get(), &events);
    std::string error;
    auto brain = Brain::Create(program, &host, 0, &error);
    auto taps = TapReader::Create(*program, *rig, &error);
    if (!brain || !taps)
        std::printf("create: %s\n", error.c_str());
    CHECK(brain && taps);
    if (!brain || !taps)
        return;
    const uint32_t machine = 0, idle = 0, reaching = 1, reach = 0, planner = 0;
    const uint32_t hand = 1; // Memory.slot:hand
    CHECK(program->slots[hand].label == "Memory.slot:hand");
    // The end frame as this tick's evaluation publishes it: the last of
    // ArmIK.out's three frames (root, mid, end).
    // The planner pushes its goal every tick.
    Value end, goal = Value::Float3(5.6089f, 0, 0);
    const auto step = [&]() {
        CHECK(brain->PushInput(reach, planner, goal));
        brain->Tick();
        CHECK(rig->Execute(&error));
        taps->Visit([&](uint32_t tap, const Value &value) {
            CHECK(brain->FeedTap(tap, value));
            if (tap == 0)
                end = value;
        });
    };
    // At rest the hand is 5.6 units out: Idle.
    for (int i = 0; i < 3; ++i)
        step();
    CHECK_EQ(host.GetFailureCount(), 0u);
    if (host.GetFailureCount())
        std::printf("rig write: %s\n", host.GetLastError().c_str());
    // The goal (5.6089, 0, 0) is the hand's bind position; the solver
    // stops just short of full extension (soft IK).
    const Value rest = brain->GetSlot(hand);
    CHECK(rest == end);
    CHECK(rest.f[0] > 5.4f && rest.f[0] < 5.61f && std::fabs(rest.f[1]) < 1e-3f);
    CHECK_EQ(brain->GetActiveState(machine), idle);

    // The goal moves to (4, 1, 0) through posed:space: the solver's end
    // frame follows on this tick's evaluation, and the machine reacts on
    // the next tick, when the tap's value lands in its slot.
    goal = Value::Float3(4, 1, 0);
    step();
    CHECK(std::fabs(end.f[0] - 4.0f) < 1e-3f);
    CHECK(std::fabs(end.f[1] - 1.0f) < 1e-3f);
    CHECK(std::fabs(end.f[2]) < 1e-3f);
    CHECK_EQ(brain->GetActiveState(machine), idle);
    CHECK(brain->GetSlot(hand) == rest);
    step();
    CHECK(brain->GetSlot(hand).f[0] == end.f[0]);
    CHECK_EQ(brain->GetActiveState(machine), reaching);
    // HandReach follows HandIK.avars:tx, which a posed:space write does
    // not change: the two routes to a control are separate inputs.
    CHECK(brain->GetSlot(2) == Value::Float(0));

    // Back out of reach: Idle again a tick after the rig moved.
    goal = Value::Float3(5.6089f, 0, 0);
    step();
    CHECK_EQ(brain->GetActiveState(machine), reaching);
    step();
    CHECK_EQ(brain->GetActiveState(machine), idle);
    CHECK_EQ(host.GetFailureCount(), 0u);
}

void
Layers(const char *layer, const char *rigexec)
{
    std::unique_ptr<RigexecResolver> resolver;
    BrainDesc desc;
    const std::shared_ptr<Program> program =
        Compile(layer, "/LayerAsset/Brain", rigexec, &resolver, &desc);
    if (!program)
        return;
    size_t influence = 0;
    CHECK(resolver->GetReader().FindHostInput(
        "/LayerAsset/Rig/AnimLayers/Fix.rigExec:influence", &influence));
    CHECK_EQ(program->outputs.size(), 1u);
    CHECK_EQ(program->outputs[0].rigInput, uint32_t(influence));
    CHECK_EQ(program->outputs[0].hostKind, kHostKindFloat);

    std::vector<uint8_t> bytes;
    auto rig = OpenRig(rigexec, &bytes);
    if (!rig)
        return;
    NullHost events;
    RigHost host(rig.get(), &events);
    std::string error;
    auto brain = Brain::Create(program, &host, 0, &error);
    CHECK(brain);
    if (!brain)
        return;
    const auto run = [&](float amount, int ticks) {
        for (int i = 0; i < ticks; ++i) {
            CHECK(brain->PushInput(0, 0, Value::Float(amount)));
            brain->Tick();
            CHECK(rig->Execute(&error));
        }
    };
    double tx = 0, sx = 0;
    run(0, 10);
    CHECK(PropertyValue(*rig, "/LayerAsset/Rig/Controls/Ctrl.avars:tx", &tx));
    CHECK(PropertyValue(*rig, "/LayerAsset/Rig/Controls/Ctrl.avars:sx", &sx));
    CHECK(std::fabs(tx - 2) < 1e-6 && std::fabs(sx - 1) < 1e-6);
    run(1, 10); // fadeTime 0.1 s: in after 6 ticks
    CHECK(PropertyValue(*rig, "/LayerAsset/Rig/Controls/Ctrl.avars:tx", &tx));
    CHECK(PropertyValue(*rig, "/LayerAsset/Rig/Controls/Ctrl.avars:sx", &sx));
    CHECK(std::fabs(tx - 4) < 1e-6 && std::fabs(sx - 2) < 1e-6);
    run(0.5f, 10);
    CHECK(PropertyValue(*rig, "/LayerAsset/Rig/Controls/Ctrl.avars:sx", &sx));
    CHECK(std::fabs(sx - 1.5) < 1e-6);
    CHECK_EQ(host.GetFailureCount(), 0u);
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc < 5) {
        std::printf("usage: %s <ik_brain.usda> <two_bone_ik_taps.rigexec> "
                    "<layers_brain.usda> <anim_layers.rigexec>\n",
                    argv[0]);
        return 2;
    }
    Ik(argv[1], argv[2]);
    Layers(argv[3], argv[4]);
    return loaderTest::Finish("brainLoaderRealRigs");
}
