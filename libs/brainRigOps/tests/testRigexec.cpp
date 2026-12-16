// How far the ops get inside a .rigexec without USD. The fixture is
// usdRig's rolling ball as its bake wrote it; this test adds op nodes of
// this library to the file through the wire API (RigExecFormatOpen,
// RigExecFormatWrite) and opens the result with RigExecRuntimeReader.
//
// What works: the file stays valid, the reader finds brain:AvarMask and
// brain:Inertialize by their manifest names in the registry, accepts the
// nodes with their constant and node-fed inputs, and publishes their
// outputs under their names with the right types.
//
// What does not, and why. Each is asserted below as it stands today, so
// a usdRig that lifts one fails this test and says so:
//  - The nodes do not run. A .rigexec runs a node as a step of its step
//    graph (File.steps, with the clustering and cone tables over them),
//    which the bake builds from the rig; a node no step names is opened
//    and never executed, and its published output holds no value.
//  - brain:ClipPlayer and brain:BlendSpace are refused at Open: their
//    value outputs take their size from the rig description
//    (RigExecOutputBound::Host), and the .rigexec has no field for it.
//  - A host input cannot feed an op input: an input is another node's
//    output, a constant, or a lookup of a value of the baked rig, and a
//    lookup belongs to the node the bake made it for. Nothing says "host
//    input N", so a brain cannot drive these ops through RigHost in a
//    .rigexec until the bake emits them.
// The ops do run in a compiled rigExec program, driven by a brain:
// testOps.cpp.
#include "brainRigOps/ops.h"

#include "rigExecBinary/format.h"
#include "rigExecBuiltins/builtins.h"
#include "rigExecRuntime/runtime.h"
#include "rigExecStdTypes/array.h"
#include "rigExecStdTypes/stdTypes.h"

#include "rigOpsTestSupport.h"

#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

using namespace rigExec;
using Doubles = rigExecStd::RigExecArray<double>;

