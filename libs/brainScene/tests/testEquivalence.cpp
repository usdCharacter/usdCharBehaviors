// "The same authored brain runs in the DCC viewport and in a game engine":
// one brain run (a) live against the native evaluator and (b) compiled
// against the bake of the same stage and played through the USD-free reader
// path (RigHost over RigExecRuntimeReader, TapReader) with the same inputs.
//
// Required exact: the compiled programs (byte-identical .brainexec), the
// in-memory bake behind the live table and the written .rigexec (one
// file), the active state and every non-tap slot on every tick, and so the
// tick each state change happens on. Within tolerance: the joint skinning
// deltas and the tap slots. On this build both come out bit-identical
// (the native evaluator answers with the same baked op program the bake
// serializes, and the solver frames it serves are the program's float
// values widened); the tolerance, a few float ulps at the rig's scale
// (lengths of about 6 units), only allows for a float path that differs
// between the two programs on another compiler or CPU (FMA contraction).

#include "sceneTestSupport.h"

#include "brainScene/bake.h"
#include "brainScene/sceneBrain.h"

#include "brainBinary/binary.h"
#include "brainRig/rigBinding.h"
#include "brainRuntime/runtime.h"

#include "rigExec/api/rigEvaluator.h"
#include "rigExecBuiltins/builtins.h"
#include "rigExecRuntime/runtime.h"

#include <algorithm>
#include <functional>
#include <map>

using namespace sceneTest;
PXR_NAMESPACE_USING_DIRECTIVE

