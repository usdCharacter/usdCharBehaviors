#include "brainRig/jointAngles.h"

#include "rigExec/api/registry.h"
#include "rigExecRuntime/runtime.h"
#include "rigExecStdTypes/stdTypes.h"

#include <cmath>
#include <limits>

namespace brain {

namespace {

/// The upper 3x3 of \p m with its rows made orthonormal, in row order.
/// False for a matrix with a row that is zero or lies along the others.
bool
Rotation(const double m[16], double r[3][3])
{
    for (int i = 0; i < 3; ++i) {
        double row[3] = {m[4 * i], m[4 * i + 1], m[4 * i + 2]};
        for (int k = 0; k < i; ++k) {
            const double d = row[0] * r[k][0] + row[1] * r[k][1] + row[2] * r[k][2];
            for (int c = 0; c < 3; ++c)
                row[c] -= d * r[k][c];
        }
        const double length =
            std::sqrt(row[0] * row[0] + row[1] * row[1] + row[2] * row[2]);
        if (!(length > 1e-12) || !std::isfinite(length))
            return false;
        for (int c = 0; c < 3; ++c)
            r[i][c] = row[c] / length;
    }
    return true;
}

/// a * transpose(b): for rotations, a * inverse(b).
void
MulTranspose(const double a[3][3], const double b[3][3], double out[3][3])
{
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            out[i][j] = a[i][0] * b[j][0] + a[i][1] * b[j][1] + a[i][2] * b[j][2];
}

template <class Matrix>
void
ToDoubles(const Matrix &m, double out[16])
{
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            out[4 * r + c] = double(m._mtx[r][c]);
}

} // namespace

double
HingeAngle(const double joint[16], const double *parent,
           const double jointRest[16], const double *parentRest,
           const float axis[3])
{
    double a[3] = {double(axis[0]), double(axis[1]), double(axis[2])};
    const double length = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    // No angle at all for a degenerate input: NaN, which Read refuses, so
    // a joint scaled to nothing or a pose gone NaN is never published as
    // the target 0 (a JointLoop would drive the robot there).
    const double none = std::numeric_limits<double>::quiet_NaN();
    if (!(length > 0) || !std::isfinite(length))
        return none;
    for (double &c : a)
        c /= length;

    double local[3][3], rest[3][3];
    if (!Rotation(joint, local) || !Rotation(jointRest, rest))
        return none;
    if (parent && parentRest) {
        double p[3][3], pr[3][3], l[3][3], r[3][3];
        if (!Rotation(parent, p) || !Rotation(parentRest, pr))
            return none;
        MulTranspose(local, p, l);
        MulTranspose(rest, pr, r);
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                local[i][j] = l[i][j];
                rest[i][j] = r[i][j];
            }
    }
    // Q = L * inverse(R), a row-vector rotation: the joint's turn in its
    // own rest frame.
    double q[3][3];
    MulTranspose(local, rest, q);

