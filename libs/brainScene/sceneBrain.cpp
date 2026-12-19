#include "brainScene/sceneBrain.h"

#include "brainBinary/hostKinds.h"
#include "brainLoader/schemaTokens.h"

#include "rigExec/api/evaluationObserver.h"
#include "rigExec/api/rigEvaluator.h"
#include "rigExec/api/rigEvaluatorHostInputs.h"
#include "rigExec/internal/valueAddress.h"
#include "rigExecRuntime/runtime.h"

#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/relationship.h>

#include <utility>

PXR_NAMESPACE_USING_DIRECTIVE

namespace brainScene {

using brainLoader::LoadDiagnostic;
using brainLoader::Severity;

namespace {

void
Report(std::vector<LoadDiagnostic> *diagnostics, const std::string &code,
       const SdfPath &path, const std::string &message)
{
    if (!diagnostics)
        return;
    LoadDiagnostic d;
    d.severity = Severity::Error;
    d.code = code;
    d.path = path;
    d.message = message;
    diagnostics->push_back(std::move(d));
}

bool
Fail(std::string *why, std::string text)
{
    if (why)
        *why = std::move(text);
    return false;
}

} // namespace

/// The brain's host: rig writes to the evaluator's host inputs (RigHost),
/// drag releases also to the SceneBrain.
class SceneBrain::_Host : public brain::RigHost {
public:
    _Host(rigExec::RigExecHostInputs *inputs, brain::Host *other,
          SceneBrain *owner)
        : brain::RigHost(inputs, other), _owner(owner)
    {
    }

    void OnDragReleased(uint32_t rigInput, const brain::Value &value,
                        brain::ManipCommit commit) override
    {
        _owner->_OnReleased(rigInput, value, commit);
        brain::RigHost::OnDragReleased(rigInput, value, commit);
    }

private:
    SceneBrain *_owner;
};

/// The DCC's tap callback: stages the taps of the evaluation a tick runs.
class SceneBrain::_Observer : public rigExec::RigExecEvaluationObserver {
public:
    explicit _Observer(SceneBrain *owner) : _owner(owner) {}

