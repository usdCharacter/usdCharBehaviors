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
    { "name": "/Rig/Root_ctrl", "kind": "matrix4d" },
    { "name": "/Rig/Movers/Bend.inputs:angle", "kind": "float" }
  ],
  "opOutputs": [
    { "name": "/Rig/Foot.outputs:contact", "types": ["bool", "int", "float"] },
    { "name": "/Rig/Foot.outputs:position", "type": "float3" }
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
    CHECK_EQ(file.table.opOutputs.size(), 2u);
    CHECK(file.table.inputs[3].name == "/Rig/Root_ctrl");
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
    CHECK(WriteRigTable(again) == written);

    CHECK(Refused("[]", "not a JSON object"));
    CHECK(Refused("{", "line"));
    CHECK(Refused("{}", "\"rigTable\": 1 is missing"));
    CHECK(Refused(R"({"rigTable": 2})", "\"rigTable\": 1 is missing"));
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
    // Any other prim: the transform input named by its path.
    CHECK(resolver.FindHostInput(SdfPath("/Rig/Root_ctrl"),
                                 RigTargetHint::LocomotionRoot, &index, &kind,
                                 &why));
    CHECK(index == 3 && kind == kHostKindMatrix4d);
    // A control prim with per-avar inputs only: refused, naming them.
    CHECK(!resolver.FindHostInput(SdfPath("/Rig/Controls/Hips"),
                                  RigTargetHint::Control, &index, &kind, &why));
    CHECK(why.find("no host input named '/Rig/Controls/Hips'") !=
          std::string::npos);
    CHECK(why.find("'/Rig/Controls/Hips.avars:tx'") != std::string::npos);
    CHECK(why.find("target one of them") != std::string::npos);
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

    // --- prefix mapping ---------------------------------------------------
    // The rig referenced at /Guard/Rig on the stage, baked at /Rig.
    resolver.MapPrefix(SdfPath("/Guard/Rig"), SdfPath("/Rig"));
    resolver.MapPrefix(SdfPath("/Guard"), SdfPath("/Elsewhere"));
    CHECK(resolver.GetName(SdfPath("/Guard/Rig/Root_ctrl")) == "/Rig/Root_ctrl");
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
            // The Controls scope is a transform input, named by prim path.
            CHECK(rigexec->FindHostInput(SdfPath("/BallAsset/Rig/Controls"),
                                         RigTargetHint::Control, &index, &kind,
                                         &why));
            CHECK(kind == kHostKindMatrix4d);
            // The Move control prim is not: its inputs are per avar.
            CHECK(!rigexec->FindHostInput(SdfPath("/BallAsset/Rig/Controls/Move"),
                                          RigTargetHint::Control, &index, &kind,
                                          &why));
            CHECK(why.find("Move.avars:") != std::string::npos);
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
        std::string notRigexec = argv[0];
        CHECK(!RigexecResolver::Open(notRigexec, &error)); // this executable
    }
#else
    (void)argc;
    (void)argv;
#endif
    return loaderTest::Finish("brainLoaderResolver");
}
