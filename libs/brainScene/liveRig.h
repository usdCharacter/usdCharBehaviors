#ifndef BRAIN_SCENE_LIVE_RIG_H
#define BRAIN_SCENE_LIVE_RIG_H

/// brainScene: the DCC side of the brain layer. A brain bound to the live,
/// USD-bound rigExec evaluator (RigExecRigEvaluator) of a RigExecRoot on an
/// open stage, instead of a baked .rigexec. USD-bound; never linked into
/// brain_c.
///
/// The rig table. The native evaluator has no list of the host inputs it
/// admits: RigExecRigEvaluatorHostInputs takes whatever list its caller
/// gives it. The list a bake writes is the one rigExec itself derives
/// (usdRig's own tests build the adapter from a bake's
/// RigExecRuntimeReader::GetHostInputInfo), so a live binding bakes the rig
/// in memory once per bind (RigExecBakeToBinary on a scratch evaluator)
/// and takes the file's tables: its host inputs in file order and its
/// published op outputs in file order. The live table is therefore the
/// table a bake of the stage at that moment writes, a brain compiled live
/// gets the same indices and the same pin (brainRig's MakeRigPin of that
/// table) as one compiled against the bake, and a .brainexec compiled in
/// the DCC loads against the .rigexec baked from the same stage.

#include "brainLoader/rigexecResolver.h"

#include "brainBinary/program.h"
#include "brainBinary/value.h"

#include <pxr/base/tf/token.h>
#include <pxr/base/vt/value.h>
#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/stage.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace rigExec {
class RigExecRigEvaluator;
class RigExecRuntimeReader;
struct RigExecRigPose;
} // namespace rigExec

namespace brainScene {

/// Registers the OpenUSD plugins (plugInfo.json) in \p directories with
/// PlugRegistry: rigExec's schema and op plugins (the rigExec package's
/// rigExec_PLUGINPATHS) for a host that does not set PXR_PLUGINPATH_NAME.
/// Empty entries are skipped; a directory registered before is harmless.
/// Call before the first stage with rig prims is opened.
void RegisterPluginDirectories(const std::vector<std::string> &directories);

/// Bakes the rig at \p rig on \p stage in memory, with rigExec's default
/// bake options (the stage's start time code), on a scratch evaluator that
/// is destroyed before returning. False with the bake's reason.
bool BakeRigInMemory(const pxr::UsdStagePtr &stage, const pxr::SdfPath &rig,
                     std::vector<uint8_t> *bytes, std::string *error);

/// A brainLoader::RigexecResolver over a .rigexec it owns, opened from a
/// file or from bytes (an in-memory bake). Target resolution is
/// brainLoader's (NamedRigResolver): a property is its own host input, a
/// layer prim writes "<layer>.rigExec:influence", any other prim (a control
/// or a joint) "<prim>.posed:space".
class BakedRigResolver : public brainLoader::RigexecResolver {
public:
    explicit BakedRigResolver(const rigExec::RigExecRuntimeReader *reader);
    ~BakedRigResolver() override;

    /// Opens \p path with rigExec's built-in op libraries and owns the
    /// reader. Null with the reason when the reader refuses the file.
    static std::unique_ptr<BakedRigResolver> Open(const std::string &path,
                                                  std::string *error);
    /// Opens \p bytes, which it keeps, like Open.
    static std::unique_ptr<BakedRigResolver>
    OpenBytes(std::vector<uint8_t> bytes, std::string *error);

private:
    std::vector<uint8_t> _ownedBytes;
    std::unique_ptr<rigExec::RigExecRuntimeReader> _ownedReader;
};

/// How a published op output of the live table reaches the brain in the
/// DCC. The native evaluator has no tap list (RigExecTapList and SetTaps
/// exist only on the op-core RigExecEvaluator, which RigExecRigEvaluator
/// does not expose); these are the routes its evaluated pose offers,
/// read by an evaluation observer after every Evaluate.
enum class LiveTapRoute : uint8_t {
    /// No live route: the output is in the bake's table but the native
    /// pose carries no value for it.
    None = 0,
    /// RigExecRigPose::opOutputs under the published name: point arrays
    /// (std:Vec3fArray) only.
    PoseOpOutput = 1,
    /// A solver's rig:PointFrameArray output: the solver's frames in
    /// RigExecRigPose::served (RigExecFrameDomain::SolverFrames), one
    /// Float3 (the frame origin) per frame, as brainRig's TapReader feeds
    /// a baked PointFrameArray.
    SolverFrames = 2,
    /// A property mover's scalar output (std:Float, std:Double): the value
    /// of the property it moves, from RigExecRigPose::movedProperties.
    /// Only when the mover is the last revision of that property in the
    /// evaluator's mover order, so the property's published value is the
    /// mover's output.
    MovedProperty = 3,
};

const char *LiveTapRouteName(LiveTapRoute route);

/// One op output of the live table and its live route.
struct LiveOpOutput {
    std::string name;
    /// The registered type ("std:Float", "rig:PointFrameArray", ...).
    std::string type;
    LiveTapRoute route = LiveTapRoute::None;
    /// PoseOpOutput: unused. SolverFrames: the solver prim. MovedProperty:
    /// the moved property.
    pxr::SdfPath source;
    /// Why the route is None.
    std::string why;
};

/// Resolves rig targets against the live rig, with the table a bake of the
/// stage writes (liveRig.h's header comment). Same names, same indices,
/// same pin as BakedRigResolver over that bake. A tapped op output must
/// also have a live route (LiveTapRoute); one without is refused with the
/// reason, so a brain that compiles in the DCC is one whose taps work
/// there.
class LiveRigResolver : public BakedRigResolver {
public:
    /// Bakes \p rig in memory (BakeRigInMemory), opens the bytes and
    /// classifies every published op output against \p evaluator, which
    /// must be compiled and is borrowed only for the call. Null with the
    /// reason when the bake or the open fails.
    static std::unique_ptr<LiveRigResolver>
    Create(const pxr::UsdStagePtr &stage, const pxr::SdfPath &rig,
           rigExec::RigExecRigEvaluator &evaluator, std::string *error);