    // Twist about the axis. For a rotation by t about unit axis n in the
    // row-vector convention, the antisymmetric part holds sin(t) * n:
    // (q12 - q21, q20 - q02, q01 - q10) = 2 sin(t) n, and the trace is
    // 1 + 2 cos(t). With the quaternion (v, w) of Q, v = sin(t/2) n and
    // w = cos(t/2), the twist about a is 2 * atan2(v . a, w). The
    // quaternion is taken by the branch with the largest pivot, so the
    // result holds near t = pi as well.
    const double trace = q[0][0] + q[1][1] + q[2][2];
    double v[3], w;
    if (trace > 0) {
        const double s = std::sqrt(trace + 1.0) * 2; // 4w
        w = 0.25 * s;
        v[0] = (q[1][2] - q[2][1]) / s;
        v[1] = (q[2][0] - q[0][2]) / s;
        v[2] = (q[0][1] - q[1][0]) / s;
    } else if (q[0][0] > q[1][1] && q[0][0] > q[2][2]) {
        const double s = std::sqrt(1.0 + q[0][0] - q[1][1] - q[2][2]) * 2; // 4x
        w = (q[1][2] - q[2][1]) / s;
        v[0] = 0.25 * s;
        v[1] = (q[0][1] + q[1][0]) / s;
        v[2] = (q[0][2] + q[2][0]) / s;
    } else if (q[1][1] > q[2][2]) {
        const double s = std::sqrt(1.0 + q[1][1] - q[0][0] - q[2][2]) * 2; // 4y
        w = (q[2][0] - q[0][2]) / s;
        v[0] = (q[0][1] + q[1][0]) / s;
        v[1] = 0.25 * s;
        v[2] = (q[1][2] + q[2][1]) / s;
    } else {
        const double s = std::sqrt(1.0 + q[2][2] - q[0][0] - q[1][1]) * 2; // 4z
        w = (q[0][1] - q[1][0]) / s;
        v[0] = (q[0][2] + q[2][0]) / s;
        v[1] = (q[1][2] + q[2][1]) / s;
        v[2] = 0.25 * s;
    }
    const double along = v[0] * a[0] + v[1] * a[1] + v[2] * a[2];
    double angle = 2 * std::atan2(along, w);
    const double pi = 3.14159265358979323846;
    if (angle > pi)
        angle -= 2 * pi;
    if (angle <= -pi)
        angle += 2 * pi;
    return std::isfinite(angle) ? angle : none;
}

struct JointAngleReader::Impl {
    std::vector<BridgeJointDef> joints;
    bool anyPose = false;
    // Per OpOutput joint: whether the output is a float (else a double).
    std::vector<uint8_t> isFloat;
    // Read's scratch, sized at Create so a read allocates nothing: the
    // angles before they are known good, and GetOpOutput's copy (its name
    // reserved to the longest output read).
    std::vector<double> values;
    rigExec::RigExecRuntimeOpOutput scratch;
};

JointAngleReader::JointAngleReader(_FactoryTag) {}
JointAngleReader::~JointAngleReader() = default;

std::unique_ptr<JointAngleReader>
JointAngleReader::Create(const Program &program, uint32_t bridge,
                         const rigExec::RigExecRuntimeReader &reader,
                         std::string *error)
{
    const auto fail = [error](const std::string &what) {
        if (error)
            *error = what;
        return nullptr;
    };
    if (bridge >= program.bridges.size())
        return fail("the program has " + std::to_string(program.bridges.size()) +
                    " hardware bridges; there is no bridge " +
                    std::to_string(bridge));
    const HardwareBridgeDef &b = program.bridges[bridge];
    std::unique_ptr<JointAngleReader> out =
        std::make_unique<JointAngleReader>(_FactoryTag(0));
    out->_impl = std::make_unique<Impl>();
    Impl &impl = *out->_impl;
    impl.joints = b.joints;
    impl.isFloat.assign(b.joints.size(), 0);
    impl.values.assign(b.joints.size(), 0.0);
    size_t longestName = 0;
    const auto poses = reader.GetJointRestMatrices();
    for (size_t j = 0; j < b.joints.size(); ++j) {
        const BridgeJointDef &joint = b.joints[j];
        const std::string who = "joint " + std::to_string(j) + " ('" +
                                joint.hardwareJoint + "') of bridge '" +
                                b.label + "'";
        switch (joint.source) {
        case JointSource::PoseMatrix:
            impl.anyPose = true;
            if (joint.index >= poses.size() ||
                (joint.parent != kNone && joint.parent >= poses.size()))
                return fail(who + " names rig joint " +
                            std::to_string(joint.index) + " (parent " +
                            (joint.parent == kNone ? std::string("none")
                                                   : std::to_string(joint.parent)) +
                            ") but the rig has " + std::to_string(poses.size()) +
                            " joints; recompile the brain against this rig");
            if (!joint.rigJoint.empty() && poses[joint.index].path != joint.rigJoint)
                return fail(who + " was compiled as rig joint '" + joint.rigJoint +
                            "' but the rig's joint " + std::to_string(joint.index) +
                            " is '" + poses[joint.index].path +
                            "'; recompile the brain against this rig");
            break;
        case JointSource::OpOutput: {
            rigExec::RigExecRuntimeOpOutput value;
            if (!reader.GetOpOutput(joint.index, &value))
                return fail(who + " names published op output " +
                            std::to_string(joint.index) + " but the rig has " +
                            std::to_string(reader.GetOpOutputCount()));
            longestName = value.name.size() > longestName ? value.name.size()
                                                          : longestName;
            if (value.type == rigExecStd::FloatType().Index())
                impl.isFloat[j] = 1;
            else if (value.type != rigExecStd::DoubleType().Index())
                return fail(who + " reads op output '" + value.name +
                            "', which is not a std:Double or std:Float");
            break;
        }
        case JointSource::RigInput:
            break;
        }
    }
    impl.scratch.name.reserve(longestName);
    return out;
}

