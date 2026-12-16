// The robot path's read side. HingeAngle against rotations built here by
// Rodrigues' formula (not by the code under test): every axis, angles
// over the whole circle, parents and rest poses in general position,
// scale, and what it ignores. Then JointAngleReader on a real rig: the
// rolling ball's joints, whose roll the rig derives from the Move
// control's travel.
#include "brainRig/jointAngles.h"

#include "brainRig/rigBinding.h"
#include "rigExecBuiltins/builtins.h"
#include "brainBinary/binary.h"
#include "brainBinary/hostKinds.h"
#include "rigExecRuntime/runtime.h"

#include "rigSupport.h"
#include "rigTestSupport.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace brain;
using brainRigTest::Contains;
using brainRigTest::Near;

namespace {

const double kPi = 3.14159265358979323846;

struct M4 {
    double m[16];
};

M4
Identity()
{
    M4 r;
    for (int k = 0; k < 16; ++k)
        r.m[k] = k % 5 == 0 ? 1.0 : 0.0;
    return r;
}

/// Row-vector matrices: a * b applies a first.
M4
Mul(const M4 &a, const M4 &b)
{
    M4 r;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            double s = 0;
            for (int k = 0; k < 4; ++k)
                s += a.m[4 * i + k] * b.m[4 * k + j];
            r.m[4 * i + j] = s;
        }
    return r;
}

/// Rotation by \p angle about \p axis (right-handed), as a row-vector
/// matrix: Rodrigues' formula for column vectors, transposed. A point p
/// turns to p * M.
M4
Rotate(double ax, double ay, double az, double angle)
{
    const double n = std::sqrt(ax * ax + ay * ay + az * az);
    const double x = ax / n, y = ay / n, z = az / n;
    const double c = std::cos(angle), s = std::sin(angle), t = 1 - c;
    // Column-vector form R, then stored transposed.
    const double R[3][3] = {
        {t * x * x + c, t * x * y - s * z, t * x * z + s * y},
        {t * x * y + s * z, t * y * y + c, t * y * z - s * x},
        {t * x * z - s * y, t * y * z + s * x, t * z * z + c}};
    M4 r = Identity();
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            r.m[4 * i + j] = R[j][i];
    return r;
}

M4
Translate(double x, double y, double z)
{
    M4 r = Identity();
    r.m[12] = x;
    r.m[13] = y;
    r.m[14] = z;
    return r;
}

M4
Scale(double x, double y, double z)
{
    M4 r = Identity();
    r.m[0] = x;
    r.m[5] = y;
    r.m[10] = z;
    return r;
}

/// The smallest turn between two angles.
double
AngleDiff(double a, double b)
{
    double d = std::fmod(a - b, 2 * kPi);
    if (d > kPi)
        d -= 2 * kPi;
    if (d < -kPi)
        d += 2 * kPi;
    return std::fabs(d);
}

