#include "brainScene/liveRig.h"

#include "brainBinary/hostKinds.h"
#include "brainLoader/schemaTokens.h"

#include "rigExec/api/registry.h"
#include "rigExec/api/rigEvaluator.h"
#include "rigExecBake/bake.h"
#include "rigExecBuiltins/builtins.h"
#include "rigExecRuntime/runtime.h"

#include <pxr/base/plug/registry.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/quatd.h>
#include <pxr/base/gf/quatf.h>
#include <pxr/base/gf/rotation.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/vt/array.h>
#include <pxr/base/vt/types.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>

PXR_NAMESPACE_USING_DIRECTIVE

namespace brainScene {

using brainLoader::RigTargetHint;

void
RegisterPluginDirectories(const std::vector<std::string> &directories)
{
    std::vector<std::string> paths;
    for (const std::string &directory : directories)
        if (!directory.empty())
            paths.push_back(directory);
    if (!paths.empty())
        PlugRegistry::GetInstance().RegisterPlugins(paths);
}

bool
BakeRigInMemory(const UsdStagePtr &stage, const SdfPath &rig,
                std::vector<uint8_t> *bytes, std::string *error)
{
    if (!stage || !stage->GetPrimAtPath(rig)) {
        if (error)
            *error = "no rig prim <" + rig.GetString() + "> on the stage";
        return false;
    }
    rigExec::RigExecRigEvaluator scratch(stage, rig);
    rigExec::RigExecBakeResult result;
    std::string why;
    if (!rigExec::RigExecBakeToBinary(scratch, rigExec::RigExecBakeOpts{},
                                      &result, &why)) {
        if (error)
            *error = "cannot bake <" + rig.GetString() + ">: " + why;
        return false;
    }
    *bytes = std::move(result.bytes);
    return true;
}

namespace {

std::unique_ptr<rigExec::RigExecRuntimeReader>
OpenReader(const std::vector<uint8_t> &bytes, std::string *error)
{
    std::string why;
    std::unique_ptr<rigExec::RigExecRuntimeReader> reader =
        rigExec::RigExecRuntimeReader::Open(
            bytes.data(), bytes.size(), rigExec::RigExecBuiltinRegistrations(),
            &why);
    if (!reader && error)
        *error = why;
    return reader;
}

std::string
TypeNameOf(uint32_t type)
{
    if (type == rigExec::kRigExecInvalidIndex)
        return std::string();
    const rigExec::RigExecTypeDesc *desc =
        rigExec::RigExecRegistry::Get().TypeAt(type).desc;
    return desc ? std::string(desc->nameSpace) + ":" + desc->name
                : std::string();
}

} // namespace

// --- BakedRigResolver ---------------------------------------------------------

BakedRigResolver::BakedRigResolver(const rigExec::RigExecRuntimeReader *reader)
    : brainLoader::RigexecResolver(reader)
{
}

BakedRigResolver::~BakedRigResolver() = default;

std::unique_ptr<BakedRigResolver>
BakedRigResolver::Open(const std::string &path, std::string *error)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        if (error)
            *error = "cannot open " + path;
        return nullptr;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(stream)),
                               std::istreambuf_iterator<char>());
    std::string why;
    std::unique_ptr<BakedRigResolver> resolver =
        OpenBytes(std::move(bytes), &why);
    if (!resolver && error)
        *error = path + ": " + why;
    return resolver;
}

std::unique_ptr<BakedRigResolver>
BakedRigResolver::OpenBytes(std::vector<uint8_t> bytes, std::string *error)
{
    std::unique_ptr<rigExec::RigExecRuntimeReader> reader =
        OpenReader(bytes, error);
    if (!reader)
        return nullptr;
    auto resolver = std::make_unique<BakedRigResolver>(reader.get());
    resolver->_ownedReader = std::move(reader);
    // The reader may point into the image it was opened from.
    resolver->_ownedBytes = std::move(bytes);
    return resolver;
}

// --- live op outputs -----------------------------------------------------------

const char *
LiveTapRouteName(LiveTapRoute route)
{
    switch (route) {
    case LiveTapRoute::None:
        return "none";
    case LiveTapRoute::PoseOpOutput:
        return "poseOpOutput";
    case LiveTapRoute::SolverFrames:
        return "solverFrames";
    case LiveTapRoute::MovedProperty:
        return "movedProperty";
    }
    return "unknown";
}

