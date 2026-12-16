#include "brainScene/authoring.h"

#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/editContext.h>
#include <pxr/usd/usd/prim.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace brainScene {

const char *
ManipCommitName(brain::ManipCommit commit)
{
    switch (commit) {
    case brain::ManipCommit::None:
        return "none";
    case brain::ManipCommit::Animation:
        return "animation";
    case brain::ManipCommit::Default:
        return "default";
    case brain::ManipCommit::Layer:
        return "layer";
    }
    return "unknown";
}

namespace {

bool
Fail(std::string *why, std::string text)
{
    if (why)
        *why = std::move(text);
    return false;
}

} // namespace

bool
CommitDragRelease(const UsdStagePtr &stage, const UsdEditTarget &target,
                  const DragRelease &release, std::string *why)
{
    if (release.commit == brain::ManipCommit::None)
        return true;
    if (release.commit == brain::ManipCommit::Layer)
        return Fail(why, "commit 'layer' is not implemented: keying a pose "
                         "into a RigExecAnimLayer needs ovRig's layer-keying "
                         "rules, which no installed usdRig library offers");
    if (!stage)
        return Fail(why, "no stage");
    if (!target.IsValid())
        return Fail(why, "no valid edit target");
    const UsdAttribute attribute = stage->GetAttributeAtPath(release.attribute);
    if (!attribute)
        return Fail(why, "no attribute <" + release.attribute.GetString() +
                             "> on the stage");
    if (release.value.IsEmpty() ||
        release.value.GetType() != attribute.GetTypeName().GetType())
        return Fail(why, "<" + release.attribute.GetString() + "> holds " +
                             attribute.GetTypeName().GetAsToken().GetString() +
                             ", the release holds " +
                             release.value.GetTypeName());
    UsdTimeCode time = UsdTimeCode::Default();
    if (release.commit == brain::ManipCommit::Animation) {
        if (release.time.IsDefault())
            return Fail(why, "an animation commit needs a time, and the "
                             "release was taken at the default time");
        time = release.time;
    }
    UsdEditContext context(stage, target);
    if (!attribute.Set(release.value, time))
        return Fail(why, "cannot author <" + release.attribute.GetString() +
                             "> in the edit target");
    return true;
}

} // namespace brainScene