namespace {

/// The file's index of a registered op or type, added to its manifest
/// when the file does not list it yet.
uint32_t
ManifestIndex(std::vector<std::unique_ptr<fb::RigExecWireManifestEntry>> *list,
              const char *nameSpace, const char *name, uint32_t version)
{
    for (size_t i = 0; i < list->size(); ++i)
        if ((*list)[i]->nameSpace == nameSpace && (*list)[i]->name == name)
            return uint32_t(i);
    auto entry = std::make_unique<fb::RigExecWireManifestEntry>();
    entry->nameSpace = nameSpace;
    entry->name = name;
    entry->version = version;
    list->push_back(std::move(entry));
    return uint32_t(list->size() - 1);
}

uint32_t
OpIndex(fb::RigExecWireFile *file, const RigExecOpHandle &op)
{
    const RigExecOpDesc &desc = *RigExecRegistry::Get().Op(op).desc;
    return ManifestIndex(&file->manifest->coreOps, desc.nameSpace, desc.name,
                         desc.version);
}

uint32_t
TypeIndex(fb::RigExecWireFile *file, const RigExecTypeHandle &type)
{
    const RigExecTypeDesc &desc = *RigExecRegistry::Get().Type(type).desc;
    return ManifestIndex(&file->manifest->coreTypes, desc.nameSpace, desc.name,
                         desc.major);
}

std::unique_ptr<fb::RigExecWireOpNodeInput>
Constant(const RigExecPortHandle &port, const void *data, size_t size)
{
    auto input = std::make_unique<fb::RigExecWireOpNodeInput>();
    input->port = port.Index();
    input->host = 3; // a constant
    input->constant.resize(size);
    std::memcpy(input->constant.data(), data, size);
    return input;
}

std::unique_ptr<fb::RigExecWireOpNodeInput>
FromNode(const RigExecPortHandle &port, uint32_t node, const RigExecPortHandle &output)
{
    auto input = std::make_unique<fb::RigExecWireOpNodeInput>();
    input->port = port.Index();
    input->node = int32_t(node);
    input->output = output.Index();
    return input;
}

void
Publish(fb::RigExecWireFile *file, uint32_t node, const RigExecPortHandle &port,
        const RigExecTypeHandle &type, const char *name)
{
    auto output = std::make_unique<fb::RigExecWireOpGraphOutput>();
    output->node = node;
    output->port = port.Index();
    output->type = TypeIndex(file, type);
    output->name = name;
    file->opGraph->outputs.push_back(std::move(output));
}

std::unique_ptr<fb::RigExecWireFile>
OpenWire(const std::vector<uint8_t> &bytes)
{
    std::unique_ptr<fb::RigExecWireFile> file;
    std::string error;
    if (!RigExecFormatOpen(bytes.data(), bytes.size(), &file, &error))
        std::printf("RigExecFormatOpen: %s\n", error.c_str());
    return file;
}

/// brain:AvarMask and brain:Inertialize inside the baked file: opened,
/// published, not run.
void
TestOpensInReader(const std::vector<uint8_t> &fixture)
{
    auto file = OpenWire(fixture);
    CHECK(file && file->opGraph && file->manifest);
    if (!file || !file->opGraph || !file->manifest)
        return;
    fb::RigExecWireOpGraph &graph = *file->opGraph;
    const size_t bakedNodes = graph.nodes.size();

    // mask = AvarMask(base {1, 2, 3}, layer {5, 2, -1}, mask {1, 1, 0.5},
    //                 weight 0.5) = {3, 2, 2}
    const double base[] = {1, 2, 3}, layer[] = {5, 2, -1}, weights[] = {1, 1, 0.5};
    const double half = 0.5;
    auto mask = std::make_unique<fb::RigExecWireOpNode>();
    mask->op = OpIndex(file.get(), brainRigOps::AvarMaskOp());
    mask->inputs.push_back(Constant(brainRigOps::AvarMaskBase(), base, sizeof(base)));
    mask->inputs.push_back(Constant(brainRigOps::AvarMaskLayer(), layer, sizeof(layer)));
    mask->inputs.push_back(Constant(brainRigOps::AvarMaskMask(), weights, sizeof(weights)));
    mask->inputs.push_back(Constant(brainRigOps::AvarMaskWeight(), &half, sizeof(half)));
    graph.nodes.push_back(std::move(mask));
    const uint32_t maskNode = uint32_t(graph.nodes.size() - 1);

    // inert = Inertialize(in = mask.out, trigger 0, duration 0.2,
    //                     deltaTime 1/60): no pulse, so it passes through.
    const int32_t trigger = 0;
    const double duration = 0.2, deltaTime = 1.0 / 60;
    auto inert = std::make_unique<fb::RigExecWireOpNode>();
    inert->op = OpIndex(file.get(), brainRigOps::InertializeOp());
    inert->inputs.push_back(FromNode(brainRigOps::InertializeIn(), maskNode,
                                     brainRigOps::AvarMaskOut()));
    inert->inputs.push_back(
        Constant(brainRigOps::InertializeTrigger(), &trigger, sizeof(trigger)));
    inert->inputs.push_back(
        Constant(brainRigOps::InertializeDuration(), &duration, sizeof(duration)));
    inert->inputs.push_back(
        Constant(brainRigOps::InertializeDeltaTime(), &deltaTime, sizeof(deltaTime)));
    graph.nodes.push_back(std::move(inert));
    const uint32_t inertNode = uint32_t(graph.nodes.size() - 1);

    Publish(file.get(), maskNode, brainRigOps::AvarMaskOut(),
            rigExecStd::DoubleArray(), "brainMasked");
    Publish(file.get(), inertNode, brainRigOps::InertializeOut(),
            rigExecStd::DoubleArray(), "brainSmoothed");

    std::vector<uint8_t> bytes;
    std::string error;
    const bool written = RigExecFormatWrite(*file, &bytes, &error);
    if (!written)
        std::printf("RigExecFormatWrite: %s\n", error.c_str());
    CHECK(written);
    if (!written)
        return;
    auto reader = RigExecRuntimeReader::Open(bytes.data(), bytes.size(),
                                             RigExecBuiltinRegistrations(), &error);
    if (!reader)
        std::printf("RigExecRuntimeReader::Open: %s\n", error.c_str());
    CHECK(reader);
    if (!reader)
        return;
    CHECK(reader->GetOpOutputCount() == 2);
    size_t masked = 99, smoothed = 99;
    CHECK(reader->FindOpOutput("brainMasked", &masked));
    CHECK(reader->FindOpOutput("brainSmoothed", &smoothed));
    for (int pass = 0; pass < 3; ++pass) {
        const bool ok = reader->Execute(&error);
        if (!ok)
            std::printf("Execute: %s\n", error.c_str());
        CHECK(ok);
        for (size_t index : {masked, smoothed}) {
            RigExecRuntimeOpOutput output;
            CHECK(reader->GetOpOutput(index, &output) && output.value);
            CHECK(output.type == rigExecStd::DoubleArray().Index());
            if (!output.value)
                continue;
            // No step runs the node, so the output is there and empty. A
            // reader that ran it would give {3, 2, 2} here.
            const Doubles &values = *static_cast<const Doubles *>(output.value);
            if (values.Size() != 0) {
                ++rigOpsTest::failures;
                std::printf("FAIL: output %zu holds %zu values: the reader now "
                            "runs op nodes no step names; assert {3, 2, 2} "
                            "here and update docs/rigexec-additions.md\n",
                            index, values.Size());
            }
        }
    }
    // The rig itself still plays: the nodes the bake made are untouched.
    CHECK(reader->GetJointPoseMatrices().size() == 4);
    CHECK(bakedNodes > 0);
}

/// What the wire format cannot carry yet.
void
TestWhatBlocks(const std::vector<uint8_t> &fixture)
{
    std::string error;
    // 1. A ClipPlayer: accepted by the format and found in the registry,
    //    refused for its output bound.
    {
        auto file = OpenWire(fixture);
        CHECK(file);
        if (!file)
            return;
        brainRigOps::ClipPlayerPayload payload;
        payload.clip.length = 1;
        payload.clip.AddCurve({0, 1}, {0, 1});
        const RigExecRegisteredOp &op =
            RigExecRegistry::Get().Op(brainRigOps::ClipPlayerOp());
        auto node = std::make_unique<fb::RigExecWireOpNode>();
        node->op = OpIndex(file.get(), brainRigOps::ClipPlayerOp());
        op.desc->payload.encode(&payload, node->payload);
        const double time = 0.25;
        node->inputs.push_back(
            Constant(brainRigOps::ClipPlayerTime(), &time, sizeof(time)));
        file->opGraph->nodes.push_back(std::move(node));
        const uint32_t index = uint32_t(file->opGraph->nodes.size() - 1);
        Publish(file.get(), index, brainRigOps::ClipPlayerWeightOut(),
                rigExecStd::DoubleType(), "brainClipWeight");
        std::vector<uint8_t> bytes;
        CHECK(RigExecFormatWrite(*file, &bytes, &error));
        error.clear();
        auto reader = RigExecRuntimeReader::Open(
            bytes.data(), bytes.size(), RigExecBuiltinRegistrations(), &error);
        CHECK(!reader);
        // Past the manifest (the op was found) and stopped at the bound.
        if (error.find("brain:ClipPlayer") == std::string::npos ||
            error.find("needs a bound from the description") == std::string::npos) {
            ++rigOpsTest::failures;
            std::printf("FAIL: a ClipPlayer node was refused otherwise than "
                        "expected, or accepted: '%s'\n",
                        error.c_str());
        }
    }
    // 2. An op input fed by what the host sets: the only host-driven
    //    feeds are the bake's lookups, and a lookup cannot be shared with
    //    a node the bake did not make it for.
    {
        auto file = OpenWire(fixture);
        CHECK(file);
        if (!file)
            return;
        fb::RigExecWireOpGraph &graph = *file->opGraph;
        // The first lookup-fed input of the file.
        const fb::RigExecWireOpNodeInput *lookup = nullptr;
        for (const auto &node : graph.nodes) {
            for (const auto &input : node->inputs)
                if (input->host == 4 && !lookup)
                    lookup = input.get();
        }
        CHECK(lookup);
        if (!lookup)
            return;
        auto mask = std::make_unique<fb::RigExecWireOpNode>();
        mask->op = OpIndex(file.get(), brainRigOps::AvarMaskOp());
        const double base[] = {1}, layer[] = {2};
        mask->inputs.push_back(Constant(brainRigOps::AvarMaskBase(), base, sizeof(base)));
        mask->inputs.push_back(
            Constant(brainRigOps::AvarMaskLayer(), layer, sizeof(layer)));
        auto weight = std::make_unique<fb::RigExecWireOpNodeInput>(*lookup);
        weight->port = brainRigOps::AvarMaskWeight().Index();
        mask->inputs.push_back(std::move(weight));
        graph.nodes.push_back(std::move(mask));
        std::vector<uint8_t> bytes;
        error.clear();
        const bool written = RigExecFormatWrite(*file, &bytes, &error);
        bool refused = !written;
        if (written) {
            auto reader = RigExecRuntimeReader::Open(
                bytes.data(), bytes.size(), RigExecBuiltinRegistrations(), &error);
            refused = !reader;
        }
        if (!refused || error.find("lookup") == std::string::npos) {
            ++rigOpsTest::failures;
            std::printf("FAIL: a lookup shared with a new node was accepted, "
                        "or refused otherwise than expected: '%s'\n",
                        error.c_str());
        }
    }
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc != 2) {
        std::printf("expected the tutorial_rolling_ball.rigexec fixture\n");
        return 2;
    }
    std::ifstream stream(argv[1], std::ios::binary);
    const std::vector<uint8_t> fixture{std::istreambuf_iterator<char>(stream), {}};
    CHECK(!fixture.empty());
    RigExecRegistryInit more;
    more.opLibraries.push_back(brainRigOps::BrainRigOpsLibrary());
    std::string error;
    const bool registry = RigExecEnsureBuiltinRegistry(&error, &more);
    if (!registry)
        std::printf("registry: %s\n", error.c_str());
    CHECK(registry);
    if (registry && !fixture.empty()) {
        TestOpensInReader(fixture);
        TestWhatBlocks(fixture);
    }
    return rigOpsTest::Finish("brainRigOpsRigexec");
}
