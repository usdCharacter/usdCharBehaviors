// The spec's worked example: a player character that jumps and lands.

#include "testUtil.h"

#include "brainBinary/hostKinds.h"

using namespace braintest;

namespace {

bool
IsConst(const Ref &r, const Value &v)
{
    return r.kind == RefKind::Const && r.constant == v;
}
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

} // namespace

int
main()
{
    Builder b;
    b.d.label = "Hero";
    b.d.tickRate = 60;
    b.d.seed = 42;
    b.d.rig.rigexecFormatVersion = 3;
    b.d.rig.registryAbiVersion = 7;
    b.d.rig.tableHash = 0x1234abcdull;
    b.d.rigInputCount = 2;    // 0: crouch layer weight, 1: left foot IK goal
    b.d.rigOpOutputCount = 2; // 0, 1: foot contacts

    const uint32_t player = b.Source("Player", SourceKind::Player, 10);
    const uint32_t ai = b.Source("Ai", SourceKind::Ai, 0);

    const uint32_t move = b.Slot("move", ValueType::Float2);
    const uint32_t jump = b.Slot("jump", ValueType::Bool);
    const uint32_t footL = b.Slot("footL:contact", ValueType::Bool);
    const uint32_t footR = b.Slot("footR:contact", ValueType::Bool);
    const uint32_t vspeed = b.Slot("verticalSpeed", ValueType::Float);
    const uint32_t contactPos = b.Slot("footL:contactPos", ValueType::Float3);
    // Unauthored initial on a non-float slot: SlotDesc's default Value.
    b.d.slots[jump].initial = Value();

    const uint32_t chMove = b.Channel("Move", ValueType::Float2, move);
    b.d.channels[chMove].semantic = ChannelSemantic::Move;
    b.d.channels[chMove].hasRange = true;
    b.d.channels[chMove].rangeMin = -1;
    b.d.channels[chMove].rangeMax = 1;
    const uint32_t chJump = b.Channel("Jump", ValueType::Event, jump);
    b.d.channels[chJump].semantic = ChannelSemantic::Action;

    const uint32_t tapL = b.Tap("FootContactL", 0, ValueType::Bool, footL);
    const uint32_t tapR = b.Tap("FootContactR", 1, ValueType::Bool, footR);

    const uint32_t falling =
        b.Node("Falling", "compare.less",
               {DescRef::Slot(vspeed), DescRef::Const(Value::Float(0))});
    const uint32_t landed =
        b.Node("Landed", "bool.and",
               {DescRef::Slot(footL), DescRef::Node(falling, 0)});

    const uint32_t crouch = b.LayerDrive("CrouchLayer", 0, kHostKindDouble, 0.6);
    b.d.outputs[crouch].fadeTime = 0.08;
    const uint32_t plant = b.RigBinding("PlantFootL", DescRef::Slot(contactPos),
                                        1, kHostKindVec3d);
    b.d.outputs[plant].targetKind = TargetKind::IkGoal;
    b.d.outputs[plant].space = Space::World;
    const uint32_t loco = b.Locomotion("Move", DescRef::Slot(move));
    b.d.outputs[loco].mode = LocomotionMode::Capsule;

    const uint32_t main = b.Machine("Main");
    const uint32_t ground = b.State("Ground", main);
    const uint32_t jumpState = b.State("Jump", main);
    const uint32_t land = b.State("Land", main);
    b.d.states[jumpState].minDuration = 0.15;
    b.d.states[land].onEnter = {crouch, plant};

    const uint32_t toJump = b.Transition("ToJump", ground, jumpState,
                                         DescRef::Slot(jump));
    b.d.transitions[toJump].mode = BlendMode::Inertialize;
    b.d.transitions[toJump].blendTime = 0.1;
    const uint32_t toLand = b.Transition("ToLand", jumpState, land,
                                         DescRef::Node(landed, 0));
    const uint32_t toGround = b.Transition("ToGround", land, ground);
    b.d.transitions[toGround].blendTime = 0.25;

    Program p;
    std::vector<Diagnostic> diags;
    const bool ok = Compile(b.d, &p, &diags);
    CHECK(ok);
    // One warning: ToJump blends by inertialization and the example binds
    // no RigExecInertialize op, so the switch is instant.
    if (diags.size() != 1)
        PrintDiagnostics(diags);
    CHECK(diags.size() == 1 && diags[0].code == "no-inertializer" &&
          diags[0].severity == Diagnostic::Severity::Warning);
    if (!ok)
        return Finish("brainCompileExample");

    std::string why;
    CHECK(ValidateProgram(p, &why));
    if (!why.empty())
        std::printf("ValidateProgram: %s\n", why.c_str());

    // Header.
    CHECK_EQ(p.formatVersion, kBrainFormatVersion);
    CHECK(p.tickRate == 60.0);
    CHECK_EQ(p.seed, 42u);
    CHECK_EQ(p.rig.rigexecFormatVersion, 3u);
    CHECK_EQ(p.rig.registryAbiVersion, 7u);
    CHECK(p.rig.tableHash == 0x1234abcdull);
    CHECK_EQ(p.entryMachine, main);
    CHECK_EQ(p.manipReleaseBlendTicks, 12u); // 0.2 s
    CHECK_EQ(p.manipHeldSlot, kNone);

    // Slots.
    CHECK_EQ(p.slots.size(), 6u);
    CHECK(p.slots[move].label == "move" && p.slots[move].type == ValueType::Float2);
    CHECK(p.slots[move].initial == Value::Zero(ValueType::Float2));
    CHECK(p.slots[jump].type == ValueType::Bool);
    CHECK(p.slots[jump].initial == Value::Bool(false));
    CHECK(p.slots[contactPos].initial == Value::Zero(ValueType::Float3));
    CHECK(p.slots[vspeed].merge == MergeRule::None);

    // Sources.
    CHECK_EQ(p.sources.size(), 2u);
    CHECK(p.sources[player].label == "Player" && p.sources[player].priority == 10);
    CHECK(p.sources[player].kind == SourceKind::Player);
    CHECK(p.sources[ai].label == "Ai" && p.sources[ai].priority == 0);
    CHECK(p.sources[ai].kind == SourceKind::Ai);
    CHECK(p.sources[ai].enabled && !p.sources[ai].upstream);

    // Channels.
    CHECK_EQ(p.channels.size(), 2u);
    CHECK(p.channels[chMove].type == ValueType::Float2);
    CHECK(p.channels[chMove].direction == ChannelDirection::In);
    CHECK(p.channels[chMove].semantic == ChannelSemantic::Move);
    CHECK_EQ(p.channels[chMove].slot, move);
    CHECK(p.channels[chMove].hasRange);
    CHECK(p.channels[chMove].rangeMin == -1.0f && p.channels[chMove].rangeMax == 1.0f);
    CHECK(p.channels[chMove].defaultValue == Value::Zero(ValueType::Float2));
    CHECK(p.channels[chJump].type == ValueType::Event);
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
    CHECK_EQ(p.ops[0].firstState, 0u);
    CHECK_EQ(p.ops[1].firstState, 0u);
    CHECK_EQ(p.opStateWords, 0u);
    CHECK_EQ(p.ops[0].inputs.size(), 2u);
    CHECK(IsSlot(p.ops[0].inputs[0], vspeed));
    CHECK(IsConst(p.ops[0].inputs[1], Value::Float(0)));
    CHECK_EQ(p.ops[1].inputs.size(), 2u);
    CHECK(IsSlot(p.ops[1].inputs[0], footL));
    CHECK(IsWire(p.ops[1].inputs[1], 0));
    CHECK_EQ(p.wires.size(), 2u);
    CHECK(p.wires[0] == ValueType::Bool && p.wires[1] == ValueType::Bool);
    CHECK(p.slotWrites.empty());

    // Machine and states.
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
    CHECK_EQ(p.states[ground].minTicks, 0u);
    CHECK_EQ(p.states[jumpState].minTicks, 9u); // 0.15 s
    CHECK_EQ(p.states[land].minTicks, 0u);
    CHECK(p.states[ground].onEnter.empty());
    CHECK(p.states[land].onEnter == (std::vector<uint32_t>{crouch, plant}));
    CHECK(p.states[ground].transitions == (std::vector<uint32_t>{toJump}));
    CHECK(p.states[jumpState].transitions == (std::vector<uint32_t>{toLand}));
    CHECK(p.states[land].transitions == (std::vector<uint32_t>{toGround}));

    // Transitions.
    CHECK_EQ(p.transitions.size(), 3u);
    CHECK(p.transitions[toJump].label == "ToJump");
    CHECK_EQ(p.transitions[toJump].to, jumpState);
    CHECK(IsSlot(p.transitions[toJump].guard, jump));
    CHECK(p.transitions[toJump].mode == BlendMode::Inertialize);
    CHECK_EQ(p.transitions[toJump].blendTicks, 6u); // 0.1 s
    CHECK(p.transitions[toJump].curve == BlendCurve::Smoothstep);
    CHECK(p.transitions[toJump].interruptible);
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
    CHECK_EQ(oc.rigInput, 0u);
    CHECK_EQ(oc.hostKind, kHostKindDouble);
    CHECK(oc.rangeMin == 0.0f && oc.rangeMax == 1.0f);
    const OutputDef &op = p.outputs[plant];
    CHECK(op.kind == OutputKind::RigBinding && op.label == "PlantFootL");
    CHECK(!op.always);
    CHECK(IsSlot(op.source, contactPos));
    CHECK_EQ(op.rigInput, 1u);
    CHECK_EQ(op.hostKind, kHostKindVec3d);
    CHECK(op.targetKind == TargetKind::IkGoal);
    CHECK(op.space == Space::World);
    CHECK(op.weight.kind == RefKind::None);
    CHECK(op.smoothing == 0.0f && !op.holdOnExit);
    const OutputDef &ol = p.outputs[loco];
    CHECK(ol.kind == OutputKind::Locomotion && ol.label == "Move");
    CHECK(ol.always);
    CHECK(ol.mode == LocomotionMode::Capsule);
    CHECK(IsSlot(ol.move, move));
    CHECK_EQ(ol.rootInput, kNone);
    CHECK(ol.maxSpeed == 5.0f && ol.maxAccel == 10.0f && ol.turnRate == 540.0f);
    CHECK(ol.deterministic);

    // Taps.
    CHECK_EQ(p.taps.size(), 2u);
    CHECK(p.taps[tapL].label == "FootContactL");
    CHECK_EQ(p.taps[tapL].rigOpOutput, 0u);
    CHECK_EQ(p.taps[tapL].slot, footL);
    CHECK(p.taps[tapL].reduce == TapReduce::Latest);
    CHECK(p.taps[tapL].confidence == 1.0f);
    CHECK_EQ(p.taps[tapR].rigOpOutput, 1u);
    CHECK_EQ(p.taps[tapR].slot, footR);
    CHECK(p.sensors.empty() && p.goals.empty());

    // Compiling again gives an equal program.
    Program again;
    CHECK(Compile(b.d, &again, nullptr));
    std::string where;
    CHECK(SamePrograms(p, again, &where));
    if (!where.empty())
        std::printf("programs differ in %s\n", where.c_str());

    return Finish("brainCompileExample");
}
