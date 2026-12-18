#ifndef BRAIN_SCENE_SCENE_BRAIN_H
#define BRAIN_SCENE_SCENE_BRAIN_H

/// One brain running in a DCC against the live rig: the BrainRoot's prims
/// compiled on the fly against the native evaluator of its brain:rig
/// (LiveRigResolver), a brain::Brain ticking on the fixed step of its
/// brain:tickRate, its rig writes going to the evaluator as host inputs
/// (brainRig's RigHost over RigExecRigEvaluatorHostInputs), and its taps
/// read back from each evaluated pose. docs/dcc.md is the guide.
///
/// One tick (Step):
///  1. drags sampled: each held drag's latest value goes to the brain
///     (Brain::PushDrag, so the brain's held flag and its input history
///     see it) and to the evaluator as an interactive override; a drag
///     ended since the last tick is released;
///  2. the taps staged by the last tick's evaluation are fed
///     (Brain::FeedTap);
///  3. Brain::Tick: the brain writes its targets as host inputs and
///     commits them (RigExecRigEvaluator::SetUpstreamInputs);
///  4. a releasing drag's override takes the value the brain wrote to its
///     input this tick (the release blend), and ends on the blend's last
///     tick;
///  5. RigExecRigEvaluator::Evaluate at the evaluation time; an evaluation
///     observer stages the pose's tap values for the next tick;
///  6. released drags are committed (brain:manip:commit), when a commit
///     edit target is set.
///
/// The ranking is rigExec's own: the stage value, below the brain's host
/// inputs (upstream inputs), below interactive overrides. Held drags are
/// overrides, so a held drag beats the brain on the same input without
/// any arbitration here. Owner thread of the stage only.

#include "brainScene/authoring.h"
#include "brainScene/liveRig.h"

#include "brainLoader/loader.h"
#include "brainRig/rigBinding.h"
#include "brainRuntime/runtime.h"

#include <pxr/base/tf/notice.h>
#include <pxr/base/tf/weakBase.h>
#include <pxr/base/vt/value.h>
#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/editTarget.h>
#include <pxr/usd/usd/notice.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usd/timeCode.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace rigExec {
class RigExecRigEvaluator;
class RigExecRigEvaluatorHostInputs;
struct RigExecRigPose;
} // namespace rigExec

namespace brainScene {

struct SceneBrainOptions {
    /// Receives what the brain sends beyond the rig: sensor queries,
    /// events, capsule moves and drag releases. Borrowed; may be null.
    brain::Host *other = nullptr;
    /// Record the per-tick input history (Brain::SetRecording).
    bool record = true;
    /// Watch the stage (UsdNotice::ObjectsChanged) for edits to the
    /// BrainRoot's subtree and to the rig's structure, which make the
    /// brain stale (IsStale).
    bool trackChanges = true;
    /// Recompile a stale brain at the next tick boundary of Advance or
    /// AdvanceTo. A recompile starts the brain over from its start state.
    /// One that fails is not tried again until the next edit.
    bool recompileOnChange = true;
    /// The most ticks one Advance runs; time beyond them is dropped, so a
    /// stalled viewport does not replay seconds of ticks at once.
    uint32_t maxTicksPerAdvance = 8;
    /// Directories to look for the usdBrain schema plugin in, as
    /// brainLoader::RegisterSchemaPlugin; empty when the process
    /// registered it already.
    std::vector<std::string> schemaPluginDirectories;
    /// Evaluate the rig at step 5 of each tick. False for a host that
    /// draws the rig with another evaluator and reads the taps back from
    /// it (brainImaging: rigExec's Hydra chain evaluates GetEvaluator()'s
    /// upstream inputs, and StagePublishedTaps feeds what it published).
    /// The brain's writes still commit to GetEvaluator()'s upstream inputs,
    /// where such a host reads them; drags still override GetEvaluator()
    /// only, so they do not reach the other evaluator.
    bool evaluateRig = true;
};

class SceneBrain : public pxr::TfWeakBase {
public:
    /// Compiles the brain at \p brainRoot on \p stage against the live
    /// evaluator of its brain:rig. Null with diagnostics when the BrainRoot
    /// names no rig, the rig does not compile or bake, or the brain does
    /// not load, compile or bind.
    static std::unique_ptr<SceneBrain>
    Create(const pxr::UsdStageRefPtr &stage, const pxr::SdfPath &brainRoot,
           const SceneBrainOptions &options,
           std::vector<brainLoader::LoadDiagnostic> *diagnostics);