namespace {

constexpr double kPoseTolerance = 1e-5;

struct TickRecord {
    uint32_t state = brain::kNone;
    std::vector<brain::Value> slots;
    std::map<std::string, GfMatrix4d> joints;
};

using Inputs = std::function<brain::Value(int tick)>;

std::vector<TickRecord>
RunLive(brainScene::SceneBrain *scene, const Inputs &inputs, int ticks)
{
    std::vector<TickRecord> out;
    brain::Brain &b = scene->GetBrain();
    for (int t = 0; t < ticks; ++t) {
        b.PushInput(0, 0, inputs(t));
        scene->Step();
        TickRecord r;
        r.state = b.GetActiveState(0);
        for (uint32_t s = 0; s < scene->GetProgram().slots.size(); ++s)
            r.slots.push_back(b.GetSlot(s));
        const rigExec::RigExecRigPose &pose = scene->GetPose();
        const auto domain = rigExec::RigExecFrameDomain::JointMatrix;
        for (size_t j = 0; j < pose.served.Count(domain); ++j)
            r.joints[pose.served.Path(domain, j).GetString()] =
                pose.served.Matrix(domain, j);
        out.push_back(std::move(r));
    }
    return out;
}

std::vector<TickRecord>
RunBaked(const std::vector<uint8_t> &rigexec,
         const std::vector<uint8_t> &brainexec, const Inputs &inputs,
         int ticks)
{
    std::vector<TickRecord> out;
    std::string error;
    brain::Program program;
    CHECK(brain::ReadProgram(brainexec.data(), brainexec.size(), &program,
                             &error));
    std::unique_ptr<rigExec::RigExecRuntimeReader> reader =
        rigExec::RigExecRuntimeReader::Open(
            rigexec.data(), rigexec.size(),
            rigExec::RigExecBuiltinRegistrations(), &error);
    CHECK(reader);
    if (!reader)
        return out;
    CHECK(brain::CheckRigPin(program, *reader, &error));
    brain::RigHost host(reader.get());
    auto shared = std::make_shared<const brain::Program>(program);
    std::unique_ptr<brain::Brain> b = brain::Brain::Create(shared, &host, &error);
    std::unique_ptr<brain::TapReader> taps =
        brain::TapReader::Create(*shared, *reader, &error);
    CHECK(b && taps);
    if (!b || !taps)
        return out;
    for (int t = 0; t < ticks; ++t) {
        b->PushInput(0, 0, inputs(t));
        b->Tick();
        CHECK(reader->Execute(&error));
        taps->Visit([&](uint32_t tap, const brain::Value &value) {
            b->FeedTap(tap, value);
        });
        TickRecord r;
        r.state = b->GetActiveState(0);
        for (uint32_t s = 0; s < shared->slots.size(); ++s)
            r.slots.push_back(b->GetSlot(s));
        for (const rigExec::RigExecRuntimeJointMatrix &j :
             reader->GetJointMatrices()) {
            GfMatrix4d m;
            for (int row = 0; row < 4; ++row)
                for (int col = 0; col < 4; ++col)
                    m[row][col] = double(j.matrix[row][col]);
            r.joints[j.path] = m;
        }
        out.push_back(std::move(r));
    }
    CHECK(host.GetFailureCount() == 0);
    return out;
}

void
Compare(const char *name, const std::string &fixtures, const char *file,
        const Inputs &inputs, int ticks, size_t *stateChanges)
{
    const UsdStageRefPtr stage = OpenFixture(fixtures, file);
    std::unique_ptr<brainScene::SceneBrain> scene =
        stage ? MakeScene(stage, "/IkAsset/Brain") : nullptr;
    CHECK(scene);
    if (!scene)
        return;

    brainScene::BakeOutput baked;
    std::vector<brainLoader::LoadDiagnostic> diagnostics;
    CHECK(brainScene::BakeBrains(stage, brainScene::BakeOptions(), &baked,
                                 &diagnostics));
    PrintDiagnostics(diagnostics);
    CHECK(baked.brains.size() == 1);
    if (baked.brains.size() != 1)
        return;

    // The live compile and the compile against the bake are one program.
    std::vector<uint8_t> liveBytes;
    std::string error;
    CHECK(brain::WriteProgram(scene->GetProgram(), &liveBytes, &error));
    CHECK(liveBytes == baked.brains[0].bytes);
    CHECK(scene->GetResolver().GetBakeBytes() == baked.rigexec);

    const std::vector<TickRecord> live = RunLive(scene.get(), inputs, ticks);
    const std::vector<TickRecord> engine =
        RunBaked(baked.rigexec, baked.brains[0].bytes, inputs, ticks);
    CHECK(live.size() == engine.size());
    if (live.size() != engine.size())
        return;

    // Which slots taps fill: compared within tolerance.
    std::vector<bool> tapped(scene->GetProgram().slots.size(), false);
    for (const brain::TapDef &tap : scene->GetProgram().taps)
        tapped[tap.slot] = true;

    double worstJoint = 0, worstTap = 0;
    *stateChanges = 0;
    for (size_t t = 0; t < live.size(); ++t) {
        CHECK(live[t].state == engine[t].state);
        if (t > 0 && live[t].state != live[t - 1].state)
            ++*stateChanges;
        for (size_t s = 0; s < live[t].slots.size(); ++s) {
            const brain::Value &a = live[t].slots[s];
            const brain::Value &b = engine[t].slots[s];
            if (!tapped[s]) {
                if (!(a == b))
                    std::printf("  %s tick %zu slot %zu differs\n", name,
                                t + 1, s);
                CHECK(a == b);
                continue;
            }
            CHECK(a.type == b.type);
            for (int k = 0; k < 4; ++k)
                worstTap = std::max(worstTap, double(std::fabs(a.f[k] - b.f[k])));
        }
        CHECK(live[t].joints.size() == engine[t].joints.size());
        for (const auto &[path, m] : live[t].joints) {
            const auto found = engine[t].joints.find(path);
            CHECK(found != engine[t].joints.end());
            if (found == engine[t].joints.end())
                continue;
            for (int row = 0; row < 4; ++row)
                for (int col = 0; col < 4; ++col)
                    worstJoint = std::max(
                        worstJoint, std::fabs(m[row][col] - found->second[row][col]));
        }
    }
    std::printf("  %s: %d ticks, %zu state changes, worst joint matrix "
                "difference %.3g, worst tap slot difference %.3g\n",
                name, ticks, *stateChanges, worstJoint, worstTap);
    CHECK(worstJoint <= kPoseTolerance);
    CHECK(worstTap <= kPoseTolerance);
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc < 2) {
        std::printf("usage: brainSceneEquivalenceTest <fixtures directory>\n");
        return 2;
    }
    size_t changes = 0;
    // The effector swings in and lifts, then goes back out: Straight ->
    // Bent through the solver-frame tap.
    Compare("control prim, solver frame tap", argv[1], "ik_control_brain.usda",
            [](int t) {
                const float k = t < 30 ? float(t) / 30.0f : float(60 - t) / 30.0f;
                return brain::Value::Float3(5.85f - 2.5f * k, 1.5f * k, 0.25f * k);
            },
            60, &changes);
    CHECK(changes >= 1);
    // The avar runs down to -2.35 (the docs animation's extreme): Idle ->
    // Reached through the moved-property tap.
    Compare("avar, moved property tap", argv[1], "ik_tap_brain.usda",
            [](int t) { return brain::Value::Float(-0.05f * float(t)); }, 48,
            &changes);
    CHECK(changes >= 1);
    return Finish("brainSceneEquivalence");
}
