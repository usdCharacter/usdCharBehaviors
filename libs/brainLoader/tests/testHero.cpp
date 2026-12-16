// The spec's worked example, from the authored layer: examples/hero
// through LoadBrain and brain::Compile. The program is checked against
// the expectations libs/brainCompile/tests/testExample.cpp holds for the
// same brain built by hand, so the two routes to a program agree, and is
// then run in brainRuntime.
//
// Where the authored example differs from the hand-built description, by
// design: it has four taps, not two; its Locomotion prim is named
// Locomotion and names a root control; labels are prim paths relative to
// the BrainRoot; slots are numbered in property-name order; and the
// stand-in rig table gives the crouch layer's influence as a float (as
// usdRig's RigExecAnimLayer declares it) and the IK control as a
// transform input.
#include "testSupport.h"

#include "brainBinary/binary.h"
#include "brainBinary/hostKinds.h"
#include "brainLoader/rigResolver.h"
#include "brainRuntime/runtime.h"

#include <map>
#include <memory>

PXR_NAMESPACE_USING_DIRECTIVE
using namespace brain;
using namespace brainLoader;

namespace {

bool
IsSlot(const Ref &r, uint32_t slot)
{
    return r.kind == RefKind::Slot && r.index == slot;
}
bool
IsWire(const Ref &r, uint32_t wire)
{
    return r.kind == RefKind::Wire && r.index == wire;
}

uint32_t
SlotNamed(const Program &p, const std::string &label)
{
    for (size_t i = 0; i < p.slots.size(); ++i)
        if (p.slots[i].label == label)
            return uint32_t(i);
    ++loaderTest::failures;
    std::printf("FAIL: no slot %s\n", label.c_str());
    return 0;
}

/// Records what the brain writes to the rig.
class RecordingHost : public Host {
public:
    bool SetRigInput(uint32_t input, uint8_t hostKind, const void *) override
    {
        ++writes[input];
        kinds[input] = hostKind;
        return true;
    }
    bool ResetRigInput(uint32_t input) override
    {
        ++resets[input];
        return true;
    }
    void CommitRigInputs() override { ++commits; }
    bool QuerySensor(uint32_t, Value *, float *) override { return false; }
    void EmitEvent(uint32_t, EventPhase, const Value *, size_t) override {}
    void MoveCapsule(const float velocity[3], float) override
    {
        ++capsuleMoves;
        lastVelocity[0] = velocity[0];
        lastVelocity[1] = velocity[1];
        lastVelocity[2] = velocity[2];
    }

    std::map<uint32_t, int> writes, resets;
    std::map<uint32_t, uint8_t> kinds;
    int commits = 0, capsuleMoves = 0;
    float lastVelocity[3] = {0, 0, 0};
};

} // namespace