    ~SceneBrain();
    SceneBrain(const SceneBrain &) = delete;
    SceneBrain &operator=(const SceneBrain &) = delete;

    /// Walks and compiles the BrainRoot again, against a fresh live rig
    /// table, and starts a new brain from its start state: every host
    /// input the old brain held is reset, drags and their overrides end,
    /// staged taps and the recording are dropped. False with diagnostics,
    /// keeping the running brain, when the new one does not compile.
    bool Recompile(std::vector<brainLoader::LoadDiagnostic> *diagnostics);
    /// An edit since the last compile touched the brain's prims or the
    /// rig's structure.
    bool IsStale() const { return _stale; }

    // --- time ---------------------------------------------------------------

    /// Runs as many whole ticks as \p seconds (added to what is left from
    /// the last call) holds, at most maxTicksPerAdvance. Nothing while
    /// paused. Returns the ticks run.
    size_t Advance(double seconds);
    /// Advance by the time from the last AdvanceTo (or the stage's start)
    /// to \p time, in the stage's time codes per second, and evaluate at
    /// \p time from now on. A time before the last one runs no tick.
    size_t AdvanceTo(pxr::UsdTimeCode time);
    /// One tick, paused or not (the header comment's six steps).
    void Step();

    /// The time Step evaluates the rig at; the stage's start time code
    /// until set.
    void SetEvaluationTime(pxr::UsdTimeCode time) { _evalTime = time; }
    pxr::UsdTimeCode GetEvaluationTime() const { return _evalTime; }

    /// Paused: no tick runs; drags preview at mouse rate (their overrides
    /// change as UpdateDrag is called) and do not reach the brain; the
    /// brain's host inputs stand as its last tick left them.
    void SetPaused(bool paused);
    bool IsPaused() const { return _paused; }

    /// Evaluates the rig now, at the evaluation time, without ticking:
    /// what a paused viewport draws. Taps are not staged.
    const rigExec::RigExecRigPose &Preview();
    /// The last pose Step or Preview evaluated.
    const rigExec::RigExecRigPose &GetPose() const;

    // --- taps from another evaluator ----------------------------------------

    /// The moved properties whose published values feed the brain's taps
    /// (LiveTapReader::GetMovedPropertySources); empty without taps.
    std::vector<pxr::SdfPath> GetPublishedTapSources() const;
    /// Taps whose live route another evaluator's published values do not
    /// carry (solver frames and pose op outputs): never fed when the rig is
    /// not evaluated here.
    size_t GetUnpublishedTapCount() const;
    /// Stages tap values another evaluator published, keyed by moved
    /// property, for the next tick to feed; replaces what is staged.
    void StagePublishedTaps(const std::map<pxr::SdfPath, pxr::VtValue> &values);

    // --- direct manipulation -------------------------------------------------

    /// A viewport tool grabbed \p attribute, a host input of the live table
    /// ("<control>.avars:tx", or "<control>.posed:space" for the whole
    /// transform), with \p value (ValueFromVt). False with the reason for
    /// an attribute that is not a host input or a value the brain cannot
    /// carry.
    bool BeginDrag(const pxr::SdfPath &attribute, const pxr::VtValue &value,
                   std::string *why);
    /// The drag moved. Running: sampled at the next tick boundary (the last
    /// value before it wins). Paused: the override changes now.
    bool UpdateDrag(const pxr::SdfPath &attribute, const pxr::VtValue &value,
                    std::string *why);
    /// The tool let go. Running: the release is taken at the next tick
    /// boundary and the override blends back to the brain's value over
    /// brain:manip:releaseBlend (in ticks), then ends. Paused: the
    /// override ends now. Either way a DragRelease is reported
    /// (GetReleases) and committed when a commit target is set.
    bool EndDrag(const pxr::SdfPath &attribute, std::string *why);
    /// The attributes a drag holds or blends back, in host input order.
    std::vector<pxr::SdfPath> GetDraggedAttributes() const;

    /// Where released drags are committed; none (the default) commits
    /// nothing and only reports them.
    void SetCommitTarget(const pxr::UsdEditTarget &target);
    void ClearCommitTarget();
    /// Releases since ClearReleases, in the order they were taken.
    const std::vector<DragRelease> &GetReleases() const { return _releases; }
    /// The reasons of commits that failed since ClearReleases.
    const std::vector<std::string> &GetCommitErrors() const
    {
        return _commitErrors;
    }
    void ClearReleases();

    // --- replay ----------------------------------------------------------------

