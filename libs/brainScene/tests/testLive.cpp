// The live binding: a brain compiled on the fly against the native
// evaluator, its table and pin against the bake's, a control-prim binding
// moving the IK hand, a LayerDrive on an anim layer's influence, taps
// through both live routes feeding a state change one tick later, and a
// recompile after an edit to the brain's prims.

#include "sceneTestSupport.h"

#include "brainScene/liveRig.h"
#include "brainScene/sceneBrain.h"

#include "rigExec/api/rigEvaluator.h"
#include "rigExec/api/rigEvaluatorHostInputs.h"

#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/editContext.h>
#include <pxr/usd/usd/prim.h>

using namespace sceneTest;
PXR_NAMESPACE_USING_DIRECTIVE

namespace {

void
TestControlPrimBinding(const std::string &fixtures)
{
    const UsdStageRefPtr stage = OpenFixture(fixtures, "ik_control_brain.usda");
    CHECK(stage);
    if (!stage)
        return;
    std::unique_ptr<brainScene::SceneBrain> scene =
        MakeScene(stage, "/IkAsset/Brain");
    CHECK(scene);
    if (!scene)
        return;
    const brain::Program &program = scene->GetProgram();

    // The live table is the bake's: same pin, same indices.
    std::vector<uint8_t> bytes;
    std::string error;
    CHECK(brainScene::BakeRigInMemory(stage, SdfPath("/IkAsset/Rig"), &bytes,
                                      &error));
    std::unique_ptr<brainScene::BakedRigResolver> baked =
        brainScene::BakedRigResolver::OpenBytes(bytes, &error);
    CHECK(baked);
    if (!baked)
        return;
    CHECK(scene->GetResolver().GetRigPin().tableHash ==
          baked->GetRigPin().tableHash);
    CHECK(program.rig.tableHash == baked->GetRigPin().tableHash);
    CHECK(scene->GetHostInputs().GetHostInputCount() ==
          baked->GetRigTable().inputs.size());
    uint32_t posed = brain::kNone;
    uint8_t kind = 0;
    CHECK(baked->FindHostInput(
        SdfPath("/IkAsset/Rig/Controls/HandIK.posed:space"),
        brainLoader::RigTargetHint::HostInput, &posed, &kind, nullptr));
    CHECK(program.outputs.size() == 1 && program.outputs[0].rigInput == posed);

    // The bake lists prim-named transform inputs (the Controls scope); the
    // live rig cannot take them, and no target binds one.
    bool transformInput = false;
    for (const brain::RigTable::Input &input : baked->GetRigTable().inputs)
        transformInput = transformInput || input.name == "/IkAsset/Rig/Controls";
    CHECK(transformInput);
    std::unique_ptr<brainScene::LiveRigResolver> resolver =
        brainScene::LiveRigResolver::Create(stage, SdfPath("/IkAsset/Rig"),
                                            scene->GetEvaluator(), &error);
    CHECK(resolver);
    uint32_t index = 0;
    std::string why;
    CHECK(resolver && !resolver->FindHostInput(
                          SdfPath("/IkAsset/Rig/Controls"),
                          brainLoader::RigTargetHint::Control, &index, &kind,
                          &why));
    CHECK(!why.empty());

    // Both published outputs have a live route.
    const std::vector<brainScene::LiveOpOutput> &live =
        scene->GetResolver().GetLiveOpOutputs();
    CHECK(live.size() == 2);
    for (const brainScene::LiveOpOutput &output : live) {
        std::printf("  op output %s (%s): %s %s\n", output.name.c_str(),
                    output.type.c_str(), LiveTapRouteName(output.route),
                    output.why.c_str());
        if (output.name == "/IkAsset/Rig/Solvers/ArmIK.out")
            CHECK(output.route == brainScene::LiveTapRoute::SolverFrames);
        else
            CHECK(output.route == brainScene::LiveTapRoute::MovedProperty);
    }

    // The goal moves the hand: posed:space = translate(4, 1, 0) puts the
    // wrist's skinning delta at (-2, 1, 0) (fixtures/README of the SDK and
    // the bake agree).
    const uint32_t straight = StateIndex(program, "Main/Straight");
    const uint32_t bent = StateIndex(program, "Main/Bent");
    CHECK(straight != brain::kNone && bent != brain::kNone);
    brain::Brain &b = scene->GetBrain();
    CHECK(b.PushInput(0, 0, brain::Value::Float3(4, 1, 0)));
    scene->Step();
    const GfMatrix4d wrist =
        JointMatrix(scene->GetPose(), "/IkAsset/Rig/Joints/Shoulder/Elbow/Wrist");
    CHECK_NEAR(wrist[3][0], -2.0, 1e-5);
    CHECK_NEAR(wrist[3][1], 1.0, 1e-5);
    CHECK(scene->GetRigHost().GetFailureCount() == 0);
    // The tap of this evaluation is read on the next tick.
    CHECK(b.GetActiveState(0) == straight);
    CHECK(b.PushInput(0, 0, brain::Value::Float3(4, 1, 0)));
    scene->Step();
    CHECK(b.GetActiveState(0) == bent);
    const brain::Value hand =
        b.GetSlot(SlotIndex(program, "Memory.slot:hand"));
    CHECK_NEAR(hand.f[0], 4.0, 1e-5);
    CHECK_NEAR(hand.f[1], 1.0, 1e-5);
}

void
TestLayerDrive(const std::string &fixtures)
{
    const UsdStageRefPtr stage = OpenFixture(fixtures, "layer_brain.usda");
    CHECK(stage);
    if (!stage)
        return;
    std::unique_ptr<brainScene::SceneBrain> scene =
        MakeScene(stage, "/LayerAsset/Brain");
    CHECK(scene);
    if (!scene)
        return;
    // At frame 1 the control's own avars:tx is 0 and Base (replace, 0.5)
    // blends it to 2; Fix adds 2 and doubles sx at full influence.
    brain::Brain &b = scene->GetBrain();
    CHECK(b.PushInput(0, 0, brain::Value::Float(1)));
    scene->Step();
    const char *tx = "/LayerAsset/Rig/Controls/Ctrl.avars:tx";
    const char *sx = "/LayerAsset/Rig/Controls/Ctrl.avars:sx";
    CHECK_NEAR(Moved(scene->GetPose(), tx), 4.0, 1e-6);
    CHECK_NEAR(Moved(scene->GetPose(), sx), 2.0, 1e-6);
    CHECK_NEAR(JointMatrix(scene->GetPose(), "/LayerAsset/Rig/Joints/Root")[3][0],
               4.0, 1e-6);
    const std::vector<SdfPath> admitted =
        scene->GetEvaluator().GetUpstreamInputPaths();
    CHECK(admitted.size() == 1 &&
          admitted[0] ==
              SdfPath("/LayerAsset/Rig/AnimLayers/Fix.rigExec:influence"));
    CHECK(b.PushInput(0, 0, brain::Value::Float(0.5f)));
    scene->Step();
    CHECK_NEAR(Moved(scene->GetPose(), tx), 3.0, 1e-6);
    CHECK_NEAR(Moved(scene->GetPose(), sx), 1.5, 1e-6);
    CHECK(b.PushInput(0, 0, brain::Value::Float(0)));
    scene->Step();
    CHECK_NEAR(Moved(scene->GetPose(), tx), 2.0, 1e-6);
}

void
TestMovedPropertyTapAndRecompile(const std::string &fixtures)
{
    const UsdStageRefPtr stage = OpenFixture(fixtures, "ik_tap_brain.usda");
    CHECK(stage);
    if (!stage)
        return;
    std::unique_ptr<brainScene::SceneBrain> scene =
        MakeScene(stage, "/IkAsset/Brain");
    CHECK(scene);
    if (!scene)
        return;
    const brain::Program *program = &scene->GetProgram();
    const uint32_t idle = StateIndex(*program, "Main/Idle");
    const uint32_t reached = StateIndex(*program, "Main/Reached");
    brain::Brain *b = &scene->GetBrain();
    CHECK(b->PushInput(0, 0, brain::Value::Float(-2)));
    scene->Step();
    CHECK_NEAR(Moved(scene->GetPose(), "/IkAsset/Rig/Signals.signal:handReach"),
               -2.0, 1e-6);
    CHECK(b->GetActiveState(0) == idle);
    CHECK(b->PushInput(0, 0, brain::Value::Float(-2)));
    scene->Step();
    CHECK(b->GetActiveState(0) == reached);
    CHECK_NEAR(b->GetSlot(SlotIndex(*program, "Memory.slot:reach")).f[0], -2.0,
               1e-6);

    // A value edit on the rig is not a structural change.
    CHECK(!scene->IsStale());
    {
        UsdEditContext context(stage, stage->GetSessionLayer());
        stage->GetAttributeAtPath(SdfPath("/IkAsset/Rig/Controls/HandIK.avars:ty"))
            .Set(0.25);
    }
    CHECK(!scene->IsStale());

    // An edit to the brain's prims makes it stale; Recompile starts over.
    {
        UsdEditContext context(stage, stage->GetSessionLayer());
        stage->GetAttributeAtPath(SdfPath("/IkAsset/Brain/Reached.inputs:b"))
            .Set(-3.0f);
    }
    CHECK(scene->IsStale());
    std::vector<brainLoader::LoadDiagnostic> diagnostics;
    CHECK(scene->Recompile(&diagnostics));
    PrintDiagnostics(diagnostics);
    CHECK(!scene->IsStale());
    CHECK(scene->GetCompileCount() == 2);
    // The rig went back to the stage value when the old brain went.
    scene->Preview();
    CHECK_NEAR(Moved(scene->GetPose(), "/IkAsset/Rig/Signals.signal:handReach"),
               0.0, 1e-6);
    b = &scene->GetBrain();
    program = &scene->GetProgram();
    CHECK(b->GetTick() == 0);
    for (int i = 0; i < 3; ++i) {
        CHECK(b->PushInput(0, 0, brain::Value::Float(-2)));
        scene->Step();
    }
    CHECK(b->GetActiveState(0) == StateIndex(*program, "Main/Idle"));

    // Advance recompiles a stale brain by itself.
    {
        UsdEditContext context(stage, stage->GetSessionLayer());
        stage->GetAttributeAtPath(SdfPath("/IkAsset/Brain/Reached.inputs:b"))
            .Set(-1.0f);
    }
    CHECK(scene->IsStale());
    CHECK(scene->Advance(scene->GetDt()) == 1);
    CHECK(scene->GetCompileCount() == 3);
    CHECK(scene->GetBrain().GetTick() == 1);

    // A broken edit keeps the running brain.
    {
        UsdEditContext context(stage, stage->GetSessionLayer());
        stage->GetPrimAtPath(SdfPath("/IkAsset/Brain/Reached"))
            .GetAttribute(TfToken("brain:op"))
            .Set(TfToken("no.such.op"));
    }
    diagnostics.clear();
    CHECK(!scene->Recompile(&diagnostics));
    CHECK(!diagnostics.empty());
    CHECK(scene->GetCompileCount() == 3);
    CHECK(scene->GetBrain().GetTick() == 1);
    CHECK(scene->GetFailedRecompileCount() == 1);
    // Advance does not retry the broken edit every frame; the running brain
    // keeps ticking until another edit comes.
    CHECK(scene->Advance(scene->GetDt()) == 1);
    CHECK(scene->Advance(scene->GetDt()) == 1);
    CHECK(scene->GetFailedRecompileCount() == 1);
    CHECK(scene->GetBrain().GetTick() == 3);
    CHECK(scene->IsStale());
    {
        UsdEditContext context(stage, stage->GetSessionLayer());
        stage->GetPrimAtPath(SdfPath("/IkAsset/Brain/Reached"))
            .GetAttribute(TfToken("brain:op"))
            .Set(TfToken("no.such.op.either"));
    }
    CHECK(scene->Advance(scene->GetDt()) == 1);
    CHECK(scene->GetFailedRecompileCount() == 2);
    CHECK(scene->GetCompileCount() == 3);

    // AdvanceTo runs whole ticks of the stage's time: 1/24 s at 60 Hz is
    // 2.5 ticks.
    {
        UsdEditContext context(stage, stage->GetSessionLayer());
        stage->GetPrimAtPath(SdfPath("/IkAsset/Brain/Reached"))
            .GetAttribute(TfToken("brain:op"))
            .Set(TfToken("compare.less"));
    }
    CHECK(scene->Recompile(nullptr));
    CHECK(scene->AdvanceTo(UsdTimeCode(1002)) == 2);
    CHECK(scene->AdvanceTo(UsdTimeCode(1003)) == 3);
    CHECK(scene->GetEvaluationTime() == UsdTimeCode(1003));
    CHECK(scene->AdvanceTo(UsdTimeCode(1001)) == 0);
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc < 2) {
        std::printf("usage: brainSceneLiveTest <fixtures directory>\n");
        return 2;
    }
    TestControlPrimBinding(argv[1]);
    TestLayerDrive(argv[1]);
    TestMovedPropertyTapAndRecompile(argv[1]);
    return Finish("brainSceneLive");
}