LiveOpOutput
ClassifyLiveOpOutput(const std::string &name, const std::string &type,
                     rigExec::RigExecRigEvaluator &evaluator,
                     const rigExec::RigExecRigPose &pose)
{
    LiveOpOutput out;
    out.name = name;
    out.type = type;
    if (pose.opOutputs.count(name)) {
        out.route = LiveTapRoute::PoseOpOutput;
        return out;
    }
    const SdfPath path = SdfPath::IsValidPathString(name) ? SdfPath(name)
                                                          : SdfPath();
    if (!path.IsPrimPropertyPath()) {
        out.why = "the native pose publishes no op output named '" + name +
                  "', and the name is not <prim>.<port>";
        return out;
    }
    const SdfPath prim = path.GetPrimPath();
    if (type == "rig:PointFrameArray") {
        size_t index = 0;
        if (pose.served.Serves(rigExec::RigExecFrameDomain::SolverFrames) &&
            pose.served.Find(rigExec::RigExecFrameDomain::SolverFrames, prim,
                             &index)) {
            out.route = LiveTapRoute::SolverFrames;
            out.source = prim;
            return out;
        }
        out.why = "<" + prim.GetString() +
                  "> serves no solver frames in the native pose";
        return out;
    }
    if (type == "std:Float" || type == "std:Double") {
        // The mover's moved property, when the mover is its last revision.
        const std::vector<rigExec::RigExecMoverRecord> &order =
            evaluator.GetMoverOrder();
        const rigExec::RigExecMoverRecord *mover = nullptr;
        for (const rigExec::RigExecMoverRecord &record : order)
            if (record.moverPath == prim)
                mover = &record;
        if (!mover) {
            out.why = "<" + prim.GetString() +
                      "> is not a mover of the compiled rig, and the native "
                      "pose publishes only point-array op outputs";
            return out;
        }
        if (mover->targets.size() != 1 ||
            !mover->targets[0].IsPrimPropertyPath()) {
            out.why = "mover <" + prim.GetString() +
                      "> does not move exactly one property";
            return out;
        }
        const SdfPath target = mover->targets[0];
        const rigExec::RigExecMoverRecord *last = nullptr;
        for (const rigExec::RigExecMoverRecord &record : order)
            for (const SdfPath &t : record.targets)
                if (t == target)
                    last = &record;
        if (last != mover) {
            out.why = "mover <" + prim.GetString() + "> is not the last "
                      "revision of <" + target.GetString() +
                      ">, so the property's published value is not its output";
            return out;
        }
        if (pose.movedProperties.find(target) == pose.movedProperties.end()) {
            out.why = "the native pose does not publish <" +
                      target.GetString() + ">";
            return out;
        }
        out.route = LiveTapRoute::MovedProperty;
        out.source = target;
        return out;
    }
    out.why = "an op output of type " + (type.empty() ? "?" : type) +
              " has no value in the native pose (only std:Vec3fArray op "
              "outputs, solver frames and moved properties do)";
    return out;
}

// --- LiveRigResolver -------------------------------------------------------------

LiveRigResolver::LiveRigResolver(
    std::vector<uint8_t> bytes,
    std::unique_ptr<rigExec::RigExecRuntimeReader> reader)
    : BakedRigResolver(reader.get()), _bytes(std::move(bytes)),
      _reader(std::move(reader))
{
}

LiveRigResolver::~LiveRigResolver() = default;