    void FrameEvaluated(rigExec::RigExecRigEvaluator &, UsdTimeCode,
                        rigExec::RigExecRigPose &pose) override
    {
        if (_owner->_collecting && _owner->_taps)
            _owner->_taps->Collect(pose);
    }

private:
    SceneBrain *_owner;
};

SceneBrain::SceneBrain(const UsdStageRefPtr &stage, const SdfPath &root,
                       const SceneBrainOptions &options)
    : _stage(stage), _root(root), _options(options),
      _pose(std::make_unique<rigExec::RigExecRigPose>())
{
}

SceneBrain::~SceneBrain()
{
    TfNotice::Revoke(_noticeKey);
}

std::unique_ptr<SceneBrain>
SceneBrain::Create(const UsdStageRefPtr &stage, const SdfPath &brainRoot,
                   const SceneBrainOptions &options,
                   std::vector<LoadDiagnostic> *diagnostics)
{
    if (!options.schemaPluginDirectories.empty()) {
        std::string error;
        if (!brainLoader::RegisterSchemaPlugin(options.schemaPluginDirectories,
                                               &error)) {
            Report(diagnostics, "schema-plugin", SdfPath(), error);
            return nullptr;
        }
    }
    const UsdPrim prim = stage ? stage->GetPrimAtPath(brainRoot) : UsdPrim();
    if (!prim || prim.GetTypeName() != brainLoader::Tokens().BrainRoot) {
        Report(diagnostics, "no-brain", brainRoot,
               "no " + brainLoader::Tokens().BrainRoot.GetString() +
                   " prim at this path");
        return nullptr;
    }
    SdfPathVector rigs;
    const UsdRelationship rel = prim.GetRelationship(brainLoader::Tokens().rig);
    if (rel)
        rel.GetForwardedTargets(&rigs);
    if (rigs.size() != 1 || !stage->GetPrimAtPath(rigs[0])) {
        Report(diagnostics, "live-rig", brainRoot,
               "a brain runs live only against one rig on its stage: " +
                   brainLoader::Tokens().rig.GetString() + " names " +
                   std::to_string(rigs.size()) + " targets" +
                   (rigs.size() == 1 ? " and none is on the stage" : ""));
        return nullptr;
    }

    auto scene = std::make_unique<SceneBrain>(stage, brainRoot, options);
    scene->_rig = rigs[0];
    scene->_evalTime = UsdTimeCode(stage->GetStartTimeCode());
    scene->_lastAdvanceTime = scene->_evalTime;
    scene->_evaluator =
        std::make_unique<rigExec::RigExecRigEvaluator>(stage, scene->_rig);
    auto observer = std::make_unique<_Observer>(scene.get());
    scene->_observer = observer.get();
    scene->_evaluator->AddEvaluationObserver(std::move(observer));
    std::vector<std::string> errors;
    if (!scene->_evaluator->Compile(&errors)) {
        std::string text;
        for (const std::string &e : errors)
            text += (text.empty() ? "" : "; ") + e;
        Report(diagnostics, "live-rig", scene->_rig,
               "the rig does not compile: " + text);
        return nullptr;
    }
    if (!scene->_Build(diagnostics))
        return nullptr;
    if (options.trackChanges)
        scene->_noticeKey = TfNotice::Register(
            TfCreateWeakPtr(scene.get()), &SceneBrain::_OnObjectsChanged,
            UsdStageWeakPtr(stage));
    return scene;
}

bool
SceneBrain::_Build(std::vector<LoadDiagnostic> *diagnostics)
{
    std::string error;
    std::unique_ptr<LiveRigResolver> resolver =
        LiveRigResolver::Create(_stage, _rig, *_evaluator, &error);
    if (!resolver) {
        Report(diagnostics, "live-rig", _rig, error);
        return false;
    }
    const rigExec::RigExecRuntimeReader &reader = resolver->GetReader();
    std::vector<rigExec::RigExecHostInputInfo> infos;
    infos.reserve(reader.GetHostInputCount());
    for (size_t i = 0; i < reader.GetHostInputCount(); ++i)
        infos.push_back(reader.GetHostInputInfo(i));

    brain::BrainDesc desc;
    brainLoader::BrainPaths paths;
    if (!brainLoader::LoadBrain(_stage, _root, resolver.get(), &desc,
                                diagnostics, &paths))
        return false;
    brain::Program program;
    if (!brainLoader::CompileBrain(desc, paths, &program, diagnostics))
        return false;
    auto shared = std::make_shared<const brain::Program>(std::move(program));
    std::unique_ptr<LiveTapReader> taps =
        LiveTapReader::Bind(*shared, *resolver, &error);
    if (!taps) {
        Report(diagnostics, "live-tap", _root, error);
        return false;
    }
    auto inputs = std::make_unique<rigExec::RigExecRigEvaluatorHostInputs>(
        *_evaluator, std::move(infos));
    auto host = std::make_unique<_Host>(inputs.get(), _options.other, this);
    std::unique_ptr<brain::Brain> created =
        brain::Brain::Create(shared, host.get(), &error);
    if (!created) {
        Report(diagnostics, "brain", _root, error);
        return false;
    }
    created->SetRecording(_options.record);

    // The new brain replaces the old one: what the old one held goes.
    _evaluator->ClearInteractiveOverrides();
    _evaluator->SetUpstreamInputs({});
    _drags.clear();
    _taps.reset();
    _brain = std::move(created);
    _host = std::move(host);
    _inputs = std::move(inputs);
    _resolver = std::move(resolver);
    _program = std::move(shared);
    _taps = std::move(taps);
    _paths = std::move(paths);
    _accumulated = 0;
    _stale = false;
    ++_compileCount;
    return true;
}

bool
SceneBrain::Recompile(std::vector<LoadDiagnostic> *diagnostics)
{
    if (_Build(diagnostics)) {
        _recompileFailed = false;
        return true;
    }
    ++_failedRecompiles;
    _recompileFailed = true;
    return false;
}

void
SceneBrain::_OnObjectsChanged(const UsdNotice::ObjectsChanged &notice,
                              const UsdStageWeakPtr &)
{
    // Scanned even when already stale: a further edit is what lets Advance
    // try again after a failed recompile.
    static const TfToken bakeOutputs("rigExec:bake:opOutputs");
    for (const SdfPath &path : notice.GetResyncedPaths()) {
        const SdfPath prim = path.GetPrimPath();
        if (prim.HasPrefix(_root) || _root.HasPrefix(prim)) {
            _stale = true;
            _recompileFailed = false;
            return;
        }
        // The rig's structure: a prim under it, or the property that
        // lists the op outputs the bake publishes.
        if (path.IsPrimPath() &&
            (path.HasPrefix(_rig) || _rig.HasPrefix(path))) {
            _stale = true;
            _recompileFailed = false;
            return;
        }
        if (path.IsPropertyPath() && prim == _rig &&
            path.GetNameToken() == bakeOutputs) {
            _stale = true;
            _recompileFailed = false;
            return;
        }
    }
    for (const SdfPath &path : notice.GetChangedInfoOnlyPaths()) {
        if (path.GetPrimPath().HasPrefix(_root) ||
            (path.GetPrimPath() == _rig && path.IsPropertyPath() &&
             path.GetNameToken() == bakeOutputs)) {
            _stale = true;
            _recompileFailed = false;
            return;
        }
    }
}

// --- time ----------------------------------------------------------------------

double
SceneBrain::GetDt() const
{
    return _program && _program->tickRate > 0 ? 1.0 / _program->tickRate
                                              : 1.0 / 60.0;
}

size_t
SceneBrain::Advance(double seconds)
{
    if (_paused || !_brain || !(seconds > 0))
        return 0;
    if (_stale && _options.recompileOnChange && !_recompileFailed)
        Recompile(nullptr);
    const double dt = GetDt();
    _accumulated += seconds;
    size_t ticks = 0;
    while (_accumulated + dt * 1e-9 >= dt) {
        if (ticks == _options.maxTicksPerAdvance) {
            _accumulated = 0;
            break;
        }
        _accumulated -= dt;
        Step();
        ++ticks;
    }
    if (_accumulated < 0)
        _accumulated = 0;
    return ticks;
}

size_t
SceneBrain::AdvanceTo(UsdTimeCode time)
{
    const double tcps = _stage->GetTimeCodesPerSecond();
    const double from = _lastAdvanceTime.IsDefault()
                            ? _stage->GetStartTimeCode()
                            : _lastAdvanceTime.GetValue();
    const double to = time.IsDefault() ? from : time.GetValue();
    _lastAdvanceTime = time;
    _evalTime = time;
    if (!(to > from) || !(tcps > 0))
        return 0;
    return Advance((to - from) / tcps);
}

void
SceneBrain::Step()
{
    _Tick(nullptr);
}

void
SceneBrain::ReplayStep(const std::vector<brain::InputEvent> &events)
{
    _Tick(&events);
}

void
SceneBrain::_Tick(const std::vector<brain::InputEvent> *replay)
{
    if (!_brain)
        return;
    if (replay) {
        const uint64_t next = _brain->GetTick() + 1;
        for (const brain::InputEvent &event : *replay)
            if (event.tick == next &&
                event.kind == brain::InputEvent::Kind::Drag)
                _ApplyDragEvent(event);
        _ApplyOverrides();
        _brain->ReplayNextTick(*replay);
        if (_taps)
            _taps->ClearStaged();
    } else {
        _SampleDrags();
        if (_taps) {
            for (const auto &[tap, value] : _taps->GetStaged())
                _brain->FeedTap(tap, value);
            _taps->ClearStaged();
        }
    }
    const size_t before = _releases.size();
    _brain->Tick();
    for (size_t i = before; i < _releases.size(); ++i)
        _releases[i].tick = _brain->GetTick();
    _AfterTick();
    if (_options.evaluateRig)
        _Evaluate(true);
    _CommitReleases(before);
}

void
SceneBrain::_Evaluate(bool collect)
{
    _collecting = collect;
    *_pose = _evaluator->Evaluate(_evalTime);
    _collecting = false;
}

void
SceneBrain::SetPaused(bool paused)
{
    _paused = paused;
    _accumulated = 0;
}

const rigExec::RigExecRigPose &
SceneBrain::Preview()
{
    _Evaluate(false);
    return *_pose;
}

const rigExec::RigExecRigPose &
SceneBrain::GetPose() const
{
    return *_pose;
}

std::vector<SdfPath>
SceneBrain::GetPublishedTapSources() const
{
    return _taps ? _taps->GetMovedPropertySources() : std::vector<SdfPath>();
}

size_t
SceneBrain::GetUnpublishedTapCount() const
{
    if (!_taps)
        return 0;
    return _taps->GetTapCount() -
           _taps->GetRouteCount(LiveTapRoute::MovedProperty);
}

void
SceneBrain::StagePublishedTaps(const std::map<SdfPath, VtValue> &values)
{
    if (_taps)
        _taps->CollectMoved(values);
}

const brain::RigHost &
SceneBrain::GetRigHost() const
{
    return *_host;
}

// --- drags -----------------------------------------------------------------------

bool
SceneBrain::_FindInput(const SdfPath &attribute, uint32_t *input,
                       uint8_t *hostKind, std::string *why) const
{
    size_t index = 0;
    if (!attribute.IsPrimPropertyPath() ||
        !_inputs->FindHostInput(attribute.GetString(), &index))
        return Fail(why, "<" + attribute.GetString() +
                             "> is not a host input of the live rig <" +
                             _rig.GetString() + ">");
    *input = uint32_t(index);
    *hostKind = uint8_t(_inputs->GetHostInputInfo(index).kind);
    return true;
}

bool
SceneBrain::BeginDrag(const SdfPath &attribute, const VtValue &value,
                      std::string *why)
{
    if (!_brain)
        return Fail(why, "no brain");
    uint32_t input = 0;
    uint8_t hostKind = 0;
    if (!_FindInput(attribute, &input, &hostKind, why))
        return false;
    brain::Value v;
    if (!ValueFromVt(value, &v))
        return Fail(why, "a " + value.GetTypeName() +
                             " value cannot be dragged (or is not finite)");
    const VtValue shown = VtFromValue(v, hostKind);
    if (shown.IsEmpty())
        return Fail(why, "<" + attribute.GetString() +
                             "> is of a kind the brain does not write");
    // A value the input's kind cannot take would show as a converted
    // override (a vector's x, a bool as 0) while Brain::PushDrag refuses
    // it: refused here instead.
    if (!brain::CanWriteHostKind(v.type, hostKind))
        return Fail(why, "a " + value.GetTypeName() + " value cannot be "
                             "dragged onto <" + attribute.GetString() +
                             ">, a " + brain::HostKindName(hostKind) +
                             " input");
    _Drag &drag = _drags[input];
    const bool pushed = drag.pushed && !drag.releasing;
    drag = _Drag();
    drag.attribute = attribute;
    drag.hostKind = hostKind;
    drag.value = v;
    drag.pending = true;
    drag.pushed = pushed;
    drag.overrideValue = shown;
    if (_paused)
        _ApplyOverrides();
    return true;
}

bool
SceneBrain::UpdateDrag(const SdfPath &attribute, const VtValue &value,
                       std::string *why)
{
    for (auto &[input, drag] : _drags) {
        if (drag.attribute != attribute || !drag.held)
            continue;
        brain::Value v;
        if (!ValueFromVt(value, &v))
            return Fail(why, "a " + value.GetTypeName() +
                                 " value cannot be dragged (or is not finite)");
        if (!brain::CanWriteHostKind(v.type, drag.hostKind))
            return Fail(why, "a " + value.GetTypeName() + " value cannot be "
                                 "dragged onto <" + attribute.GetString() +
                                 ">, a " + brain::HostKindName(drag.hostKind) +
                                 " input");
        drag.value = v;
        drag.pending = true;
        drag.overrideValue = VtFromValue(v, drag.hostKind);
        if (_paused)
            _ApplyOverrides();
        return true;
    }
    return Fail(why, "no drag holds <" + attribute.GetString() + ">");
}

bool
SceneBrain::EndDrag(const SdfPath &attribute, std::string *why)
{
    for (auto it = _drags.begin(); it != _drags.end(); ++it) {
        _Drag &drag = it->second;
        if (drag.attribute != attribute || !drag.held)
            continue;
        if (!_paused) {
            drag.releaseRequested = true;
            return true;
        }
        if (drag.pushed) {
            // The brain holds it: the release reaches it at the next tick;
            // the preview snaps back now.
            drag.releaseRequested = true;
            drag.overrideValue = VtValue();
            _ApplyOverrides();
            return true;
        }
        DragRelease release;
        release.attribute = drag.attribute;
        release.rigInput = it->first;
        release.value = VtFromValue(drag.value, drag.hostKind);
        release.commit = _program->manipCommit;
        release.tick = 0;
        release.time = _evalTime;
        _drags.erase(it);
        _ApplyOverrides();
        const size_t before = _releases.size();
        _releases.push_back(std::move(release));
        _CommitReleases(before);
        return true;
    }
    return Fail(why, "no drag holds <" + attribute.GetString() + ">");
}

std::vector<SdfPath>
SceneBrain::GetDraggedAttributes() const
{
    std::vector<SdfPath> out;
    for (const auto &[input, drag] : _drags)
        out.push_back(drag.attribute);
    return out;
}

void
SceneBrain::_SampleDrags()
{
    for (auto &[input, drag] : _drags) {
        if (drag.held && (drag.pending || !drag.pushed)) {
            _brain->PushDrag(input, drag.value, true);
            drag.pending = false;
            drag.pushed = true;
            drag.overrideValue = VtFromValue(drag.value, drag.hostKind);
        }
        if (drag.releaseRequested) {
            _brain->PushDrag(input, drag.value, false);
            drag.held = false;
            drag.releaseRequested = false;
            drag.releasing = true;
            drag.releaseTick = _brain->GetTick() + 1;
            if (drag.overrideValue.IsEmpty())
                drag.overrideValue = VtFromValue(drag.value, drag.hostKind);
        }
    }
    _ApplyOverrides();
}

void
SceneBrain::_ApplyDragEvent(const brain::InputEvent &event)
{
    const uint32_t input = event.index;
    if (input >= _inputs->GetHostInputCount())
        return;
    const rigExec::RigExecHostInputInfo &info =
        _inputs->GetHostInputInfo(input);
    _Drag &drag = _drags[input];
    drag.attribute = SdfPath(info.name);
    drag.hostKind = uint8_t(info.kind);
    drag.value = event.value;
    drag.pending = false;
    drag.pushed = true;
    drag.releaseRequested = false;
    drag.overrideValue = VtFromValue(event.value, drag.hostKind);
    if (event.source != 0) {
        drag.held = true;
        drag.releasing = false;
    } else {
        drag.held = false;
        drag.releasing = true;
        drag.releaseTick = _brain->GetTick() + 1;
    }
}

void
SceneBrain::_AfterTick()
{
    const uint64_t tick = _brain->GetTick();
    const uint32_t blend = _program->manipReleaseBlendTicks;
    for (auto it = _drags.begin(); it != _drags.end();) {
        _Drag &drag = it->second;
        if (!drag.releasing) {
            ++it;
            continue;
        }
        // Released on tick R with N blend ticks: ticks R .. R + N - 2 show
        // the brain's blend, tick R + N - 1 its own value: the override
        // ends there (docs/tick.md, "Drags").
        const uint64_t k = tick - drag.releaseTick;
        brain::Value written;
        if (blend == 0 || k + 1 >= blend ||
            !_brain->GetLastRigWrite(it->first, &written)) {
            it = _drags.erase(it);
            continue;
        }
        drag.overrideValue = VtFromValue(written, drag.hostKind);
        ++it;
    }
    _ApplyOverrides();
}

void
SceneBrain::_ApplyOverrides()
{
    std::vector<rigExec::RigExecValueOverride> overrides;
    for (const auto &[input, drag] : _drags) {
        if (drag.overrideValue.IsEmpty())
            continue;
        rigExec::RigExecValueOverride o;
        o.prim = drag.attribute.GetPrimPath();
        o.attribute = drag.attribute.GetNameToken();
        o.value = drag.overrideValue;
        overrides.push_back(std::move(o));
    }
    if (overrides.empty()) {
        if (_evaluator->HasInteractiveOverrides())
            _evaluator->ClearInteractiveOverrides();
        return;
    }
    if (overrides != _evaluator->GetInteractiveOverrides())
        _evaluator->SetInteractiveOverrides(std::move(overrides));
}

// --- releases and commits -----------------------------------------------------

void
SceneBrain::_OnReleased(uint32_t rigInput, const brain::Value &value,
                        brain::ManipCommit commit)
{
    DragRelease release;
    release.rigInput = rigInput;
    if (rigInput < _inputs->GetHostInputCount()) {
        const rigExec::RigExecHostInputInfo &info =
            _inputs->GetHostInputInfo(rigInput);
        release.attribute = SdfPath(info.name);
        release.value = VtFromValue(value, uint8_t(info.kind));
    }
    release.commit = commit;
    release.time = _evalTime;
    _releases.push_back(std::move(release));
}

void
SceneBrain::SetCommitTarget(const UsdEditTarget &target)
{
    _commitTarget = target;
    _hasCommitTarget = true;
}

void
SceneBrain::ClearCommitTarget()
{
    _commitTarget = UsdEditTarget();
    _hasCommitTarget = false;
}

void
SceneBrain::ClearReleases()
{
    _releases.clear();
    _commitErrors.clear();
}

void
SceneBrain::_CommitReleases(size_t from)
{
    if (!_hasCommitTarget)
        return;
    for (size_t i = from; i < _releases.size(); ++i) {
        std::string why;
        if (!CommitDragRelease(_stage, _commitTarget, _releases[i], &why))
            _commitErrors.push_back(why);
    }
}

} // namespace brainScene