    /// brainLoader's rule, refusing a host input named by a prim path (a
    /// bake's "transform" input, such as the rig's Controls scope), should
    /// the rule ever reach one: the native evaluator's adapter takes values
    /// on attributes only and refuses those ("names no attribute"), while a
    /// .rigexec takes them.
    bool FindHostInput(const pxr::SdfPath &primOrProperty,
                       brainLoader::RigTargetHint hint, uint32_t *index,
                       uint8_t *hostKind, std::string *why) override;
    bool FindOpOutput(const pxr::SdfPath &property, brain::ValueType wanted,
                      uint32_t *index, brain::ValueType *type,
                      std::string *why) override;

    /// Per op output of the table, in table order.
    const std::vector<LiveOpOutput> &GetLiveOpOutputs() const
    {
        return _live;
    }
    /// The in-memory bake the table came from.
    const std::vector<uint8_t> &GetBakeBytes() const { return _bytes; }

    /// For Create, through std::make_unique.
    LiveRigResolver(std::vector<uint8_t> bytes,
                    std::unique_ptr<rigExec::RigExecRuntimeReader> reader);
    ~LiveRigResolver() override;

protected:
    std::string _MissingOpOutputAdvice() const override;

private:
    std::vector<uint8_t> _bytes;
    std::unique_ptr<rigExec::RigExecRuntimeReader> _reader;
    std::vector<LiveOpOutput> _live;
};

/// Classifies op output \p name of type \p type (a registered type name)
/// against the compiled \p evaluator and its first pose \p pose.
LiveOpOutput ClassifyLiveOpOutput(const std::string &name,
                                  const std::string &type,
                                  rigExec::RigExecRigEvaluator &evaluator,
                                  const rigExec::RigExecRigPose &pose);

/// Reads a program's taps from the live evaluator's poses: the DCC's tap
/// intake. Bind resolves each tap once against the live table; Collect,
/// called with each evaluated pose (SceneBrain calls it from an
/// evaluation observer's FrameEvaluated), copies the values into a
/// staging buffer that becomes the next tick's tap feed.
class LiveTapReader {
public:
    /// Null with a reason naming the tap when its op output is past the
    /// table or has no live route, or its slot type cannot take the
    /// route's values.
    static std::unique_ptr<LiveTapReader>
    Bind(const brain::Program &program, const LiveRigResolver &resolver,
         std::string *error);

    size_t GetTapCount() const { return _taps.size(); }

    /// Replaces the staged values with \p pose's. A tap the pose has no
    /// value for stages nothing.
    void Collect(const rigExec::RigExecRigPose &pose);

    /// The values staged by the last Collect, in tap order (an array tap
    /// stages one value per element, in element order).
    const std::vector<std::pair<uint32_t, brain::Value>> &GetStaged() const
    {
        return _staged;
    }
    void ClearStaged() { _staged.clear(); }

    /// How many taps take route \p route.
    size_t GetRouteCount(LiveTapRoute route) const;
    /// The moved properties of the MovedProperty taps, in tap order, each
    /// once: what a host that evaluates the rig elsewhere (rigExec's
    /// imaging chain) reads back for this reader.
    std::vector<pxr::SdfPath> GetMovedPropertySources() const;
    /// Replaces the staged values with the MovedProperty taps' values in
    /// \p values, keyed by moved property (a float or a double, as
    /// Collect takes them off a pose). The other routes stage nothing; a
    /// source missing from \p values stages nothing.
    void CollectMoved(const std::map<pxr::SdfPath, pxr::VtValue> &values);

private:
    struct Tap {
        uint32_t index = 0;
        brain::ValueType slotType = brain::ValueType::Float;
        LiveTapRoute route = LiveTapRoute::None;
        std::string name;
        pxr::SdfPath source;
        /// The entry the value was found at last time, tried first.
        size_t cached = 0;
    };
    void _StageMoved(const Tap &tap, const pxr::VtValue &value);
    std::vector<Tap> _taps;
    std::vector<std::pair<uint32_t, brain::Value>> _staged;
};

/// The brain::Value a drag or an override carries for a VtValue a DCC
/// tool holds: double and float become Float, GfVec3d and GfVec3f Float3,
/// GfQuatd and GfQuatf Quatf, a GfMatrix4d its translation as Float3 when
/// its upper 3x3 is the identity and its rotation as Quatf when its
/// translation is zero, bool Bool and int Int. False for anything else or
/// a non-finite component.
bool ValueFromVt(const pxr::VtValue &in, brain::Value *out);

/// The VtValue an attribute of host kind \p hostKind (numbered as
/// rigExec::RigExecHostValueKind) holds for \p value, converted exactly as
/// brainRuntime converts a brain write to that kind (a double is the
/// widening of the float; a matrix is a translation or a rotation). Empty
/// for a kind the brain does not write.
pxr::VtValue VtFromValue(const brain::Value &value, uint8_t hostKind);

} // namespace brainScene

#endif