std::unique_ptr<LiveRigResolver>
LiveRigResolver::Create(const UsdStagePtr &stage, const SdfPath &rig,
                        rigExec::RigExecRigEvaluator &evaluator,
                        std::string *error)
{
    std::vector<uint8_t> bytes;
    if (!BakeRigInMemory(stage, rig, &bytes, error))
        return nullptr;
    std::string why;
    std::unique_ptr<rigExec::RigExecRuntimeReader> reader =
        OpenReader(bytes, &why);
    if (!reader) {
        if (error)
            *error = "cannot open the in-memory bake of <" +
                     rig.GetString() + ">: " + why;
        return nullptr;
    }
    const rigExec::RigExecRuntimeReader *raw = reader.get();
    auto resolver =
        std::make_unique<LiveRigResolver>(std::move(bytes), std::move(reader));
    if (raw->GetOpOutputCount() > 0) {
        double start = stage->GetStartTimeCode();
        const rigExec::RigExecRigPose pose =
            evaluator.Evaluate(UsdTimeCode(start));
        for (size_t i = 0; i < raw->GetOpOutputCount(); ++i) {
            rigExec::RigExecRuntimeOpOutput output;
            raw->GetOpOutput(i, &output);
            resolver->_live.push_back(ClassifyLiveOpOutput(
                output.name, TypeNameOf(output.type), evaluator, pose));
        }
    }
    return resolver;
}

bool
LiveRigResolver::FindHostInput(const SdfPath &primOrProperty,
                               RigTargetHint hint, uint32_t *index,
                               uint8_t *hostKind, std::string *why)
{
    if (!BakedRigResolver::FindHostInput(primOrProperty, hint, index, hostKind,
                                         why))
        return false;
    const std::string &name = GetRigTable().inputs[*index].name;
    if (SdfPath::IsValidPathString(name) && SdfPath(name).IsPropertyPath())
        return true;
    if (why)
        *why = "host input '" + name + "' is a transform input named by a "
               "prim; a .rigexec takes it, but the native evaluator takes "
               "host inputs on attributes only, so the brain could not drive "
               "it in the DCC (docs/dcc.md, \"Live and baked tables\")";
    *index = brain::kNone;
    return false;
}

bool
LiveRigResolver::FindOpOutput(const SdfPath &property, brain::ValueType wanted,
                              uint32_t *index, brain::ValueType *type,
                              std::string *why)
{
    if (!BakedRigResolver::FindOpOutput(property, wanted, index, type, why))
        return false;
    const LiveOpOutput *live = *index < _live.size() ? &_live[*index] : nullptr;
    if (live && live->route != LiveTapRoute::None)
        return true;
    if (why)
        *why = "op output '" + GetName(property) +
               "' is published by the bake but has no live route in the "
               "native evaluator: " +
               (live ? live->why : std::string("not classified")) +
               ". The brain compiles against the .rigexec (brainbake) but "
               "cannot run in the DCC until rigExec's native evaluator "
               "publishes it (docs/dcc.md, \"Taps\")";
    return false;
}

std::string
LiveRigResolver::_MissingOpOutputAdvice() const
{
    return ". The live rig publishes exactly the op outputs a bake of this "
           "stage would: the ones named by the rig's rigExec:bake:opOutputs "
           "(a usdRig with the bake-published op outputs patch; "
           "docs/dcc.md, \"Taps\")";
}

// --- LiveTapReader ----------------------------------------------------------------

std::unique_ptr<LiveTapReader>
LiveTapReader::Bind(const brain::Program &program,
                    const LiveRigResolver &resolver, std::string *error)
{
    auto reader = std::make_unique<LiveTapReader>();
    const std::vector<LiveOpOutput> &live = resolver.GetLiveOpOutputs();
    for (uint32_t i = 0; i < program.taps.size(); ++i) {
        const brain::TapDef &def = program.taps[i];
        const auto fail = [&](const std::string &why) {
            if (error)
                *error = "tap " + std::to_string(i) + " '" + def.label +
                         "': " + why;
            return nullptr;
        };
        if (def.rigOpOutput >= live.size())
            return fail("op output " + std::to_string(def.rigOpOutput) +
                        " is past the live rig's " +
                        std::to_string(live.size()) + " op outputs");
        if (def.slot >= program.slots.size())
            return fail("slot " + std::to_string(def.slot) +
                        " is past the program's slots");
        const LiveOpOutput &output = live[def.rigOpOutput];
        if (output.route == LiveTapRoute::None)
            return fail("'" + output.name + "' has no live route: " +
                        output.why);
        Tap tap;
        tap.index = i;
        tap.slotType = program.slots[def.slot].type;
        tap.route = output.route;
        tap.name = output.name;
        tap.source = output.source;
        const brain::ValueType wanted =
            output.route == LiveTapRoute::MovedProperty
                ? brain::ValueType::Float
                : brain::ValueType::Float3;
        if (tap.slotType != wanted)
            return fail("'" + output.name + "' feeds " +
                        brain::ValueTypeName(wanted) + " values, the slot is " +
                        brain::ValueTypeName(tap.slotType));
        reader->_taps.push_back(tap);
    }
    return reader;
}

