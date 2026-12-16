#include "core/rig_runtime.h"

#include "core/program_info.h"
#include "core/values.h"

#include "rigExec/api/registry.h"
#include "rigExecBinary/format.h"
#include "rigExecBuiltins/builtins.h"
#include "rigExecRigTypes/rigTypes.h"
#include "rigExecRuntime/runtime.h"
#include "rigExecStdTypes/stdTypes.h"

#include <climits>
#include <mutex>

namespace usdbrain {

RigBackend::~RigBackend() = default;

namespace {

// The last host value kind rigExec numbers (Vec3i).
constexpr uint8_t kLastHostKind = uint8_t(rigExec::RigExecHostValueKind::Vec3i);

std::mutex &
OpenMutex()
{
    static std::mutex mutex;
    return mutex;
}

// What one element of a published op output is. The table is brainRig's
// TapReader (libs/brainRig/rigBinding.h), over brain_value.
enum class Element : uint8_t {
    Bool,
    Int,
    UInt,
    Float,
    Double,
    Vec2f,
    Vec2d,
    Vec3f,
    Vec3d,
    Quatf,
    Quatd,
    Mat4f,
    Mat4d,
    PointFrame,
    PointLandmarks,
};

// One value, a RigExecArray of them, or the frames of a PointFrameArray.
enum class Holder : uint8_t { Single, Array, FrameArray };

struct Plan {
    uint32_t tap = 0;
    uint32_t opOutput = 0;
    Element element = Element::Float;
    Holder holder = Holder::Single;
    uint8_t target = BRAIN_FLOAT;
};

bool
CanConvert(Element element, uint8_t target)
{
    switch (element) {
    case Element::Bool:
    case Element::Int:
    case Element::UInt:
        return target == BRAIN_BOOL || target == BRAIN_INT || target == BRAIN_FLOAT;
    case Element::Float:
    case Element::Double:
        return target == BRAIN_FLOAT;
    case Element::Vec2f:
    case Element::Vec2d:
        return target == BRAIN_FLOAT2;
    case Element::Vec3f:
    case Element::Vec3d:
    case Element::PointFrame:
    case Element::PointLandmarks:
        return target == BRAIN_FLOAT3;
    case Element::Quatf:
    case Element::Quatd:
        return target == BRAIN_QUATF;
    case Element::Mat4f:
    case Element::Mat4d:
        return target == BRAIN_FLOAT3 || target == BRAIN_QUATF;
    }
    return false;
}

bool
Classify(uint32_t type, Element *element, Holder *holder)
{
    namespace S = rigExecStd;
    namespace R = rigExecRig;
    struct Row {
        const rigExec::RigExecTypeHandle &handle;
        Element element;
        Holder holder;
    };
    const Row rows[] = {
        {S::BoolType(), Element::Bool, Holder::Single},
        {S::IntType(), Element::Int, Holder::Single},
        {S::UIntType(), Element::UInt, Holder::Single},
        {S::FloatType(), Element::Float, Holder::Single},
        {S::DoubleType(), Element::Double, Holder::Single},
        {S::Vec2fType(), Element::Vec2f, Holder::Single},
        {S::Vec2dType(), Element::Vec2d, Holder::Single},
        {S::Vec3fType(), Element::Vec3f, Holder::Single},
        {S::Vec3dType(), Element::Vec3d, Holder::Single},
        {S::QuatfType(), Element::Quatf, Holder::Single},
        {S::QuatdType(), Element::Quatd, Holder::Single},
        {S::Mat4fType(), Element::Mat4f, Holder::Single},
        {S::Mat4dType(), Element::Mat4d, Holder::Single},
        {R::PointFrameType(), Element::PointFrame, Holder::Single},
        {R::PointLandmarksType(), Element::PointLandmarks, Holder::Single},
        {S::BoolArray(), Element::Bool, Holder::Array},
        {S::IntArray(), Element::Int, Holder::Array},
        {S::UIntArray(), Element::UInt, Holder::Array},
        {S::FloatArray(), Element::Float, Holder::Array},
        {S::DoubleArray(), Element::Double, Holder::Array},
        {S::Vec2fArray(), Element::Vec2f, Holder::Array},
        {S::Vec2dArray(), Element::Vec2d, Holder::Array},
        {S::Vec3fArray(), Element::Vec3f, Holder::Array},
        {S::Vec3dArray(), Element::Vec3d, Holder::Array},
        {S::QuatfArray(), Element::Quatf, Holder::Array},
        {S::QuatdArray(), Element::Quatd, Holder::Array},
        {S::Mat4fArray(), Element::Mat4f, Holder::Array},
        {S::Mat4dArray(), Element::Mat4d, Holder::Array},
        {R::PointFrameList(), Element::PointFrame, Holder::Array},
        {R::PointLandmarksList(), Element::PointLandmarks, Holder::Array},
        {R::PointFrameArrayType(), Element::PointFrame, Holder::FrameArray},
    };
    for (const Row &row : rows)
        if (row.handle.IsValid() && row.handle.Index() == type) {
            *element = row.element;
            *holder = row.holder;
            return true;
        }
    return false;
}

brain_value
FromInteger(int64_t v, uint8_t target)
{
    switch (target) {
    case BRAIN_BOOL:
        return MakeBool(v != 0);
    case BRAIN_INT:
        return MakeInt(v > INT32_MAX ? INT32_MAX : int32_t(v));
    default:
        return MakeFloat(float(v));
    }
}

template <class V>
brain_value
FromVec3(const V &v)
{
    return MakeFloat3(float(v[0]), float(v[1]), float(v[2]));
}

template <class Q>
brain_value
FromQuat(const Q &q)
{
    const auto &im = q.GetImaginary();
    return MakeQuatf(float(im[0]), float(im[1]), float(im[2]), float(q.GetReal()));
}

template <class M>
brain_value
FromMatrix(const M &m, uint8_t target)
{
    if (target == BRAIN_QUATF)
        return FromQuat(m.ExtractRotationQuat());
    return MakeFloat3(float(m._mtx[3][0]), float(m._mtx[3][1]), float(m._mtx[3][2]));
}

template <class T, class Convert>
size_t
FeedElements(const Plan &plan, const void *value, Convert convert,
             brain_instance *brain)
{
    const T *data = nullptr;
    size_t count = 0;
    switch (plan.holder) {
    case Holder::Single:
        data = static_cast<const T *>(value);
        count = 1;
        break;
    case Holder::Array: {
        const auto &array = *static_cast<const rigExecStd::RigExecArray<T> *>(value);
        data = array.Data();
        count = array.Size();
        break;
    }
    case Holder::FrameArray:
        break;
    }
    for (size_t i = 0; i < count; ++i) {
        const brain_value v = convert(data[i]);
        brain_feed_tap(brain, plan.tap, &v);
    }
    return count;
}

size_t
FeedFrames(const Plan &plan, const void *value, brain_instance *brain)
{
    const auto convert = [](const rigExecRig::PointFrame &frame) {
        return FromVec3(frame.points[0]);
    };
    if (plan.holder != Holder::FrameArray)
        return FeedElements<rigExecRig::PointFrame>(plan, value, convert, brain);
    const auto &frames = static_cast<const rigExecRig::PointFrameArray *>(value)->frames;
    for (size_t i = 0; i < frames.Size(); ++i) {
        const brain_value v = convert(frames[i]);
        brain_feed_tap(brain, plan.tap, &v);
    }
    return frames.Size();
}

size_t
Feed(const Plan &plan, const void *value, brain_instance *brain)
{
    namespace S = rigExecStd;
    const uint8_t target = plan.target;
    switch (plan.element) {
    case Element::Bool:
        return FeedElements<uint8_t>(
            plan, value, [target](uint8_t v) { return FromInteger(v != 0, target); },
            brain);
    case Element::Int:
        return FeedElements<int32_t>(
            plan, value, [target](int32_t v) { return FromInteger(v, target); }, brain);
    case Element::UInt:
        return FeedElements<uint32_t>(
            plan, value, [target](uint32_t v) { return FromInteger(v, target); }, brain);
    case Element::Float:
        return FeedElements<float>(
            plan, value, [](float v) { return MakeFloat(v); }, brain);
    case Element::Double:
        return FeedElements<double>(
            plan, value, [](double v) { return MakeFloat(float(v)); }, brain);
    case Element::Vec2f:
        return FeedElements<S::Vec2f>(
            plan, value, [](const S::Vec2f &v) { return MakeFloat2(v[0], v[1]); }, brain);
    case Element::Vec2d:
        return FeedElements<S::Vec2d>(
            plan, value,
            [](const S::Vec2d &v) { return MakeFloat2(float(v[0]), float(v[1])); }, brain);
    case Element::Vec3f:
        return FeedElements<S::Vec3f>(
            plan, value, [](const S::Vec3f &v) { return FromVec3(v); }, brain);
    case Element::Vec3d:
        return FeedElements<S::Vec3d>(
            plan, value, [](const S::Vec3d &v) { return FromVec3(v); }, brain);
    case Element::Quatf:
        return FeedElements<S::Quatf>(
            plan, value, [](const S::Quatf &q) { return FromQuat(q); }, brain);
    case Element::Quatd:
        return FeedElements<S::Quatd>(
            plan, value, [](const S::Quatd &q) { return FromQuat(q); }, brain);
    case Element::Mat4f:
        return FeedElements<S::Mat4f>(
            plan, value, [target](const S::Mat4f &m) { return FromMatrix(m, target); },
            brain);
    case Element::Mat4d:
        return FeedElements<S::Mat4d>(
            plan, value, [target](const S::Mat4d &m) { return FromMatrix(m, target); },
            brain);
    case Element::PointFrame:
        return FeedFrames(plan, value, brain);
    case Element::PointLandmarks:
        return FeedElements<rigExecRig::PointLandmarks>(
            plan, value,
            [](const rigExecRig::PointLandmarks &points) { return FromVec3(points[0]); },
            brain);
    }
    return 0;
}

std::string
TypeName(uint32_t type)
{
    if (!rigExec::RigExecRegistry::IsInitialized())
        return "type " + std::to_string(type);
    const rigExec::RigExecRegistry &registry = rigExec::RigExecRegistry::Get();
    if (type >= registry.TypeCount() || !registry.TypeAt(type).desc)
        return "type " + std::to_string(type);
    const rigExec::RigExecTypeDesc &desc = *registry.TypeAt(type).desc;
    return std::string(desc.nameSpace) + ":" + desc.name;
}

} // namespace

struct RigRuntime::Impl {
    std::unique_ptr<rigExec::RigExecRuntimeReader> reader;
    std::vector<Plan> plans;
    // GetOpOutput copies the output's name into this; its capacity is
    // reserved at bind so a read allocates nothing.
    rigExec::RigExecRuntimeOpOutput scratch;
    bool evaluated = false;
};

RigRuntime::RigRuntime(_FactoryTag) : _impl(std::make_unique<Impl>())
{
}

RigRuntime::~RigRuntime() = default;

uint32_t
RigRuntime::GetFormatVersion()
{
    return uint32_t(rigExec::RigExecFormatVersion);
}

uint32_t
RigRuntime::GetRegistryAbi()
{
    return uint32_t(rigExec::kRigExecRegistryAbiVersion);
}

std::unique_ptr<RigRuntime>
RigRuntime::Open(const uint8_t *bytes, size_t size, std::string *error)
{
    auto rig = std::make_unique<RigRuntime>(_FactoryTag(0));
    std::string message;
    {
        std::lock_guard<std::mutex> lock(OpenMutex());
        rig->_impl->reader = rigExec::RigExecRuntimeReader::Open(
            bytes, size, rigExec::RigExecBuiltinRegistrations(), &message);
    }
    if (!rig->_impl->reader) {
        if (error)
            *error = message.empty() ? std::string("the .rigexec was refused") : message;
        return nullptr;
    }
    rigExec::RigExecRuntimeReader &reader = *rig->_impl->reader;
    const size_t inputs = reader.GetHostInputCount();
    rig->_inputNames.resize(inputs);
    rig->_inputKinds.resize(inputs);
    for (size_t i = 0; i < inputs; ++i) {
        const rigExec::RigExecHostInputInfo &info = reader.GetHostInputInfo(i);
        rig->_inputNames[i] = info.name;
        rig->_inputKinds[i] = uint8_t(info.kind);
    }
    const size_t outputs = reader.GetOpOutputCount();
    rig->_opOutputNames.resize(outputs);
    rigExec::RigExecRuntimeOpOutput output;
    for (size_t i = 0; i < outputs; ++i) {
        reader.GetOpOutput(i, &output);
        rig->_opOutputNames[i] = output.name;
    }

    std::vector<const char *> inputNames(inputs), outputNames(outputs);
    for (size_t i = 0; i < inputs; ++i)
        inputNames[i] = rig->_inputNames[i].c_str();
    for (size_t i = 0; i < outputs; ++i)
        outputNames[i] = rig->_opOutputNames[i].c_str();
    rig->_tableHash = brain_hash_rig_table(
        inputs ? inputNames.data() : nullptr, inputs ? rig->_inputKinds.data() : nullptr,
        inputs, outputs ? outputNames.data() : nullptr, outputs);

    // A fresh reader evaluates its bake-time defaults: this fixes the joint
    // list and gives a rest pose before the first tick.
    if (!reader.Execute(&message)) {
        if (error)
            *error = "the rig does not evaluate at its defaults: " + message;
        return nullptr;
    }
    rig->_impl->evaluated = true;
    for (const rigExec::RigExecRuntimeJointMatrix &joint : reader.GetJointPoseMatrices())
        rig->_jointPaths.push_back(joint.path);
    return rig;
}

uint32_t
RigRuntime::FindInput(const std::string &name) const
{
    size_t index = 0;
    if (_impl->reader->FindHostInput(name, &index))
        return uint32_t(index);
    return BRAIN_NONE;
}

bool
RigRuntime::CheckProgram(const ProgramInfo &program, std::string *error) const
{
    return program.CheckRig(_tableHash, GetFormatVersion(), GetRegistryAbi(), error);
}

bool
RigRuntime::BindTaps(const ProgramInfo &program, std::string *error)
{
    Impl &impl = *_impl;
    impl.plans.clear();
    const auto &taps = program.GetTaps();
    impl.plans.reserve(taps.size());
    size_t longestName = 0;
    for (size_t t = 0; t < taps.size(); ++t) {
        const ProgramInfo::Tap &tap = taps[t];
        const std::string prefix =
            "tap '" + tap.label + "' (tap " + std::to_string(t) + ") ";
        if (tap.rigOutput >= _opOutputNames.size()) {
            if (error)
                *error = prefix + "names rig op output " + std::to_string(tap.rigOutput) +
                         ", but the rig publishes " +
                         std::to_string(_opOutputNames.size());
            return false;
        }
        rigExec::RigExecRuntimeOpOutput output;
        impl.reader->GetOpOutput(tap.rigOutput, &output);
        if (output.name.size() > longestName)
            longestName = output.name.size();
        Plan plan;
        plan.tap = uint32_t(t);
        plan.opOutput = tap.rigOutput;
        plan.target = tap.type;
        const std::string what =
            "rig op output '" + output.name + "' (" + TypeName(output.type) + ")";
        if (!Classify(output.type, &plan.element, &plan.holder)) {
            if (error)
                *error = prefix + "reads " + what + ", a type no brain value can be made from";
            return false;
        }
        if (!CanConvert(plan.element, plan.target)) {
            if (error)
                *error = prefix + "reads " + what + ", which cannot become a " +
                         ValueTypeName(plan.target);
            return false;
        }
        impl.plans.push_back(plan);
    }
    impl.scratch.name.reserve(longestName);
    return true;
}

bool
RigRuntime::Bind(const ProgramInfo &program, std::string *error)
{
    return CheckProgram(program, error) && BindTaps(program, error);
}

bool
RigRuntime::SetInput(uint32_t input, uint8_t hostKind, const void *value)
{
    if (!value || hostKind > kLastHostKind || input >= _inputNames.size()) {
        ++_failures;
        _lastError = "set rig input " + std::to_string(input) + ": bad index, kind or value";
        return false;
    }
    rigExec::RigExecHostValue v;
    v.kind = rigExec::RigExecHostValueKind(hostKind);
    v.data = value;
    v.count = 1;
    if (_impl->reader->SetHostInput(input, v, &_scratch))
        return true;
    ++_failures;
    _lastError = "set rig input " + _inputNames[input] + ": " + _scratch;
    _scratch.clear();
    return false;
}

bool
RigRuntime::ResetInput(uint32_t input)
{
    if (input >= _inputNames.size()) {
        ++_failures;
        _lastError = "reset rig input " + std::to_string(input) + ": no such input";
        return false;
    }
    if (_impl->reader->ResetHostInput(input, &_scratch))
        return true;
    ++_failures;
    _lastError = "reset rig input " + _inputNames[input] + ": " + _scratch;
    _scratch.clear();
    return false;
}

void
RigRuntime::Commit()
{
    _impl->reader->CommitHostInputs(false);
}

bool
RigRuntime::Evaluate()
{
    rigExec::RigExecRuntimeReader &reader = *_impl->reader;
    if (!reader.Execute(&_scratch)) {
        _lastError = "rig evaluation failed: " + _scratch;
        _scratch.clear();
        _impl->evaluated = false;
        return false;
    }
    // Windowed operations (secondary motion, cloth) keep the frames a game
    // loop advanced through.
    if (reader.GetWindowedOperationCount() != 0)
        reader.PushHistory();
    _impl->evaluated = true;
    return true;
}

size_t
RigRuntime::FeedTaps(brain_instance *brain)
{
    Impl &impl = *_impl;
    if (!impl.evaluated)
        return 0;
    size_t fed = 0;
    for (const Plan &plan : impl.plans) {
        if (!impl.reader->GetOpOutput(plan.opOutput, &impl.scratch) || !impl.scratch.value)
            continue;
        fed += Feed(plan, impl.scratch.value, brain);
    }
    return fed;
}

bool
RigRuntime::ReadJointPoses(const RigSpace &space, Xform *out)
{
    if (!_impl->evaluated)
        return false;
    // GetJointPoseMatrices returns a new vector (with each joint's path) on
    // every call: rigExec offers no allocation-free view of the posed
    // frames. This is the one allocation of a step with a real rig.
    const std::vector<rigExec::RigExecRuntimeJointMatrix> joints =
        _impl->reader->GetJointPoseMatrices();
    if (joints.size() != _jointPaths.size())
        return false;
    for (size_t j = 0; j < joints.size(); ++j)
        out[j] = XformFromRig(&joints[j].matrix._mtx[0][0], space);
    return true;
}

} // namespace usdbrain
