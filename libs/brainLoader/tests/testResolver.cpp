// The rig resolvers: the rig table file format, the naming rules, prefix
// mapping, nearest-name hints, and RigexecResolver over a real .rigexec.
#include "testSupport.h"

#include "brainBinary/hostKinds.h"
#include "brainLoader/rigResolver.h"
#ifdef BRAINLOADER_HAS_RIGEXEC
#include "brainLoader/rigexecResolver.h"
#include "brainRig/rigBinding.h"
#include "rigExecRuntime/runtime.h"
#endif

PXR_NAMESPACE_USING_DIRECTIVE
using namespace brain;
using namespace brainLoader;

namespace {

const char kTable[] = R"({
  "rigTable": 1,
  "comment": "free text",
  "rigexecFormatVersion": 77,
  "registryAbiVersion": 16,
  "inputs": [
    { "name": "/Rig/Controls/Hips.avars:tx", "kind": "double" },
    { "name": "/Rig/Controls/Hips.avars:ty", "kind": "double" },
    { "name": "/Rig/Layers/Crouch.rigExec:influence", "kind": "float" },
    { "name": "/Rig/Root_ctrl.posed:space", "kind": "matrix4d" },
    { "name": "/Rig/Movers/Bend.inputs:angle", "kind": "float" }
  ],
  "opOutputs": [
    { "name": "/Rig/Foot.outputs:contact", "types": ["bool", "int", "float"] },
    { "name": "/Rig/Foot.outputs:position", "type": "float3" },
    { "name": "/Rig/Arm/Solver.out", "type": "float3" }
  ],
  "joints": [
    { "name": "/Rig/Joints/Hip" },
    { "name": "/Rig/Joints/Hip/Knee" },
    { "name": "/Rig/Joints/Hip/Knee/Ankle" },
    { "name": "/Rig/Joints/Spine" }
  ]
})";

bool
Refused(const std::string &json, const char *part)
{
    RigTableFile file;
    std::string error;
    if (ParseRigTable(json, &file, &error)) {
        std::printf("  parsed, expected a refusal naming \"%s\"\n", part);
        return false;
    }
    if (error.find(part) == std::string::npos) {
        std::printf("  expected \"%s\" in: %s\n", part, error.c_str());
        return false;
    }
    return true;
}

} // namespace