void
LiveTapReader::Collect(const rigExec::RigExecRigPose &pose)
{
    _staged.clear();
    for (Tap &tap : _taps) {
        switch (tap.route) {
        case LiveTapRoute::PoseOpOutput: {
            const auto found = pose.opOutputs.find(tap.name);
            if (found == pose.opOutputs.end() ||
                !found->second.IsHolding<VtVec3fArray>())
                break;
            for (const GfVec3f &p : found->second.UncheckedGet<VtVec3fArray>())
                _staged.emplace_back(tap.index,
                                     brain::Value::Float3(p[0], p[1], p[2]));
            break;
        }
        case LiveTapRoute::SolverFrames: {
            const rigExec::RigExecFrameDomain domain =
                rigExec::RigExecFrameDomain::SolverFrames;
            if (!pose.served.Serves(domain))
                break;
            size_t index = tap.cached;
            if (index >= pose.served.Count(domain) ||
                pose.served.Path(domain, index) != tap.source) {
                if (!pose.served.Find(domain, tap.source, &index))
                    break;
                tap.cached = index;
            }
            for (size_t f = 0; f < pose.served.SolverFrameCount(index); ++f) {
                const rigExec::RigExecPointFrame frame =
                    pose.served.SolverFrame(index, f);
                _staged.emplace_back(
                    tap.index, brain::Value::Float3(float(frame.points[0][0]),
                                                    float(frame.points[0][1]),
                                                    float(frame.points[0][2])));
            }
            break;
        }
        case LiveTapRoute::MovedProperty: {
            auto it = pose.movedProperties.end();
            if (tap.cached < pose.movedProperties.size() &&
                (pose.movedProperties.begin() + tap.cached)->first ==
                    tap.source) {
                it = pose.movedProperties.begin() + tap.cached;
            } else {
                it = pose.movedProperties.find(tap.source);
                if (it == pose.movedProperties.end())
                    break;
                tap.cached = size_t(it - pose.movedProperties.begin());
            }
            _StageMoved(tap, it->second);
            break;
        }
        case LiveTapRoute::None:
            break;
        }
    }
}

void
LiveTapReader::_StageMoved(const Tap &tap, const VtValue &v)
{
    if (v.IsHolding<float>())
        _staged.emplace_back(tap.index,
                             brain::Value::Float(v.UncheckedGet<float>()));
    else if (v.IsHolding<double>())
        _staged.emplace_back(
            tap.index, brain::Value::Float(float(v.UncheckedGet<double>())));
}

size_t
LiveTapReader::GetRouteCount(LiveTapRoute route) const
{
    size_t count = 0;
    for (const Tap &tap : _taps)
        count += tap.route == route ? 1 : 0;
    return count;
}

std::vector<SdfPath>
LiveTapReader::GetMovedPropertySources() const
{
    std::vector<SdfPath> sources;
    for (const Tap &tap : _taps)
        if (tap.route == LiveTapRoute::MovedProperty &&
            std::find(sources.begin(), sources.end(), tap.source) ==
                sources.end())
            sources.push_back(tap.source);
    return sources;
}

void
LiveTapReader::CollectMoved(const std::map<SdfPath, VtValue> &values)
{
    _staged.clear();
    for (const Tap &tap : _taps) {
        if (tap.route != LiveTapRoute::MovedProperty)
            continue;
        const auto found = values.find(tap.source);
        if (found != values.end())
            _StageMoved(tap, found->second);
    }
}

// --- value conversions --------------------------------------------------------------

namespace {

bool
Finite(const brain::Value &v)
{
    for (int i = 0; i < brain::ValueTypeFloatCount(v.type); ++i)
        if (!std::isfinite(v.f[i]))
            return false;
    return true;
}

} // namespace

