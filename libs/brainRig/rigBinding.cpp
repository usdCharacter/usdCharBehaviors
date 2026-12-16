#include "brainRig/rigBinding.h"

#include "brainBinary/binary.h"
#include "brainBinary/hostKinds.h"

#include "rigExec/api/registry.h"
#include "rigExecBinary/format.h"
#include "rigExecRigTypes/rigTypes.h"
#include "rigExecRuntime/runtime.h"
#include "rigExecStdTypes/stdTypes.h"

#include <climits>

namespace brain {

// The host kind numbers a brain program stores (brainBinary/hostKinds.h)
// are rigExec's.
#define BRAIN_RIG_KIND_IS(name)                                                \
    static_assert(uint8_t(rigExec::RigExecHostValueKind::name) ==              \
                      kHostKind##name,                                         \
                  "host kind " #name " is not numbered as usdBrain expects")
BRAIN_RIG_KIND_IS(Double);
BRAIN_RIG_KIND_IS(Float);
BRAIN_RIG_KIND_IS(Bool);
BRAIN_RIG_KIND_IS(Int);
BRAIN_RIG_KIND_IS(Matrix4d);
BRAIN_RIG_KIND_IS(Token);
BRAIN_RIG_KIND_IS(Vec3d);
BRAIN_RIG_KIND_IS(Vec3f);
BRAIN_RIG_KIND_IS(IntArray);
BRAIN_RIG_KIND_IS(FloatArray);
BRAIN_RIG_KIND_IS(DoubleArray);
BRAIN_RIG_KIND_IS(Vec2fArray);
BRAIN_RIG_KIND_IS(Vec3fArray);
BRAIN_RIG_KIND_IS(Vec3dArray);
BRAIN_RIG_KIND_IS(Matrix4dArray);
BRAIN_RIG_KIND_IS(TokenArray);
BRAIN_RIG_KIND_IS(BoolArray);
BRAIN_RIG_KIND_IS(Vec3i);
#undef BRAIN_RIG_KIND_IS
static_assert(uint8_t(rigExec::RigExecHostValueKind::Vec3i) + 1 == kHostKindCount,
              "hostKinds.h does not list every rigExec host value kind");

namespace {

// The last kind rigExec numbers.
constexpr uint8_t kLastHostKind = uint8_t(rigExec::RigExecHostValueKind::Vec3i);

} // namespace

RigHost::RigHost(rigExec::RigExecHostInputs *inputs, Host *other)
    : _inputs(inputs), _other(other)
{
}

bool
RigHost::_Fail(uint32_t input, const char *what, const std::string &reason)
{
    ++_failureCount;
    _lastError = what;
    _lastError += " rig input ";
    _lastError += std::to_string(input);
    if (_inputs && input < _inputs->GetHostInputCount()) {
        _lastError += " (";
        _lastError += _inputs->GetHostInputInfo(input).name;
        _lastError += ")";
    }
    _lastError += ": ";
    _lastError += reason.empty() ? std::string("the rig refused it") : reason;
    return false;
}

bool
RigHost::SetRigInput(uint32_t input, uint8_t hostKind, const void *data)
{
    if (!_inputs)
        return _Fail(input, "set", "no rig is bound");
    if (!data)
        return _Fail(input, "set", "no value was given");
    if (hostKind > kLastHostKind)
        return _Fail(input, "set",
                     "host kind " + std::to_string(hostKind) +
                         " is not a rigExec value kind");
    if (input >= _inputs->GetHostInputCount())
        return _Fail(input, "set",
                     "the rig has " +
                         std::to_string(_inputs->GetHostInputCount()) +
                         " host inputs");
    rigExec::RigExecHostValue value;
    value.kind = rigExec::RigExecHostValueKind(hostKind);
    value.data = data;
    value.count = 1;
    _scratch.clear();
    if (_inputs->SetHostInput(input, value, &_scratch))
        return true;
    return _Fail(input, "set", _scratch);
}

bool
RigHost::ResetRigInput(uint32_t input)
{
    if (!_inputs)
        return _Fail(input, "reset", "no rig is bound");
    if (input >= _inputs->GetHostInputCount())
        return _Fail(input, "reset",
                     "the rig has " +
                         std::to_string(_inputs->GetHostInputCount()) +
                         " host inputs");
    _scratch.clear();
    if (_inputs->ResetHostInput(input, &_scratch))
        return true;
    return _Fail(input, "reset", _scratch);
}

void
RigHost::CommitRigInputs()
{
    if (!_inputs)
        return;
    _inputs->CommitHostInputs(_timeMoved);
    ++_commitCount;
}

bool
RigHost::QuerySensor(uint32_t sensor, Value *result, float *confidence)
{
    return _other && _other->QuerySensor(sensor, result, confidence);
}

void
RigHost::EmitEvent(uint32_t output, EventPhase phase, const Value *payload,
                   size_t payloadCount)
{
    if (_other)
        _other->EmitEvent(output, phase, payload, payloadCount);
}

void
RigHost::MoveCapsule(const float velocity[3], float dt)
{
    if (_other)
        _other->MoveCapsule(velocity, dt);
}

void
RigHost::MoveCapsuleOutput(uint32_t output, const float velocity[3], float dt)
{
    if (_other)
        _other->MoveCapsuleOutput(output, velocity, dt);
}

void
RigHost::OnDragReleased(uint32_t rigInput, const Value &value,
                        ManipCommit commit)
{
    if (_other)
        _other->OnDragReleased(rigInput, value, commit);
}

void
RigHost::ClearErrors()
{
    _failureCount = 0;
    _lastError.clear();
}

RigTable
MakeRigTable(const rigExec::RigExecHostInputs &inputs)
{
    RigTable table;
    const size_t count = inputs.GetHostInputCount();
    table.inputs.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const rigExec::RigExecHostInputInfo &info = inputs.GetHostInputInfo(i);
        RigTable::Input input;
        input.name = info.name;
        input.hostKind = uint8_t(info.kind);
        table.inputs.push_back(std::move(input));
    }
    return table;
}

RigTable
MakeRigTable(const rigExec::RigExecRuntimeReader &reader)
{
    RigTable table =
        MakeRigTable(static_cast<const rigExec::RigExecHostInputs &>(reader));
    const size_t count = reader.GetOpOutputCount();
    table.opOutputs.reserve(count);
    rigExec::RigExecRuntimeOpOutput output;
    for (size_t i = 0; i < count; ++i) {
        reader.GetOpOutput(i, &output);
        table.opOutputs.push_back(output.name);
    }
    return table;
}

RigPin
MakeRigPin(const RigTable &table)
{
    RigPin pin;
    pin.rigexecFormatVersion = rigExec::RigExecFormatVersion;
    pin.registryAbiVersion = rigExec::kRigExecRegistryAbiVersion;
    pin.tableHash = HashRigTable(table);
    return pin;
}

bool
CheckRigPin(const Program &program, const rigExec::RigExecRuntimeReader &reader,
            std::string *error)
{
    const RigTable table = MakeRigTable(reader);
    return CheckRigPin(program, &table, rigExec::RigExecFormatVersion,
                       rigExec::kRigExecRegistryAbiVersion, error);
}

namespace {

// What one element of an op output is.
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

// How the elements are held: one value, a RigExecArray of them, or the
// frames of a PointFrameArray.
enum class Holder : uint8_t { Single, Array, FrameArray };

struct Plan {
    uint32_t tap = 0;
    uint32_t opOutput = 0;
    Element element = Element::Float;
    Holder holder = Holder::Single;
    ValueType target = ValueType::Float;
};

bool
CanConvert(Element element, ValueType target)
{
    switch (element) {
    case Element::Bool:
    case Element::Int:
    case Element::UInt:
        return target == ValueType::Bool || target == ValueType::Int ||
               target == ValueType::Float;
    case Element::Float:
    case Element::Double:
        return target == ValueType::Float;
    case Element::Vec2f:
    case Element::Vec2d:
        return target == ValueType::Float2;
    case Element::Vec3f:
    case Element::Vec3d:
    case Element::PointFrame:
    case Element::PointLandmarks:
        return target == ValueType::Float3;
    case Element::Quatf:
    case Element::Quatd:
        return target == ValueType::Quatf;
    case Element::Mat4f:
    case Element::Mat4d:
        return target == ValueType::Float3 || target == ValueType::Quatf;
    }
    return false;
}

// Finds what registered type \p type holds. False for a type no tap reads.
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

Value
FromInteger(int64_t v, ValueType target)
{
    switch (target) {
    case ValueType::Bool:
        return Value::Bool(v != 0);
    case ValueType::Int:
        return Value::Int(v > INT32_MAX ? INT32_MAX : int32_t(v));
    default:
        return Value::Float(float(v));
    }
}

template <class V>
Value
FromVec3(const V &v)
{
    return Value::Float3(float(v[0]), float(v[1]), float(v[2]));
}

template <class Q>
Value
FromQuat(const Q &q)
{
    const auto &im = q.GetImaginary();
    return Value::Quatf(float(im[0]), float(im[1]), float(im[2]),
                        float(q.GetReal()));
}

template <class M>
Value
FromMatrix(const M &m, ValueType target)
{
    if (target == ValueType::Quatf)
        return FromQuat(m.ExtractRotationQuat());
    return Value::Float3(float(m._mtx[3][0]), float(m._mtx[3][1]),
                         float(m._mtx[3][2]));
}

// Feeds the \p count elements of type T at \p data, each through \p convert.
template <class T, class Convert>
size_t
FeedElements(const Plan &plan, const void *value, Convert convert,
             TapReader::Callback callback, void *context)
{
    const T *data = nullptr;
    size_t count = 0;
    switch (plan.holder) {
    case Holder::Single:
        data = static_cast<const T *>(value);
        count = 1;
        break;
    case Holder::Array: {
        const auto &array =
            *static_cast<const rigExecStd::RigExecArray<T> *>(value);
        data = array.Data();
        count = array.Size();
        break;
    }
    case Holder::FrameArray:
        // Only PointFrame elements are planned with this holder; see
        // FeedFrames.
        break;
    }
    for (size_t i = 0; i < count; ++i)
        callback(context, plan.tap, convert(data[i]));
    return count;
}

size_t
FeedFrames(const Plan &plan, const void *value, TapReader::Callback callback,
           void *context)
{
    const auto convert = [](const rigExecRig::PointFrame &frame) {
        return FromVec3(frame.points[0]);
    };
    if (plan.holder != Holder::FrameArray)
        return FeedElements<rigExecRig::PointFrame>(plan, value, convert,
                                                    callback, context);
    const auto &frames =
        static_cast<const rigExecRig::PointFrameArray *>(value)->frames;
    for (size_t i = 0; i < frames.Size(); ++i)
        callback(context, plan.tap, convert(frames[i]));
    return frames.Size();
}

size_t
Feed(const Plan &plan, const void *value, TapReader::Callback callback,
     void *context)
{
    namespace S = rigExecStd;
    const ValueType target = plan.target;
    switch (plan.element) {
    case Element::Bool:
        return FeedElements<uint8_t>(
            plan, value,
            [target](uint8_t v) { return FromInteger(v != 0, target); },
            callback, context);
    case Element::Int:
        return FeedElements<int32_t>(
            plan, value, [target](int32_t v) { return FromInteger(v, target); },
            callback, context);
    case Element::UInt:
        return FeedElements<uint32_t>(
            plan, value,
            [target](uint32_t v) { return FromInteger(v, target); }, callback,
            context);
    case Element::Float:
        return FeedElements<float>(
            plan, value, [](float v) { return Value::Float(v); }, callback,
            context);
    case Element::Double:
        return FeedElements<double>(
            plan, value, [](double v) { return Value::Float(float(v)); },
            callback, context);
    case Element::Vec2f:
        return FeedElements<S::Vec2f>(
            plan, value,
            [](const S::Vec2f &v) { return Value::Float2(v[0], v[1]); },
            callback, context);
    case Element::Vec2d:
        return FeedElements<S::Vec2d>(
            plan, value,
            [](const S::Vec2d &v) {
                return Value::Float2(float(v[0]), float(v[1]));
            },
            callback, context);
    case Element::Vec3f:
        return FeedElements<S::Vec3f>(
            plan, value, [](const S::Vec3f &v) { return FromVec3(v); },
            callback, context);
    case Element::Vec3d:
        return FeedElements<S::Vec3d>(
            plan, value, [](const S::Vec3d &v) { return FromVec3(v); },
            callback, context);
    case Element::Quatf:
        return FeedElements<S::Quatf>(
            plan, value, [](const S::Quatf &q) { return FromQuat(q); },
            callback, context);
    case Element::Quatd:
        return FeedElements<S::Quatd>(
            plan, value, [](const S::Quatd &q) { return FromQuat(q); },
            callback, context);
    case Element::Mat4f:
        return FeedElements<S::Mat4f>(
            plan, value,
            [target](const S::Mat4f &m) { return FromMatrix(m, target); },
            callback, context);
    case Element::Mat4d:
        return FeedElements<S::Mat4d>(
            plan, value,
            [target](const S::Mat4d &m) { return FromMatrix(m, target); },
            callback, context);
    case Element::PointFrame:
        return FeedFrames(plan, value, callback, context);
    case Element::PointLandmarks:
        return FeedElements<rigExecRig::PointLandmarks>(
            plan, value,
            [](const rigExecRig::PointLandmarks &points) {
                return FromVec3(points[0]);
            },
            callback, context);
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

struct TapReader::Impl {
    const rigExec::RigExecRuntimeReader *reader = nullptr;
    std::vector<Plan> plans;
    // GetOpOutput copies the output's name; this keeps the storage, so a
    // read after the first allocates nothing.
    rigExec::RigExecRuntimeOpOutput scratch;
};

TapReader::TapReader(_FactoryTag) : _impl(std::make_unique<Impl>())
{
}

TapReader::~TapReader() = default;

std::unique_ptr<TapReader>
TapReader::Create(const Program &program,
                  const rigExec::RigExecRuntimeReader &reader,
                  std::string *error)
{
    const auto fail = [error](const TapDef &tap, size_t index,
                              const std::string &what) {
        if (error)
            *error = "tap '" + tap.label + "' (tap " + std::to_string(index) +
                     ") " + what;
        return nullptr;
    };
    std::unique_ptr<TapReader> result =
        std::make_unique<TapReader>(_FactoryTag(0));
    Impl &impl = *result->_impl;
    impl.reader = &reader;
    impl.plans.reserve(program.taps.size());
    const size_t outputCount = reader.GetOpOutputCount();
    size_t longestName = 0;
    for (size_t t = 0; t < program.taps.size(); ++t) {
        const TapDef &tap = program.taps[t];
        if (tap.rigOpOutput >= outputCount)
            return fail(tap, t,
                        "names rig op output " +
                            std::to_string(tap.rigOpOutput) +
                            ", but the rig publishes " +
                            std::to_string(outputCount));
        if (tap.slot >= program.slots.size())
            return fail(tap, t,
                        "names slot " + std::to_string(tap.slot) +
                            ", but the program has " +
                            std::to_string(program.slots.size()));
        rigExec::RigExecRuntimeOpOutput output;
        reader.GetOpOutput(tap.rigOpOutput, &output);
        longestName = output.name.size() > longestName ? output.name.size()
                                                       : longestName;
        Plan plan;
        plan.tap = uint32_t(t);
        plan.opOutput = tap.rigOpOutput;
        plan.target = program.slots[tap.slot].type;
        const std::string what = "rig op output '" + output.name + "' (" +
                                 TypeName(output.type) + ")";
        if (!Classify(output.type, &plan.element, &plan.holder))
            return fail(tap, t,
                        "reads " + what +
                            ", a type no brain value can be made from");
        if (!CanConvert(plan.element, plan.target))
            return fail(tap, t,
                        "reads " + what + ", which cannot fill its " +
                            ValueTypeName(plan.target) + " slot '" +
                            program.slots[tap.slot].label + "'");
        impl.plans.push_back(plan);
    }
    impl.scratch.name.reserve(longestName);
    return result;
}

size_t
TapReader::GetTapCount() const
{
    return _impl->plans.size();
}

size_t
TapReader::ForEach(Callback callback, void *context)
{
    Impl &impl = *_impl;
    size_t fed = 0;
    for (const Plan &plan : impl.plans) {
        if (!impl.reader->GetOpOutput(plan.opOutput, &impl.scratch) ||
            !impl.scratch.value)
            continue;
        fed += Feed(plan, impl.scratch.value, callback, context);
    }
    return fed;
}

size_t
TapReader::Read(std::vector<std::pair<uint32_t, Value>> *out)
{
    out->clear();
    return Visit([out](uint32_t tap, const Value &value) {
        out->emplace_back(tap, value);
    });
}

} // namespace brain