void
TestHingeAngle()
{
    // The right-hand rule, on a case small enough to check by eye: a
    // quarter turn about z takes the joint's x axis to y, so the first row
    // of the matrix (where x goes) is (0, 1, 0).
    const M4 quarter = Rotate(0, 0, 1, kPi / 2);
    CHECK(Near(quarter.m[0], 0, 1e-15) && Near(quarter.m[1], 1, 1e-15));
    const float zAxis[3] = {0, 0, 1};
    const M4 identity = Identity();
    CHECK(Near(HingeAngle(quarter.m, nullptr, identity.m, nullptr, zAxis),
               kPi / 2, 1e-12));
    CHECK(HingeAngle(identity.m, nullptr, identity.m, nullptr, zAxis) == 0);

    const float axes[][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, -1, 0},
                             {1, 2, -3}, {0.3f, -0.4f, 0.5f}, {0, 0, 250}};
    // A parent and rest poses in general position, with translation.
    const M4 parentRest = Mul(Rotate(1, 1, 0, 0.7), Translate(3, -2, 5));
    const M4 jointRestLocal = Mul(Rotate(0, 1, 1, -1.1), Translate(0, 0.4, 0));
    const M4 jointRest = Mul(jointRestLocal, parentRest);
    // The parent has moved and turned since rest.
    const M4 parent = Mul(Mul(Rotate(1, 0, 2, 2.3), parentRest), Translate(-7, 1, 0.5));
    size_t cases = 0;
    for (const auto &axis : axes) {
        for (int step = -179; step <= 180; step += 7) {
            const double angle = step * kPi / 180;
            // The joint turned by `angle` about the axis, in its own rest
            // frame: local = Q * restLocal, pose = local * parent.
            const M4 q = Rotate(axis[0], axis[1], axis[2], angle);
            const M4 joint = Mul(Mul(q, jointRestLocal), parent);
            const double got =
                HingeAngle(joint.m, parent.m, jointRest.m, parentRest.m, axis);

            if (AngleDiff(got, angle) > 1e-9) {
                ++brainRigTest::failures;
                std::printf("FAIL axis (%g, %g, %g) angle %d: got %.12g\n",
                            double(axis[0]), double(axis[1]), double(axis[2]), step,
                            got * 180 / kPi);
            }
            ++cases;
            // The opposite axis reads the opposite angle.
            const float flipped[3] = {-axis[0], -axis[1], -axis[2]};
            CHECK(AngleDiff(HingeAngle(joint.m, parent.m, jointRest.m,
                                       parentRest.m, flipped),
                            -angle) < 1e-9);
            // Without a parent the same joint, in asset space.
            const M4 alone = Mul(q, jointRest);
            CHECK(AngleDiff(HingeAngle(alone.m, nullptr, jointRest.m, nullptr, axis),
                            angle) < 1e-9);
            // Scale along the joint's own axes, and uniform scale on its
            // parent, do not change the angle.
            const M4 scaledJoint = Mul(Scale(2, 0.5, 3), joint);
            const M4 scaledParent = Mul(Scale(3, 3, 3), parent);
            const M4 underScaled = Mul(Mul(q, jointRestLocal), scaledParent);
            CHECK(AngleDiff(HingeAngle(scaledJoint.m, parent.m, jointRest.m,
                                       parentRest.m, axis),
                            angle) < 1e-9);
            CHECK(AngleDiff(HingeAngle(underScaled.m, scaledParent.m, jointRest.m,
                                       parentRest.m, axis),
                            angle) < 1e-9);
            // Translation of the joint is not looked at.
            const M4 moved = Mul(joint, Translate(9, 9, 9));
            CHECK(AngleDiff(HingeAngle(moved.m, parent.m, jointRest.m,
                                       parentRest.m, axis),
                            angle) < 1e-9);
        }
    }
    CHECK(cases == 7 * 52);
    // Exactly half a turn reads as +pi or -pi, the same rotation.
    {
        const M4 half = Rotate(1, 0, 0, kPi);
        const float x[3] = {1, 0, 0};
        const double got = HingeAngle(half.m, nullptr, identity.m, nullptr, x);
        CHECK(Near(std::fabs(got), kPi, 1e-9));
    }
    // A hinge that also swings: the twist about the axis is what is read.
    // Twist by 0.6 about z, then swing by 0.3 about x.
    {
        const M4 twist = Rotate(0, 0, 1, 0.6);
        const M4 swing = Rotate(1, 0, 0, 0.3);
        const M4 both = Mul(twist, swing);
        CHECK(Near(HingeAngle(both.m, nullptr, identity.m, nullptr, zAxis), 0.6, 1e-9));
        // A turn about x alone has no twist about z.
        CHECK(Near(HingeAngle(swing.m, nullptr, identity.m, nullptr, zAxis), 0, 1e-12));
    }
    // Degenerate inputs give NaN, never 0 (a target a robot would be
    // driven to): Read refuses them.
    {
        const float none[3] = {0, 0, 0};
        CHECK(std::isnan(HingeAngle(quarter.m, nullptr, identity.m, nullptr, none)));
        M4 flat = quarter;
        flat.m[0] = flat.m[1] = flat.m[2] = 0;
        CHECK(std::isnan(HingeAngle(flat.m, nullptr, identity.m, nullptr, zAxis)));
        CHECK(std::isnan(HingeAngle(quarter.m, nullptr, flat.m, nullptr, zAxis)));
        M4 nan = quarter;
        nan.m[5] = std::nan("");
        CHECK(std::isnan(HingeAngle(nan.m, nullptr, identity.m, nullptr, zAxis)));
    }
}

struct Lookup {
    double values[4];
    bool has[4];
    static bool
    Get(void *ctx, uint32_t rigInput, double *value)
    {
        const Lookup *self = static_cast<const Lookup *>(ctx);
        if (rigInput >= 4 || !self->has[rigInput])
            return false;
        *value = self->values[rigInput];
        return true;
    }
};

