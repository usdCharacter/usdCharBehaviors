#ifndef BRAIN_SCENE_TESTS_SCENE_TEST_SUPPORT_H
#define BRAIN_SCENE_TESTS_SCENE_TEST_SUPPORT_H

/// Shared by the brainScene tests: checks, the fixture stages and pose
/// lookups. The tests run with PXR_PLUGINPATH_NAME naming rigExec's
/// plugins and the usdBrain schema plugin (tests/CMakeLists.txt), and take
/// the fixtures directory as their first argument. Header-only.

#include "brainScene/sceneBrain.h"

#include "brainLoader/loader.h"

#include "rigExec/api/rigEvaluator.h"

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/vt/value.h>
#include <pxr/usd/usd/stage.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace sceneTest {

inline int failures = 0;

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            ++sceneTest::failures;                                           \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        }                                                                    \
    } while (0)

#define CHECK_NEAR(a, b, tolerance)                                          \
    do {                                                                     \
        const double _a = double(a);                                         \
        const double _b = double(b);                                         \
        if (!(std::fabs(_a - _b) <= (tolerance))) {                          \
            ++sceneTest::failures;                                           \
            std::printf("FAIL %s:%d: %s (%.9g) != %s (%.9g)\n", __FILE__,    \
                        __LINE__, #a, _a, #b, _b);                           \
        }                                                                    \
    } while (0)

inline int
Finish(const char *name)
{
    if (failures)
        std::printf("%s: %d check(s) FAILED\n", name, failures);
    else
        std::printf("%s: ok\n", name);
    return failures ? 1 : 0;
}

inline void
PrintDiagnostics(const std::vector<brainLoader::LoadDiagnostic> &diagnostics)
{
    for (const brainLoader::LoadDiagnostic &d : diagnostics)
        std::printf("  %s\n", brainLoader::FormatDiagnostic(d).c_str());
}

inline pxr::UsdStageRefPtr
OpenFixture(const std::string &fixtures, const std::string &name)
{
    const pxr::UsdStageRefPtr stage =
        pxr::UsdStage::Open(fixtures + "/" + name);
    if (!stage)
        std::printf("cannot open %s/%s\n", fixtures.c_str(), name.c_str());
    return stage;
}

/// A SceneBrain over the BrainRoot at \p root, printing what went wrong.
inline std::unique_ptr<brainScene::SceneBrain>
MakeScene(const pxr::UsdStageRefPtr &stage, const char *root,
          const brainScene::SceneBrainOptions &options = {})
{
    std::vector<brainLoader::LoadDiagnostic> diagnostics;
    std::unique_ptr<brainScene::SceneBrain> scene =
        brainScene::SceneBrain::Create(stage, pxr::SdfPath(root), options,
                                       &diagnostics);
    if (!scene)
        PrintDiagnostics(diagnostics);
    return scene;
}

/// The skinning delta of joint \p joint in \p pose; identity when the pose
/// does not serve it.
inline pxr::GfMatrix4d
JointMatrix(const rigExec::RigExecRigPose &pose, const char *joint)
{
    size_t index = 0;
    if (!pose.served.Find(rigExec::RigExecFrameDomain::JointMatrix,
                          pxr::SdfPath(joint), &index))
        return pxr::GfMatrix4d(1);
    return pose.served.Matrix(rigExec::RigExecFrameDomain::JointMatrix, index);
}

/// A float or double moved property of \p pose; NaN when it has none.
inline double
Moved(const rigExec::RigExecRigPose &pose, const char *property)
{
    const auto found = pose.movedProperties.find(pxr::SdfPath(property));
    if (found == pose.movedProperties.end())
        return std::nan("");
    const pxr::VtValue &v = found->second;
    if (v.IsHolding<float>())
        return double(v.UncheckedGet<float>());
    if (v.IsHolding<double>())
        return v.UncheckedGet<double>();
    return std::nan("");
}

/// The index of the machine state labelled \p label, or kNone.
inline uint32_t
StateIndex(const brain::Program &program, const std::string &label)
{
    for (uint32_t i = 0; i < program.states.size(); ++i)
        if (program.states[i].label == label)
            return i;
    return brain::kNone;
}

/// The index of the slot labelled \p label, or kNone.
inline uint32_t
SlotIndex(const brain::Program &program, const std::string &label)
{
    for (uint32_t i = 0; i < program.slots.size(); ++i)
        if (program.slots[i].label == label)
            return i;
    return brain::kNone;
}

} // namespace sceneTest

#endif