int
main(int argc, char **argv)
{
    if (argc < 3) {
        std::printf("usage: %s <hero_brain.usda> <hero_rig_table.json>\n",
                    argv[0]);
        return 2;
    }
    const UsdStageRefPtr stage = UsdStage::Open(argv[1]);
    CHECK(stage);
    std::string error;
    const std::unique_ptr<TableResolver> resolver =
        TableResolver::Open(argv[2], &error);
    if (!resolver)
        std::printf("%s\n", error.c_str());
    CHECK(resolver);
    if (!stage || !resolver)
        return loaderTest::Finish("brainLoaderHero");

    BrainDesc desc;
    BrainPaths paths;
    std::vector<LoadDiagnostic> diags;
    const bool loaded = LoadBrain(stage, SdfPath("/Hero/Brain"), resolver.get(),
                                  &desc, &diags, &paths);
    CHECK(loaded);
    // The one warning: brain:id is authored and not compiled.
    CHECK_EQ(loaderTest::Count(diags, Severity::Error), 0u);
    CHECK_EQ(loaderTest::Count(diags, Severity::Warning), 1u);
    CHECK(loaderTest::Has(diags, Severity::Warning, "id-not-compiled",
                          "/Hero/Brain.brain:id"));
    if (!loaded) {
        loaderTest::Print(diags);
        return loaderTest::Finish("brainLoaderHero");
    }
    CHECK(paths.root == SdfPath("/Hero/Brain"));
    CHECK(paths.rig == SdfPath("/Hero/Rig"));

    auto program = std::make_shared<Program>();
    std::vector<LoadDiagnostic> compileDiags;
    const bool compiled = CompileBrain(desc, paths, program.get(), &compileDiags);
    CHECK(compiled);
    // No compiler diagnostic either, but for one a later compiler gives
    // this very brain: its ToJump transition inertializes and the brain
    // binds no inertialize op ("no-inertializer").
    for (const LoadDiagnostic &diagnostic : compileDiags)
        if (diagnostic.code != "no-inertializer" ||
            diagnostic.severity != Severity::Warning ||
            diagnostic.path !=
                SdfPath("/Hero/Brain/Main/Ground/ToJump.brain:blendMode")) {
            ++loaderTest::failures;
            std::printf("FAIL: unexpected compiler diagnostic: %s\n",
                        FormatDiagnostic(diagnostic).c_str());
        }
    if (!compiled)
        return loaderTest::Finish("brainLoaderHero");
    const Program &p = *program;
    std::string why;
    CHECK(ValidateProgram(p, &why));

    // Header.
    CHECK_EQ(p.formatVersion, kBrainFormatVersion);
    CHECK(p.tickRate == 60.0);
    CHECK_EQ(p.seed, 0u);
    const RigPin pin = resolver->GetRigPin();
    CHECK_EQ(p.rig.rigexecFormatVersion, 77u);
    CHECK_EQ(p.rig.registryAbiVersion, 16u);
    CHECK(p.rig.tableHash == pin.tableHash && pin.tableHash != 0);
    CHECK(CheckRigPin(p, &resolver->GetRigTable(), 77, 16, &why));
    CHECK_EQ(p.manipReleaseBlendTicks, 12u); // 0.2 s
    CHECK_EQ(p.manipHeldSlot, kNone);
    CHECK(p.manipCommit == ManipCommit::None);
    CHECK_EQ(p.manipLayerInput, kNone);
    CHECK(!p.manipPauseWhileHeld);
    CHECK(p.innerRate == 0.0);
    // The stage's conventions, recorded for importers.
    CHECK(p.upAxis == UpAxis::Y);
    CHECK(p.metersPerUnit == 1.0);
    CHECK(p.inertializers.empty() && p.safeties.empty() && p.bridges.empty());

    // Slots: the six of the layer, by name.
    CHECK_EQ(p.slots.size(), 6u);
    const uint32_t move = SlotNamed(p, "Memory.slot:move");
    const uint32_t jump = SlotNamed(p, "Memory.slot:jump");
    const uint32_t footL = SlotNamed(p, "Memory.slot:footL:contact");
    const uint32_t footR = SlotNamed(p, "Memory.slot:footR:contact");
    const uint32_t vspeed = SlotNamed(p, "Memory.slot:verticalSpeed");
    const uint32_t contactPos = SlotNamed(p, "Memory.slot:footL:contactPos");
    CHECK(p.slots[move].type == ValueType::Float2);
    CHECK(p.slots[move].initial == Value::Zero(ValueType::Float2));
    CHECK(p.slots[jump].type == ValueType::Bool);
    CHECK(p.slots[jump].initial == Value::Bool(false));
    CHECK(p.slots[footL].initial == Value::Bool(true)); // authored true
    CHECK(p.slots[footR].initial == Value::Bool(true));
    CHECK(p.slots[contactPos].initial == Value::Zero(ValueType::Float3));
    CHECK(p.slots[vspeed].merge == MergeRule::None);
    CHECK(paths.slots[move] == SdfPath("/Hero/Brain/Memory.slot:move"));

    // Sources, in authored order.
    CHECK_EQ(p.sources.size(), 2u);
    const uint32_t player = 0, ai = 1;
    CHECK(p.sources[player].label == "Player" && p.sources[player].priority == 10);
    CHECK(p.sources[player].kind == SourceKind::Player);
    CHECK(p.sources[ai].label == "Ai" && p.sources[ai].priority == 0);
    CHECK(p.sources[ai].kind == SourceKind::Ai);
    CHECK(p.sources[ai].enabled && !p.sources[ai].upstream);

    // Channels.
    CHECK_EQ(p.channels.size(), 2u);
    const uint32_t chMove = 0, chJump = 1;
    CHECK(p.channels[chMove].label == "Move");
    CHECK(p.channels[chMove].type == ValueType::Float2);
    CHECK(p.channels[chMove].direction == ChannelDirection::In);
    CHECK(p.channels[chMove].semantic == ChannelSemantic::Move);
    CHECK_EQ(p.channels[chMove].slot, move);
    CHECK(p.channels[chMove].hasRange);
    CHECK(p.channels[chMove].rangeMin == -1.0f && p.channels[chMove].rangeMax == 1.0f);
    CHECK(p.channels[chMove].defaultValue == Value::Zero(ValueType::Float2));
    CHECK(p.channels[chJump].label == "Jump");
    CHECK(p.channels[chJump].type == ValueType::Event);
    CHECK(p.channels[chJump].semantic == ChannelSemantic::Action);
    CHECK_EQ(p.channels[chJump].slot, jump);
    CHECK(p.channels[chJump].defaultValue == Value::Event(false));
    CHECK(!p.channels[chJump].hasRange);

    // Ops: Falling then Landed, one wire each, no state.
    CHECK_EQ(p.opNames.size(), 2u);
    CHECK(p.opNames[0] == "compare.less" && p.opNames[1] == "bool.and");
    CHECK_EQ(p.ops.size(), 2u);
    CHECK(p.ops[0].label == "Falling" && p.ops[0].opName == 0);
    CHECK(p.ops[1].label == "Landed" && p.ops[1].opName == 1);
    CHECK_EQ(p.ops[0].opVersion, 1);
    CHECK_EQ(p.ops[0].firstWire, 0u);
    CHECK_EQ(p.ops[1].firstWire, 1u);
    CHECK_EQ(p.opStateWords, 0u);
    CHECK_EQ(p.ops[0].inputs.size(), 2u);
    CHECK(IsSlot(p.ops[0].inputs[0], vspeed));
    CHECK(p.ops[0].inputs[1].kind == RefKind::Const &&
          p.ops[0].inputs[1].constant == Value::Float(0));
    CHECK_EQ(p.ops[1].inputs.size(), 2u);
    CHECK(IsSlot(p.ops[1].inputs[0], footL));
    CHECK(IsWire(p.ops[1].inputs[1], 0));
    CHECK_EQ(p.wires.size(), 2u);
    CHECK(p.wires[0] == ValueType::Bool && p.wires[1] == ValueType::Bool);
    CHECK(p.slotWrites.empty());

    // Machine and states.
    const uint32_t main = 0, ground = 0, jumpState = 1, land = 2;
    CHECK_EQ(p.entryMachine, main);
    CHECK_EQ(p.machines.size(), 1u);
    CHECK(p.machines[main].label == "Main");
    CHECK_EQ(p.machines[main].initialState, ground);
    CHECK_EQ(p.machines[main].parentState, kNone);
    CHECK_EQ(p.machines[main].maxTransitionsPerTick, 1u);
    CHECK(p.machines[main].states ==
          (std::vector<uint32_t>{ground, jumpState, land}));
    CHECK_EQ(p.states.size(), 3u);
    for (const StateDef &s : p.states) {
        CHECK_EQ(s.machine, main);
        CHECK_EQ(s.childMachine, kNone);
        CHECK(s.resetOnEnter);
        CHECK(s.onUpdate.empty() && s.onExit.empty());
    }
    CHECK(p.states[ground].label == "Main/Ground");
    CHECK(p.states[land].label == "Main/Land");
    CHECK_EQ(p.states[ground].minTicks, 0u);
    CHECK_EQ(p.states[jumpState].minTicks, 9u); // 0.15 s
    CHECK_EQ(p.states[land].minTicks, 0u);
    const uint32_t crouch = 0, plant = 1, loco = 2;
    CHECK(p.states[ground].onEnter.empty());
    CHECK(p.states[land].onEnter == (std::vector<uint32_t>{crouch, plant}));
    const uint32_t toJump = 0, toLand = 1, toGround = 2;
    CHECK(p.states[ground].transitions == (std::vector<uint32_t>{toJump}));
    CHECK(p.states[jumpState].transitions == (std::vector<uint32_t>{toLand}));
    CHECK(p.states[land].transitions == (std::vector<uint32_t>{toGround}));

    // Transitions.
    CHECK_EQ(p.transitions.size(), 3u);
    CHECK(p.transitions[toJump].label == "Main/Ground/ToJump");
    CHECK_EQ(p.transitions[toJump].to, jumpState);
    CHECK(IsSlot(p.transitions[toJump].guard, jump));
    CHECK(p.transitions[toJump].mode == BlendMode::Inertialize);
    CHECK_EQ(p.transitions[toJump].blendTicks, 6u); // 0.1 s
    CHECK(p.transitions[toJump].curve == BlendCurve::Smoothstep);
    CHECK(p.transitions[toJump].interruptible);
    CHECK(p.transitions[toJump].inertializers.empty()); // none in this brain
    CHECK_EQ(p.transitions[toLand].to, land);
    CHECK(IsWire(p.transitions[toLand].guard, 1)); // Landed.result
    CHECK_EQ(p.transitions[toLand].blendTicks, 12u); // default 0.2 s
    CHECK(p.transitions[toLand].mode == BlendMode::Crossfade);
    CHECK_EQ(p.transitions[toGround].to, ground);
    CHECK(p.transitions[toGround].guard.kind == RefKind::None); // always
    CHECK_EQ(p.transitions[toGround].blendTicks, 15u); // 0.25 s

    // Outputs.
    CHECK_EQ(p.outputs.size(), 3u);
    const OutputDef &oc = p.outputs[crouch];
    CHECK(oc.kind == OutputKind::LayerDrive && oc.label == "CrouchLayer");
    CHECK(!oc.always);
    CHECK(oc.source.kind == RefKind::None);
    CHECK(oc.value == 0.6f);
    CHECK_EQ(oc.fadeTicks, 5u); // 0.08 s = 4.8 ticks
    CHECK_EQ(oc.rigInput, 0u);  // .../Layers/Crouch.rigExec:influence
    CHECK_EQ(oc.hostKind, kHostKindFloat);
    CHECK(oc.rangeMin == 0.0f && oc.rangeMax == 1.0f);
    const OutputDef &op = p.outputs[plant];
    CHECK(op.kind == OutputKind::RigBinding && op.label == "PlantFootL");
    CHECK(!op.always);
    CHECK(IsSlot(op.source, contactPos));
    CHECK_EQ(op.rigInput, 1u); // the FootIkL_ctrl transform
    CHECK_EQ(op.hostKind, kHostKindMatrix4d);
    CHECK(op.targetKind == TargetKind::IkGoal);
    CHECK(op.space == Space::World);
    CHECK(op.weight.kind == RefKind::None);
    CHECK(op.smoothing == 0.0f && !op.holdOnExit);
    const OutputDef &ol = p.outputs[loco];
    CHECK(ol.kind == OutputKind::Locomotion && ol.label == "Locomotion");
    CHECK(ol.always);
    CHECK(ol.mode == LocomotionMode::Capsule);
    CHECK(IsSlot(ol.move, move));
    CHECK_EQ(ol.rootInput, 2u); // the Root_ctrl transform
    CHECK_EQ(ol.rootHostKind, kHostKindMatrix4d);
    CHECK(ol.maxSpeed == 5.0f && ol.maxAccel == 10.0f && ol.turnRate == 540.0f);
    CHECK(ol.deterministic);

    // Taps, in authored order, resolved through the rig table.
    CHECK_EQ(p.taps.size(), 4u);
    CHECK(p.taps[0].label == "FootContactL");
    CHECK_EQ(p.taps[0].rigOpOutput, 0u);
    CHECK_EQ(p.taps[0].slot, footL);
    CHECK(p.taps[0].reduce == TapReduce::Latest);
    CHECK(p.taps[0].confidence == 1.0f);
    CHECK_EQ(p.taps[1].rigOpOutput, 1u);
    CHECK_EQ(p.taps[1].slot, footR);
    CHECK_EQ(p.taps[2].rigOpOutput, 2u);
    CHECK_EQ(p.taps[2].slot, contactPos);
    CHECK_EQ(p.taps[3].rigOpOutput, 3u);
    CHECK_EQ(p.taps[3].slot, vspeed);
    CHECK(p.sensors.empty() && p.goals.empty());

    // The input profile layered over the brain changes nothing compiled.
    if (argc > 3) {
        const UsdStageRefPtr dcc = UsdStage::Open(argv[3]);
        CHECK(dcc);
        BrainDesc dccDesc;
        BrainPaths dccPaths;
        std::vector<LoadDiagnostic> dccDiags;
        CHECK(dcc && LoadBrain(dcc, SdfPath("/Hero/Brain"), resolver.get(),
                               &dccDesc, &dccDiags, &dccPaths));
        CHECK(loaderTest::Has(dccDiags, Severity::Info, "input-profile",
                              "/Hero/Brain"));
        // The side table names the input profile's prims (not compiled)
        // and carries every brain:id, the profile's too.
        CHECK(dccPaths.inputMaps ==
              std::vector<SdfPath>{SdfPath("/Hero/Brain/PadMap")});
        CHECK(dccPaths.inputContexts ==
              std::vector<SdfPath>{SdfPath("/Hero/Brain/OnFoot")});
        CHECK(dccPaths.IdOf(SdfPath("/Hero/Brain/PadMap")) ==
              "hero.input.padMap");
        CHECK(dccPaths.IdOf(SdfPath("/Hero/Brain/Memory.slot:move")) ==
              "hero.memory");
        CHECK(dccPaths.IdOf(SdfPath("/Hero/Brain")) == "hero.brain");
        CHECK(dccPaths.IdOf(SdfPath("/Hero/Rig")).empty());
        CHECK(paths.inputMaps.empty() && paths.inputContexts.empty());
        CHECK(paths.ids.size() + 2 == dccPaths.ids.size());
        Program dccProgram;
        CHECK(CompileBrain(dccDesc, dccPaths, &dccProgram, nullptr));
        std::vector<uint8_t> a, b;
        CHECK(WriteProgram(p, &a, &error) &&
              WriteProgram(dccProgram, &b, &error));
        CHECK(a == b);
    }

    // --- run it: jump, fall, land, stand ----------------------------------
    RecordingHost host;
    auto brain = Brain::Create(program, &host, p.seed, &error);
    if (!brain)
        std::printf("Brain::Create: %s\n", error.c_str());
    CHECK(brain);
    if (!brain)
        return loaderTest::Finish("brainLoaderHero");
    CHECK_EQ(brain->GetActiveState(main), ground);
    brain->Tick();
    CHECK_EQ(brain->GetActiveState(main), ground);
    CHECK(host.writes.find(0) == host.writes.end()); // no crouch on the ground

    CHECK(brain->PushInput(chJump, player, Value::Event(true)));
    int ticksToJump = 0;
    while (brain->GetActiveState(main) != jumpState && ticksToJump < 4) {
        CHECK(brain->PushInput(chMove, player, Value::Float2(1, 0)));
        brain->Tick();
        ++ticksToJump;
    }
    CHECK_EQ(brain->GetActiveState(main), jumpState);
    CHECK(brain->GetSlot(move) == Value::Float2(1, 0));
    CHECK(host.capsuleMoves > 0); // the always-on Locomotion

    // Jump's minDuration (0.15 s, 9 ticks at 60 Hz) holds it even when
    // Landed is true at once: the check below of ticksInJump alone never
    // put the guard up before the minimum had passed.
    int ticksInJump = 0;
    for (int i = 0; i < 3; ++i) {
        CHECK(brain->FeedTap(0, Value::Bool(true)));
        CHECK(brain->FeedTap(3, Value::Float(-3.0f)));
        brain->Tick();
        ++ticksInJump;
        CHECK_EQ(brain->GetActiveState(main), jumpState);
    }
    // In the air: the feet are off the ground and the hero rises.
    for (int i = 0; i < 9; ++i) {
        CHECK(brain->FeedTap(0, Value::Bool(false)));
        CHECK(brain->FeedTap(1, Value::Bool(false)));
        CHECK(brain->FeedTap(3, Value::Float(2.0f)));
        brain->Tick();
        ++ticksInJump;
        CHECK_EQ(brain->GetActiveState(main), jumpState);
    }
    // Falling with the left foot down: Landed, and Land is entered.
    int ticksToLand = 0;
    while (brain->GetActiveState(main) == jumpState && ticksToLand < 4) {
        CHECK(brain->FeedTap(0, Value::Bool(true)));
        CHECK(brain->FeedTap(2, Value::Float3(0.5f, 0, 0.25f)));
        CHECK(brain->FeedTap(3, Value::Float(-3.0f)));
        brain->Tick();
        ++ticksToLand;
    }
    CHECK(ticksInJump >= 9); // minDuration held
    CHECK(brain->GetSlot(footL) == Value::Bool(true));
    CHECK(brain->GetSlot(contactPos) == Value::Float3(0.5f, 0, 0.25f));
    // Land hands straight back to Ground (its transition has no guard);
    // its outputs were on meanwhile: the crouch layer and the foot plant
    // were written to the rig inputs the table resolved them to.
    for (int i = 0; i < 40; ++i)
        brain->Tick();
    CHECK_EQ(brain->GetActiveState(main), ground);
    CHECK(host.writes[0] > 0);
    CHECK_EQ(host.kinds[0], kHostKindFloat);
    CHECK(host.writes[1] > 0);
    CHECK_EQ(host.kinds[1], kHostKindMatrix4d);
    CHECK(host.commits > 0);

    return loaderTest::Finish("brainLoaderHero");
}