/// Sets a double host input by name and commits.
bool
SetInput(rigExec::RigExecRuntimeReader &reader, const char *name, double value)
{
    size_t index = 0;
    if (!reader.FindHostInput(name, &index))
        return false;
    RigHost host(&reader);
    const bool ok = host.SetRigInput(uint32_t(index), kHostKindDouble, &value);
    host.CommitRigInputs();
    return ok;
}

void
TestReader(const std::string &path)
{
    std::vector<uint8_t> bytes;
    CHECK(brainRigTest::LoadFile(path, &bytes));
    std::string error;
    CHECK(rigExec::RigExecEnsureBuiltinRegistry(&error));
    // Publish the roll the rig computes (a DoubleMath node, degrees) and a
    // matrix output, for the OpOutput source and its refusals.
    const e2e::Publish publish[] = {{"DoubleMath", 0, "out", "roll"},
                                    {"ComposeSlot", 0, "posedMatrix", "posed"}};
    CHECK(e2e::PublishOpOutputs(&bytes, publish, 2, &error));
    auto reader = rigExec::RigExecRuntimeReader::Open(
        bytes.data(), bytes.size(), rigExec::RigExecBuiltinRegistrations(), &error);
    CHECK(reader);
    if (!reader) {
        std::printf("%s\n", error.c_str());
        return;
    }
    CHECK(reader->Execute(&error));
    const auto pose = reader->GetJointPoseMatrices();
    if (std::getenv("BRAIN_RIG_TEST_DUMP"))
        for (size_t j = 0; j < pose.size(); ++j)
            std::printf("joint %zu %s\n", j, pose[j].path.c_str());
    // The fixture's joints, in path order: Root, Squash, Roll, Spin.
    CHECK(pose.size() == 4);
    if (pose.size() != 4)
        return;
    const char kRollPath[] = "/BallAsset/Rig/Joints/Root/Squash/Roll";
    CHECK(pose[2].path == kRollPath);

    // A bridge of four joints, one per kind of source: the Roll joint as
    // a hinge about z under Squash, the same in asset space, the roll op
    // output, and a value the brain wrote.
    Program program;
    SafetyDef safety;
    safety.label = "safety";
    program.safeties.push_back(safety);
    HardwareBridgeDef bridge;
    bridge.safety = 0;
    bridge.label = "bridge";
    BridgeJointDef joint;
    joint.source = JointSource::PoseMatrix;
    joint.index = 2;
    joint.parent = 1;
    joint.axis[0] = 0;
    joint.axis[2] = 1;
    joint.rigJoint = kRollPath;
    joint.hardwareJoint = "roll";
    bridge.joints.push_back(joint);
    joint.parent = kNone;
    joint.rigJoint.clear(); // not checked when empty
    joint.hardwareJoint = "rollInAsset";
    bridge.joints.push_back(joint);
    joint = BridgeJointDef();
    joint.source = JointSource::OpOutput;
    joint.index = 0;
    joint.hardwareJoint = "rollOutput";
    bridge.joints.push_back(joint);
    joint.source = JointSource::RigInput;
    joint.index = 3;
    joint.hardwareJoint = "written";
    bridge.joints.push_back(joint);
    program.bridges.push_back(bridge);
    CHECK(ValidateProgram(program, &error));

    auto angles = JointAngleReader::Create(program, 0, *reader, &error);
    CHECK(angles && angles->GetJointCount() == 4);
    if (!angles) {
        std::printf("%s\n", error.c_str());
        return;
    }
    Lookup lookup = {{0, 0, 0, 0.25}, {false, false, false, true}};
    double got[4] = {9, 9, 9, 9};
    // At rest every angle is 0.
    CHECK(angles->Read(*reader, Lookup::Get, &lookup, got, 4));
    CHECK(Near(got[0], 0, 1e-6) && Near(got[1], 0, 1e-6) && got[2] == 0 &&
          got[3] == 0.25);

    // The rig rolls the ball one radian per unit of travel (its radius is
    // 1): travel of +x turns the Roll joint by -x about z.
    for (double travel : {0.5, -1.25, 2.0, 3.0}) {
        CHECK(SetInput(*reader, "/BallAsset/Rig/Controls/Move.avars:tx", travel));
        CHECK(reader->Execute(&error));
        CHECK(angles->Read(*reader, Lookup::Get, &lookup, got, 4));
        // The rig's own number for it, in degrees, read directly.
        rigExec::RigExecRuntimeOpOutput raw;
        CHECK(reader->GetOpOutput(0, &raw) && raw.value);
        const double degrees = raw.value ? *static_cast<const double *>(raw.value) : 0;
        CHECK(Near(degrees, -travel * 180 / kPi, 1e-3));
        if (AngleDiff(got[0], -travel) > 1e-4 || AngleDiff(got[1], -travel) > 1e-4) {
            ++brainRigTest::failures;
            std::printf("FAIL travel %g: hinge %.9g and %.9g, expected %.9g\n", travel,
                        got[0], got[1], -travel);
        }
        CHECK(got[2] == degrees && got[3] == 0.25);
    }
    // Reading about another axis sees no twist: the joint is a hinge
    // about z.
    {
        Program other = program;
        other.bridges[0].joints[0].axis[0] = 1;
        other.bridges[0].joints[0].axis[2] = 0;
        auto about = JointAngleReader::Create(other, 0, *reader, &error);
        CHECK(about);
        double x[4];
        if (about) {
            CHECK(about->Read(*reader, Lookup::Get, &lookup, x, 4));
            CHECK(Near(x[0], 0, 1e-5));
        }
    }

    // Read's refusals leave the caller's array alone.
    double keep[4] = {1, 2, 3, 4};
    CHECK(!angles->Read(*reader, Lookup::Get, &lookup, keep, 3));
    CHECK(!angles->Read(*reader, nullptr, nullptr, keep, 4)); // RigInput joint
    lookup.has[3] = false;
    CHECK(!angles->Read(*reader, Lookup::Get, &lookup, keep, 4));
    CHECK(!angles->Read(*reader, Lookup::Get, &lookup, nullptr, 4));
    CHECK(keep[0] == 1 && keep[1] == 2 && keep[2] == 3 && keep[3] == 4);
    // A joint the rig scaled to nothing (or posed as NaN) has no angle:
    // ReadMatrices refuses it rather than giving the target 0.
    {
        lookup.has[3] = true;
        const uint32_t index = program.bridges[0].joints[0].index;
        const size_t jointCount = size_t(index) + 1 > 4 ? size_t(index) + 1 : 4;
        std::vector<double> poses(16 * jointCount, 0.0), rests(16 * jointCount, 0.0);
        for (size_t j = 0; j < jointCount; ++j)
            for (int d = 0; d < 4; ++d)
                poses[16 * j + 5 * d] = rests[16 * j + 5 * d] = 1;
        CHECK(angles->ReadMatrices(*reader, poses.data(), rests.data(), jointCount,
                                   Lookup::Get, &lookup, keep, 4));
        for (int d = 0; d < 3; ++d)
            poses[16 * index + 5 * d] = 0;
        double untouched[4] = {1, 2, 3, 4};
        CHECK(!angles->ReadMatrices(*reader, poses.data(), rests.data(), jointCount,
                                    Lookup::Get, &lookup, untouched, 4));
        CHECK(untouched[0] == 1 && untouched[3] == 4);
    }

    // Create's refusals.
    CHECK(!JointAngleReader::Create(program, 1, *reader, &error));
    CHECK(Contains(error, "no bridge 1"));
    {
        Program bad = program;
        bad.bridges[0].joints[0].index = 4;
        CHECK(!JointAngleReader::Create(bad, 0, *reader, &error));
        CHECK(Contains(error, "the rig has 4 joints") && Contains(error, "recompile"));
        bad = program;
        bad.bridges[0].joints[0].parent = 9;
        CHECK(!JointAngleReader::Create(bad, 0, *reader, &error));
        CHECK(Contains(error, "parent 9"));
        // The joint at the index is not the one the brain was compiled for.
        bad = program;
        bad.bridges[0].joints[0].index = 3;
        CHECK(!JointAngleReader::Create(bad, 0, *reader, &error));
        CHECK(Contains(error, "was compiled as rig joint") &&
              Contains(error, "Roll/Spin") && Contains(error, "recompile"));
        bad = program;
        bad.bridges[0].joints[2].index = 2;
        CHECK(!JointAngleReader::Create(bad, 0, *reader, &error));
        CHECK(Contains(error, "published op output 2") &&
              Contains(error, "the rig has 2"));
        bad = program;
        bad.bridges[0].joints[2].index = 1; // a matrix, not an angle
        CHECK(!JointAngleReader::Create(bad, 0, *reader, &error));
        CHECK(Contains(error, "'posed'") &&
              Contains(error, "not a std:Double or std:Float"));
    }
}

} // namespace

int
main(int argc, char **argv)
{
    TestHingeAngle();
    if (argc == 2)
        TestReader(argv[1]);
    return brainRigTest::Finish("brainRigJointAngles");
}
