#ifndef BRAIN_SCENE_AUTHORING_H
#define BRAIN_SCENE_AUTHORING_H

/// The one place brainScene writes to a stage: what a released drag keeps,
/// as BrainRoot brain:manip:commit asks (spec "Direct manipulation", "On
/// release, what is kept"). Everything else in brainScene only reads the
/// stage. Every write goes to the edit target the caller passes, never to
/// the stage's current one.

#include "brainBinary/program.h"

#include <pxr/base/vt/value.h>
#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/editTarget.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usd/timeCode.h>

#include <cstdint>
#include <string>

namespace brainScene {

/// A drag that ended: what SceneBrain reports and what a commit authors.
struct DragRelease {
    /// The dragged attribute, the name of its host input.
    pxr::SdfPath attribute;
    uint32_t rigInput = 0;
    /// The last value the drag held, as the attribute's type holds it.
    pxr::VtValue value;
    brain::ManipCommit commit = brain::ManipCommit::None;
    /// The brain tick the release was taken on; 0 when the brain was
    /// paused.
    uint64_t tick = 0;
    /// The time the evaluator was showing: an Animation commit keys here.
    pxr::UsdTimeCode time = pxr::UsdTimeCode::Default();
};

const char *ManipCommitName(brain::ManipCommit commit);

/// Authors what \p release keeps into \p target of \p stage:
///   None       nothing; true.
///   Animation  \p release.value as a time sample of the attribute at
///              \p release.time (refused at the default time).
///   Default    \p release.value as the attribute's default value.
///   Layer      not done: refused with the reason. Keying a pose into a
///              RigExecAnimLayer needs the layer-keying rules ovRig keeps in
///              its own scene library (PlanLayerKey and LayeredValue in
///              ovrigScene/animLayers.cpp), which no installed usdRig
///              library offers (docs/dcc.md, "Commits").
/// The attribute must exist on the stage and the value must be of its
/// type. False with the reason, authoring nothing, otherwise. The stage's
/// own edit target is unchanged on return.
bool CommitDragRelease(const pxr::UsdStagePtr &stage,
                       const pxr::UsdEditTarget &target,
                       const DragRelease &release, std::string *why);

} // namespace brainScene

#endif