size_t
JointAngleReader::GetJointCount() const
{
    return _impl->joints.size();
}

bool
JointAngleReader::Read(const rigExec::RigExecRuntimeReader &reader,
                       RigInputFn rigInput, void *ctx, double *angles,
                       size_t count)
{
    const Impl &impl = *_impl;
    if (!angles || count != impl.joints.size() || !reader.IsValid())
        return false;
    std::vector<double> poses, rests;
    size_t jointCount = 0;
    if (impl.anyPose) {
        const auto posed = reader.GetJointPoseMatrices();
        const auto rest = reader.GetJointRestMatrices();
        jointCount = posed.size() < rest.size() ? posed.size() : rest.size();
        poses.resize(jointCount * 16);
        rests.resize(jointCount * 16);
        for (size_t j = 0; j < jointCount; ++j) {
            ToDoubles(posed[j].matrix, poses.data() + j * 16);
            ToDoubles(rest[j].matrix, rests.data() + j * 16);
        }
    }
    return ReadMatrices(reader, poses.data(), rests.data(), jointCount,
                        rigInput, ctx, angles, count);
}

bool
JointAngleReader::ReadMatrices(const rigExec::RigExecRuntimeReader &reader,
                               const double *poses, const double *rests,
                               size_t jointCount, RigInputFn rigInput,
                               void *ctx, double *angles, size_t count)
{
    Impl &impl = *_impl;
    if (!angles || count != impl.joints.size() || !reader.IsValid())
        return false;
    // Into the reader's own scratch first: a failure leaves the caller's
    // array alone.
    double *values = impl.values.data();
    for (size_t j = 0; j < count; ++j) {
        const BridgeJointDef &joint = impl.joints[j];
        switch (joint.source) {
        case JointSource::PoseMatrix: {
            if (!poses || !rests || joint.index >= jointCount)
                return false;
            const bool hasParent = joint.parent != kNone;
            if (hasParent && joint.parent >= jointCount)
                return false;
            values[j] = HingeAngle(
                poses + size_t(joint.index) * 16,
                hasParent ? poses + size_t(joint.parent) * 16 : nullptr,
                rests + size_t(joint.index) * 16,
                hasParent ? rests + size_t(joint.parent) * 16 : nullptr,
                joint.axis);
            break;
        }
        case JointSource::OpOutput: {
            if (!reader.GetOpOutput(joint.index, &impl.scratch) ||
                !impl.scratch.value)
                return false;
            values[j] = impl.isFloat[j]
                            ? double(*static_cast<const float *>(impl.scratch.value))
                            : *static_cast<const double *>(impl.scratch.value);
            break;
        }
        case JointSource::RigInput:
            if (!rigInput || !rigInput(ctx, joint.index, &values[j]))
                return false;
            break;
        }
        if (!std::isfinite(values[j]))
            return false;
    }
    for (size_t j = 0; j < count; ++j)
        angles[j] = values[j];
    return true;
}

} // namespace brain