    /// One tick driven by \p events (a recording from GetBrain().
    /// GetRecording()): the events of the next tick are applied, drags
    /// included (their overrides follow exactly as live), and the live
    /// taps are not fed, since the recording holds them.
    void ReplayStep(const std::vector<brain::InputEvent> &events);

    // --- access ----------------------------------------------------------------

    brain::Brain &GetBrain() { return *_brain; }
    const brain::Brain &GetBrain() const { return *_brain; }
    const brain::Program &GetProgram() const { return *_program; }
    std::shared_ptr<const brain::Program> GetProgramPtr() const
    {
        return _program;
    }
    const LiveRigResolver &GetResolver() const { return *_resolver; }
    rigExec::RigExecRigEvaluator &GetEvaluator() { return *_evaluator; }
    rigExec::RigExecRigEvaluatorHostInputs &GetHostInputs() { return *_inputs; }
    const brain::RigHost &GetRigHost() const;
    const brainLoader::BrainPaths &GetPaths() const { return _paths; }
    const pxr::SdfPath &GetRigPath() const { return _rig; }
    /// The tick length, 1 / brain:tickRate seconds.
    double GetDt() const;
    /// How many recompiles succeeded since Create.
    size_t GetCompileCount() const { return _compileCount; }
    /// How many recompiles failed since Create. After a failure Advance
    /// does not try again until another edit makes the brain stale, so a
    /// broken edit is not recompiled (and the rig re-baked) every frame.
    size_t GetFailedRecompileCount() const { return _failedRecompiles; }

    /// For Create, through std::make_unique.
    SceneBrain(const pxr::UsdStageRefPtr &stage, const pxr::SdfPath &root,
               const SceneBrainOptions &options);

private:
    class _Host;
    class _Observer;
    struct _Drag {
        pxr::SdfPath attribute;
        uint8_t hostKind = 0;
        brain::Value value;
        /// A value the brain has not been told yet.
        bool pending = false;
        /// The brain has been told the drag is held.
        bool pushed = false;
        bool held = true;
        /// EndDrag was called; the release is taken at the next tick.
        bool releaseRequested = false;
        bool releasing = false;
        uint64_t releaseTick = 0;
        /// The override value standing for this input.
        pxr::VtValue overrideValue;
    };

    bool _Build(std::vector<brainLoader::LoadDiagnostic> *diagnostics);
    void _OnObjectsChanged(const pxr::UsdNotice::ObjectsChanged &notice,
                           const pxr::UsdStageWeakPtr &sender);
    bool _FindInput(const pxr::SdfPath &attribute, uint32_t *input,
                    uint8_t *hostKind, std::string *why) const;
    void _SampleDrags();
    void _ApplyDragEvent(const brain::InputEvent &event);
    void _AfterTick();
    void _ApplyOverrides();
    void _Evaluate(bool collect);
    void _OnReleased(uint32_t rigInput, const brain::Value &value,
                     brain::ManipCommit commit);
    void _CommitReleases(size_t from);
    void _Tick(const std::vector<brain::InputEvent> *replay);

    pxr::UsdStageRefPtr _stage;
    pxr::SdfPath _root;
    pxr::SdfPath _rig;
    SceneBrainOptions _options;

    std::unique_ptr<rigExec::RigExecRigEvaluator> _evaluator;
    _Observer *_observer = nullptr; // owned by _evaluator
    std::unique_ptr<LiveRigResolver> _resolver;
    std::unique_ptr<rigExec::RigExecRigEvaluatorHostInputs> _inputs;
    std::unique_ptr<_Host> _host;
    std::shared_ptr<const brain::Program> _program;
    std::unique_ptr<brain::Brain> _brain;
    std::unique_ptr<LiveTapReader> _taps;
    brainLoader::BrainPaths _paths;

    std::map<uint32_t, _Drag> _drags;
    std::vector<DragRelease> _releases;
    std::vector<std::string> _commitErrors;
    bool _hasCommitTarget = false;
    pxr::UsdEditTarget _commitTarget;

    std::unique_ptr<rigExec::RigExecRigPose> _pose;
    pxr::UsdTimeCode _evalTime;
    pxr::UsdTimeCode _lastAdvanceTime;
    double _accumulated = 0;
    bool _paused = false;
    bool _stale = false;
    bool _collecting = false;
    size_t _compileCount = 0;
    size_t _failedRecompiles = 0;
    /// The last recompile failed and no edit has come since.
    bool _recompileFailed = false;
    pxr::TfNotice::Key _noticeKey;
};

} // namespace brainScene

#endif