bool
ValueFromVt(const VtValue &in, brain::Value *out)
{
    brain::Value v;
    if (in.IsHolding<double>()) {
        v = brain::Value::Float(float(in.UncheckedGet<double>()));
    } else if (in.IsHolding<float>()) {
        v = brain::Value::Float(in.UncheckedGet<float>());
    } else if (in.IsHolding<GfVec3d>()) {
        const GfVec3d &p = in.UncheckedGet<GfVec3d>();
        v = brain::Value::Float3(float(p[0]), float(p[1]), float(p[2]));
    } else if (in.IsHolding<GfVec3f>()) {
        const GfVec3f &p = in.UncheckedGet<GfVec3f>();
        v = brain::Value::Float3(p[0], p[1], p[2]);
    } else if (in.IsHolding<GfQuatd>()) {
        const GfQuatd &q = in.UncheckedGet<GfQuatd>();
        v = brain::Value::Quatf(float(q.GetImaginary()[0]),
                                float(q.GetImaginary()[1]),
                                float(q.GetImaginary()[2]), float(q.GetReal()));
    } else if (in.IsHolding<GfQuatf>()) {
        const GfQuatf &q = in.UncheckedGet<GfQuatf>();
        v = brain::Value::Quatf(q.GetImaginary()[0], q.GetImaginary()[1],
                                q.GetImaginary()[2], q.GetReal());
    } else if (in.IsHolding<GfMatrix4d>()) {
        const GfMatrix4d &m = in.UncheckedGet<GfMatrix4d>();
        const GfVec3d t = m.ExtractTranslation();
        if (m.ExtractRotationMatrix() == GfMatrix3d(1)) {
            v = brain::Value::Float3(float(t[0]), float(t[1]), float(t[2]));
        } else if (t == GfVec3d(0)) {
            const GfQuatd q = m.ExtractRotationQuat();
            v = brain::Value::Quatf(float(q.GetImaginary()[0]),
                                    float(q.GetImaginary()[1]),
                                    float(q.GetImaginary()[2]),
                                    float(q.GetReal()));
        } else {
            return false;
        }
    } else if (in.IsHolding<bool>()) {
        v = brain::Value::Bool(in.UncheckedGet<bool>());
    } else if (in.IsHolding<int>()) {
        v = brain::Value::Int(in.UncheckedGet<int>());
    } else {
        return false;
    }
    if (!Finite(v))
        return false;
    *out = v;
    return true;
}

VtValue
VtFromValue(const brain::Value &v, uint8_t hostKind)
{
    switch (hostKind) {
    case brain::kHostKindDouble:
        return VtValue(double(v.f[0]));
    case brain::kHostKindFloat:
        return VtValue(v.f[0]);
    case brain::kHostKindBool:
        return VtValue(v.i != 0);
    case brain::kHostKindInt:
        return VtValue(int(v.i));
    case brain::kHostKindVec3d:
        return VtValue(GfVec3d(double(v.f[0]), double(v.f[1]), double(v.f[2])));
    case brain::kHostKindVec3f:
        return VtValue(GfVec3f(v.f[0], v.f[1], v.f[2]));
    case brain::kHostKindMatrix4d: {
        // brainRuntime's conversion (rig.cpp): row-major, translation in
        // the last row, a quaternion's matrix computed in float.
        GfMatrix4d m(1);
        if (v.type == brain::ValueType::Float3) {
            m[3][0] = double(v.f[0]);
            m[3][1] = double(v.f[1]);
            m[3][2] = double(v.f[2]);
        } else {
            const float x = v.f[0], y = v.f[1], z = v.f[2], w = v.f[3];
            m[0][0] = double(1.0f - 2.0f * (y * y + z * z));
            m[0][1] = double(2.0f * (x * y + z * w));
            m[0][2] = double(2.0f * (z * x - y * w));
            m[1][0] = double(2.0f * (x * y - z * w));
            m[1][1] = double(1.0f - 2.0f * (z * z + x * x));
            m[1][2] = double(2.0f * (y * z + x * w));
            m[2][0] = double(2.0f * (z * x + y * w));
            m[2][1] = double(2.0f * (y * z - x * w));
            m[2][2] = double(1.0f - 2.0f * (x * x + y * y));
        }
        return VtValue(m);
    }
    default:
        return VtValue();
    }
}

} // namespace brainScene