int
main(int argc, char **argv)
{
    std::string error;

    // --- the file format --------------------------------------------------
    RigTableFile file;
    CHECK(ParseRigTable(kTable, &file, &error));
    CHECK_EQ(file.table.inputs.size(), 5u);
    CHECK_EQ(file.table.opOutputs.size(), 3u);
    CHECK(file.joints == (std::vector<std::string>{
                             "/Rig/Joints/Hip", "/Rig/Joints/Hip/Knee",
                             "/Rig/Joints/Hip/Knee/Ankle", "/Rig/Joints/Spine"}));
    CHECK(file.table.inputs[3].name == "/Rig/Root_ctrl.posed:space");
    CHECK_EQ(file.table.inputs[3].hostKind, kHostKindMatrix4d);
    CHECK_EQ(file.rigexecFormatVersion, 77u);
    CHECK_EQ(file.registryAbiVersion, 16u);
    CHECK_EQ(file.opOutputTypes[0].size(), 3u);
    CHECK(file.opOutputTypes[1] == std::vector<ValueType>{ValueType::Float3});
    // Written and read back, it is the same table; written twice, the
    // same text.
    const std::string written = WriteRigTable(file);
    RigTableFile again;
    CHECK(ParseRigTable(written, &again, &error));
    CHECK(HashRigTable(again.table) == HashRigTable(file.table));
    CHECK(again.opOutputTypes == file.opOutputTypes);
    CHECK(again.joints == file.joints);
    CHECK(WriteRigTable(again) == written);

    CHECK(Refused("[]", "not a JSON object"));
    CHECK(Refused("{", "line"));
    CHECK(Refused("{}", "\"rigTable\": 1 is missing"));
    CHECK(Refused(R"({"rigTable": 2})", "\"rigTable\": 1 is missing"));
    // 2^32 + 1 once passed as version 1 (GetInt truncated it).
    CHECK(Refused(R"({"rigTable": 4294967297})", "\"rigTable\": 1 is missing"));
    // Hostile nesting once overflowed the stack in OpenUSD's JSON reader;
    // brackets inside strings do not count.
    CHECK(Refused("{\"rigTable\": 1, \"comment\": " + std::string(200000, '[') +
                      std::string(200000, ']') + "}",
                  "nested deeper than"));
    {
        RigTableFile file;
        CHECK(ParseRigTable(R"({"rigTable": 1, "comment": "[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[\"{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{"})",
                            &file, &error));
    }
    CHECK(Refused(R"({"rigTable": 1, "inputz": []})", "unknown key \"inputz\""));
    CHECK(Refused(R"({"rigTable": 1, "inputs": [{"name": "/A.b"}]})",
                  "inputs[0] has no \"kind\""));
    CHECK(Refused(R"({"rigTable": 1, "inputs": [{"name": "/A.b", "kind": "double3"}]})",
                  "not a host kind"));
    CHECK(Refused(R"({"rigTable": 1, "opOutputs": [{"name": "/A.b"}]})",
                  "has no \"type\""));
    CHECK(Refused(R"({"rigTable": 1, "opOutputs": [{"name": "/A.b", "type": "event"}]})",
                  "not one of bool"));
    CHECK(Refused(R"({"rigTable": 1, "rigexecFormatVersion": -1})",
                  "not an unsigned integer"));
    CHECK(Refused(R"({"rigTable": 1, "joints": [{"path": "/A"}]})",
                  "joints[0] has no \"name\""));
    CHECK(Refused(R"({"rigTable": 1, "joints": [{"name": "/A"}, {"name": "/A"}]})",
                  "repeats joint"));
    // A repeated key: the reader kept one value silently. At the top,
    // inside an input, and not confused by a key-like string value or by
    // the same key in two sibling objects.
    CHECK(Refused(R"({"rigTable": 1, "inputs": [], "inputs": []})",
                  "key \"inputs\" appears twice"));
    CHECK(Refused(R"({"rigTable": 1, "inputs": [{"name": "/A.b", "kind": "double", "kind": "bool"}]})",
                  "key \"kind\" appears twice"));
    CHECK(Refused("{\"rigTable\": 1,\n\"comment\": \"a\",\n\"comment\" : \"b\"}",
                  "line 3: key \"comment\""));
    {
        RigTableFile file;
        CHECK(ParseRigTable(R"({"rigTable": 1, "comment": "rigTable", "inputs": [{"name": "/A.b", "kind": "double"}, {"name": "/A.c", "kind": "double"}]})",
                            &file, &error));
        CHECK_EQ(file.table.inputs.size(), 2u);
    }
    // A repeated input or op output name: two rows for one input.
    CHECK(Refused(R"({"rigTable": 1, "inputs": [{"name": "/A.b", "kind": "double"}, {"name": "/A.b", "kind": "float"}]})",
                  "inputs[1] repeats input \"/A.b\""));
    CHECK(Refused(R"({"rigTable": 1, "opOutputs": [{"name": "/A.b", "type": "bool"}, {"name": "/A.b", "type": "float"}]})",
                  "opOutputs[1] repeats op output"));
    CHECK(!TableResolver::Open("/no/such/table.json", &error));
    CHECK(error.find("cannot open") != std::string::npos);

    // --- the naming rules -------------------------------------------------
    TableResolver resolver(file);
    const RigPin pin = resolver.GetRigPin();
    CHECK(pin.tableHash == HashRigTable(file.table) && pin.tableHash != 0);
    CHECK_EQ(pin.rigexecFormatVersion, 77u);
    uint32_t index = 99;
    uint8_t kind = 99;
    std::string why;
    // A property: the host input of that name, whatever the hint.
    CHECK(resolver.FindHostInput(SdfPath("/Rig/Controls/Hips.avars:ty"),
                                 RigTargetHint::Control, &index, &kind, &why));
    CHECK(index == 1 && kind == kHostKindDouble);
    CHECK(resolver.FindHostInput(SdfPath("/Rig/Movers/Bend.inputs:angle"),
                                 RigTargetHint::MoverInput, &index, &kind, &why));
    CHECK(index == 4 && kind == kHostKindFloat);
    // A layer prim: its rigExec:influence.
    CHECK(resolver.FindHostInput(SdfPath("/Rig/Layers/Crouch"),
                                 RigTargetHint::LayerInfluence, &index, &kind,
                                 &why));
    CHECK(index == 2 && kind == kHostKindFloat);
    // Any other prim is a control or joint: its posed:space transform.
    CHECK(resolver.FindHostInput(SdfPath("/Rig/Root_ctrl"),
                                 RigTargetHint::LocomotionRoot, &index, &kind,
                                 &why));
    CHECK(index == 3 && kind == kHostKindMatrix4d);
    CHECK(resolver.FindHostInput(SdfPath("/Rig/Root_ctrl"),
                                 RigTargetHint::IkGoal, &index, &kind, &why));
    CHECK(index == 3);
    // A control prim with per-avar inputs only: refused, naming them and
    // the per-avar route.
    CHECK(!resolver.FindHostInput(SdfPath("/Rig/Controls/Hips"),
                                  RigTargetHint::Control, &index, &kind, &why));
    CHECK(why.find("no host input named '/Rig/Controls/Hips.posed:space'") !=
          std::string::npos);
    CHECK(why.find("'/Rig/Controls/Hips.avars:tx', "
                   "'/Rig/Controls/Hips.avars:ty'") != std::string::npos);
    CHECK(why.find("2 avar host inputs") != std::string::npos);
    CHECK(why.find("a RigBinding per avar") != std::string::npos);
    CHECK(why.find("vec.break2") != std::string::npos);
    // A misspelled property: the nearest names.
    CHECK(!resolver.FindHostInput(SdfPath("/Rig/Controls/Hips.avars:tz"),
                                  RigTargetHint::HostInput, &index, &kind, &why));
    CHECK(why.find("nearest: '/Rig/Controls/Hips.avars:tx'") !=
          std::string::npos);
    // A layer without the attribute.
    CHECK(!resolver.FindHostInput(SdfPath("/Rig/Layers/Lean"),
                                  RigTargetHint::LayerInfluence, &index, &kind,
                                  &why));
    CHECK(why.find("'/Rig/Layers/Lean.rigExec:influence'") != std::string::npos);

    // Op outputs: by the tapped property's path, as the wanted type.
    ValueType type = ValueType::Quatf;
    CHECK(resolver.FindOpOutput(SdfPath("/Rig/Foot.outputs:contact"),
                                ValueType::Bool, &index, &type, &why));
    CHECK(index == 0 && type == ValueType::Bool);
    CHECK(resolver.FindOpOutput(SdfPath("/Rig/Foot.outputs:contact"),
                                ValueType::Float, &index, &type, &why));
    CHECK(index == 0 && type == ValueType::Float);
    CHECK(!resolver.FindOpOutput(SdfPath("/Rig/Foot.outputs:contact"),
                                 ValueType::Float3, &index, &type, &why));
    CHECK(index == 0); // it exists; the type is what fails
    CHECK(why.find("cannot be read as float3") != std::string::npos);
    CHECK(why.find("bool, int, float") != std::string::npos);
    CHECK(!resolver.FindOpOutput(SdfPath("/Rig/Foot.outputs:contakt"),
                                 ValueType::Bool, &index, &type, &why));
    CHECK(index == kNone);
    CHECK(why.find("nearest: '/Rig/Foot.outputs:contact'") != std::string::npos);
    // A bake that publishes "<prim>.<port>": the stage's outputs:<port>.
    CHECK(resolver.FindOpOutput(SdfPath("/Rig/Arm/Solver.outputs:out"),
                                ValueType::Float3, &index, &type, &why));
    CHECK(index == 2);

    // --- joints: parents by namespace nesting --------------------------
    CHECK_EQ(resolver.GetJoints().size(), 4u);
    uint32_t parent = 0;
    std::string jointName;
    CHECK(resolver.FindJoint(SdfPath("/Rig/Joints/Hip/Knee/Ankle"), &index,
                             &parent, &jointName, &why));
    CHECK(index == 2 && parent == 1 &&
          jointName == "/Rig/Joints/Hip/Knee/Ankle");
    CHECK(resolver.FindJoint(SdfPath("/Rig/Joints/Hip"), &index, &parent,
                             &jointName, &why));
    CHECK(index == 0 && parent == kNone);
    CHECK(resolver.FindJoint(SdfPath("/Rig/Joints/Spine"), &index, &parent,
                             &jointName, &why));
    CHECK(index == 3 && parent == kNone); // "/Rig/Joints/Hip" is no prefix
    CHECK(!resolver.FindJoint(SdfPath("/Rig/Joints/Hip/Knea"), &index,
                              &parent, &jointName, &why));
    CHECK(why.find("nearest: '/Rig/Joints/Hip/Knee'") != std::string::npos);
    CHECK(NamedRigResolver::JointsFromNames({"/A/B", "/A", "/A/BC"})[2].parent ==
          1u);

    // --- prefix mapping ---------------------------------------------------
    // The rig referenced at /Guard/Rig on the stage, baked at /Rig.
    resolver.MapPrefix(SdfPath("/Guard/Rig"), SdfPath("/Rig"));
    resolver.MapPrefix(SdfPath("/Guard"), SdfPath("/Elsewhere"));
    CHECK(resolver.GetName(SdfPath("/Guard/Rig/Root_ctrl")) == "/Rig/Root_ctrl");
    CHECK(resolver.FindHostInput(SdfPath("/Guard/Rig/Root_ctrl"),
                                 RigTargetHint::Control, &index, &kind, &why));
    CHECK(index == 3);
    CHECK(resolver.GetName(SdfPath("/Guard/Prop.x")) == "/Elsewhere/Prop.x");
    CHECK(resolver.GetName(SdfPath("/Other/Rig")) == "/Other/Rig");
    CHECK(resolver.FindHostInput(SdfPath("/Guard/Rig/Controls/Hips.avars:tx"),
                                 RigTargetHint::HostInput, &index, &kind, &why));
    CHECK(index == 0);
    CHECK(resolver.FindOpOutput(SdfPath("/Guard/Rig/Foot.outputs:position"),
                                ValueType::Float3, &index, &type, &why));
    CHECK(index == 1);

    // --- an empty table ---------------------------------------------------
    TableResolver empty{RigTableFile()};
    CHECK(empty.GetRigPin().tableHash != 0); // never the "no rig" pin
    CHECK(!empty.FindHostInput(SdfPath("/A.b"), RigTargetHint::HostInput, &index,
                               &kind, &why));
    CHECK(why.find("no host inputs at all") != std::string::npos);
    CHECK(!empty.FindOpOutput(SdfPath("/A.b"), ValueType::Bool, &index, &type,
                              &why));
    CHECK(why.find("publishes no op outputs") != std::string::npos);
    CHECK(!empty.FindJoint(SdfPath("/A"), &index, &parent, &jointName, &why));
    CHECK(why.find("no joint table") != std::string::npos);

    CHECK(NearestNames("/A/B", {"/A/B.x", "/A/Bc", "/A/B/C", "/Z"}, 5) ==
          (std::vector<std::string>{"/A/B.x", "/A/B/C"}));
    CHECK(NearestNames("abc", {"xyz", "abd", "abc1"}, 1) ==
          std::vector<std::string>{"abd"});

#ifdef BRAINLOADER_HAS_RIGEXEC
    // --- a real .rigexec ---------------------------------------------------
    if (argc > 1) {
        std::unique_ptr<RigexecResolver> rigexec =
            RigexecResolver::Open(argv[1], &error);
        if (!rigexec)
            std::printf("%s\n", error.c_str());
        CHECK(rigexec);
        if (rigexec) {
            const rigExec::RigExecRuntimeReader &reader = rigexec->GetReader();
            CHECK_EQ(rigexec->GetRigTable().inputs.size(),
                     reader.GetHostInputCount());
            CHECK(rigexec->GetRigPin().tableHash ==
                  MakeRigPin(MakeRigTable(reader)).tableHash);
            size_t tx = 0;
            CHECK(reader.FindHostInput("/BallAsset/Rig/Controls/Move.avars:tx",
                                       &tx));
            CHECK(rigexec->FindHostInput(
                SdfPath("/BallAsset/Rig/Controls/Move.avars:tx"),
                RigTargetHint::HostInput, &index, &kind, &why));
            CHECK(index == tx && kind == kHostKindDouble);
            // A mover's input property is a host input too.
            CHECK(rigexec->FindHostInput(
                SdfPath("/BallAsset/Rig/Movers/RollFromTravelX.inputs:value"),
                RigTargetHint::MoverInput, &index, &kind, &why));
            CHECK(kind == kHostKindFloat);
            // The Move control prim is its posed:space transform input.
            size_t posed = 0;
            CHECK(reader.FindHostInput(
                "/BallAsset/Rig/Controls/Move.posed:space", &posed));
            CHECK(rigexec->FindHostInput(SdfPath("/BallAsset/Rig/Controls/Move"),
                                         RigTargetHint::Control, &index, &kind,
                                         &why));
            CHECK(index == posed && kind == kHostKindMatrix4d);
            // The Controls scope's prim-path transform input is anchored
            // to the asset root and moves no control: refused, saying so.
            CHECK(!rigexec->FindHostInput(SdfPath("/BallAsset/Rig/Controls"),
                                          RigTargetHint::Control, &index, &kind,
                                          &why));
            CHECK(why.find("anchored to the asset root") != std::string::npos);
            // The rig's joints, in pose matrix order.
            CHECK_EQ(rigexec->GetJoints().size(),
                     reader.GetJointRestMatrices().size());
            // The same rig under another prim path on the stage.
            rigexec->MapPrefix(SdfPath("/World/Ball"), SdfPath("/BallAsset"));
            CHECK(rigexec->FindHostInput(
                SdfPath("/World/Ball/Rig/Controls/Move.avars:tx"),
                RigTargetHint::HostInput, &index, &kind, &why));
            CHECK(index == tx);
            // No bake publishes op outputs yet; the reason says so.
            CHECK(!rigexec->FindOpOutput(
                SdfPath("/BallAsset/Rig/Movers/RollFromTravelX.outputs:value"),
                ValueType::Float, &index, &type, &why));
            CHECK(index == kNone);
            CHECK(why.find("the rig publishes no op outputs") !=
                  std::string::npos);
            CHECK(why.find("Taps in the bake") != std::string::npos);
            // Its tables as a rig table file resolve the same way.
            const RigTableFile dumped = rigexec->MakeRigTableFile();
            CHECK(HashRigTable(dumped.table) == rigexec->GetRigPin().tableHash);
            RigTableFile reread;
            CHECK(ParseRigTable(WriteRigTable(dumped), &reread, &error));
            TableResolver fromDump(reread);
            CHECK(fromDump.GetRigPin().tableHash ==
                  rigexec->GetRigPin().tableHash);
            CHECK(fromDump.GetRigPin().rigexecFormatVersion ==
                  rigexec->GetRigPin().rigexecFormatVersion);
        }
        CHECK(!RigexecResolver::Open("/no/such/file.rigexec", &error));
        // The two-bone IK rig with two published op outputs (a bake with
        // rigExec:bake:opOutputs): "<prim>.<port>" names, matched to the
        // stage's outputs:<port> properties.
        if (argc > 2) {
            std::unique_ptr<RigexecResolver> ik =
                RigexecResolver::Open(argv[2], &error);
            CHECK(ik);
            if (ik) {
                CHECK(ik->FindOpOutput(
                    SdfPath("/IkAsset/Rig/Solvers/ArmIK.outputs:out"),
                    ValueType::Float3, &index, &type, &why));
                CHECK(index == 0);
                CHECK(ik->FindOpOutput(
                    SdfPath("/IkAsset/Rig/Movers/Signals/HandReach.outputs:out"),
                    ValueType::Float, &index, &type, &why));
                CHECK(index == 1);
                CHECK(!ik->FindOpOutput(
                    SdfPath("/IkAsset/Rig/Movers/Signals/HandReach.outputs:out"),
                    ValueType::Bool, &index, &type, &why));
                CHECK(index == 1); // it exists; std:Float is not a bool
                // The effector control's posed:space; the elbow joint's
                // parent is the shoulder.
                CHECK(ik->FindHostInput(
                    SdfPath("/IkAsset/Rig/Controls/HandIK"),
                    RigTargetHint::IkGoal, &index, &kind, &why));
                CHECK(ik->GetRigTable().inputs[index].name ==
                      "/IkAsset/Rig/Controls/HandIK.posed:space");
                CHECK(ik->FindJoint(SdfPath("/IkAsset/Rig/Joints/Shoulder/Elbow"),
                                    &index, &parent, &jointName, &why));
                CHECK(index == 1 && parent == 0);
            }
        }
        std::string notRigexec = argv[0];
        CHECK(!RigexecResolver::Open(notRigexec, &error)); // this executable
    }
#else
    (void)argc;
    (void)argv;
#endif
    return loaderTest::Finish("brainLoaderResolver");
}
