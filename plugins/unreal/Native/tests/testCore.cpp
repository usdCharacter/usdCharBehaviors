// Tests of the plugin's engine-independent core
// (UsdBrain/Source/UsdBrainRuntime/Private/Core), which is compiled here
// with -fno-exceptions -fno-rtti, as Unreal compiles it.
#include "BrainCoreBasis.h"
#include "BrainCoreClock.h"
#include "BrainCoreInputs.h"
#include "BrainCoreLabels.h"
#include "BrainCoreMath.h"
#include "BrainCoreSensors.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace UsdBrainCore;

namespace {

int gFailures = 0;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++gFailures;                                                       \
        }                                                                      \
    } while (0)

const double kPi = 3.14159265358979323846;

bool
Near(double a, double b, double tolerance = 1e-9)
{
    return std::fabs(a - b) <= tolerance;
}

bool
NearVec(const double *a, const double *b, double tolerance = 1e-9)
{
    return Near(a[0], b[0], tolerance) && Near(a[1], b[1], tolerance) && Near(a[2], b[2], tolerance);
}

bool
NearMat(const Mat4 &a, const Mat4 &b, double tolerance = 1e-9)
{
    for (int i = 0; i < 16; ++i)
        if (!Near(a.M[i], b.M[i], tolerance))
            return false;
    return true;
}

/// Same rotation: q and -q are one rotation.
bool
SameRotation(const double *a, const double *b, double tolerance = 1e-9)
{
    const double dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    return Near(std::fabs(dot), 1.0, tolerance);
}

/// A row-vector rotation of `degrees` about unit `axis` (right-hand rule,
/// in the frame's own handedness), with translation t.
Mat4
Rotation(const double axis[3], double degrees, const double t[3] = nullptr)
{
    const double half = 0.5 * degrees * kPi / 180.0;
    const double q[4] = {axis[0] * std::sin(half), axis[1] * std::sin(half),
                         axis[2] * std::sin(half), std::cos(half)};
    Xform x = XformIdentity();
    std::memcpy(x.Rotation, q, sizeof(q));
    if (t)
        std::memcpy(x.Translation, t, sizeof(x.Translation));
    return MatrixFromXform(x);
}

void
TestClock()
{
    FFixedStepClock clock;
    clock.Configure(60.0, 4);
    // Frame rate equal to the tick rate: exactly one step per frame, even
    // though 1/60 is not exact in binary.
    for (int frame = 0; frame < 6000; ++frame)
        CHECK(clock.Advance(1.0 / 60.0) == 1);
    CHECK(clock.GetStepsRun() == 6000 && clock.GetStepsDropped() == 0);

    // 144 Hz: 60 steps in 144 frames.
    clock.Configure(60.0, 4);
    uint64_t steps = 0;
    for (int frame = 0; frame < 144; ++frame) {
        steps += clock.Advance(1.0 / 144.0);
        CHECK(clock.GetAlpha() >= 0.0 && clock.GetAlpha() < 1.0);
    }
    CHECK(steps == 60 || steps == 59);
    // 30 Hz: two steps per frame.
    clock.Configure(60.0, 4);
    for (int frame = 0; frame < 300; ++frame)
        CHECK(clock.Advance(1.0 / 30.0) == 2);
    // A half step leaves alpha 0.5.
    clock.Configure(60.0, 4);
    CHECK(clock.Advance(0.5 / 60.0) == 0);
    CHECK(Near(clock.GetAlpha(), 0.5, 1e-9));
    CHECK(clock.Advance(0.5 / 60.0) == 1);
    CHECK(clock.GetAlpha() < 1e-6);

    // A spike: one 1 s frame runs MaxStepsPerFrame steps and drops the rest
    // of the whole steps, keeping the fraction.
    clock.Configure(60.0, 4);
    CHECK(clock.Advance(1.0 + 0.25 / 60.0) == 4);
    CHECK(clock.GetStepsDropped() == 56);
    CHECK(Near(clock.GetAlpha(), 0.25, 1e-6));
    CHECK(clock.Advance(1.0 / 60.0) == 1);

    // Nonsense time counts as nothing.
    clock.Configure(60.0, 4);
    CHECK(clock.Advance(-1.0) == 0);
    CHECK(clock.Advance(std::nan("")) == 0);
    CHECK(clock.Advance(INFINITY) == 0);
    CHECK(clock.GetAlpha() == 0.0);
    // A bad rate falls back to 60 Hz; MaxStepsPerFrame 0 means 1.
    clock.Configure(0.0, 0);
    CHECK(Near(clock.GetStepSeconds(), 1.0 / 60.0) && clock.GetMaxStepsPerFrame() == 1);
    CHECK(clock.Advance(0.1) == 1);

    // Steps run depend only on the total time, not on how it was chopped
    // (while no clamp drops any).
    const double chops[][4] = {{0.001, 0.002, 0.003, 0.004}, {0.016, 0.017, 0.018, 0.019},
                               {0.04, 0.001, 0.05, 0.002}};
    uint64_t totals[3];
    for (int run = 0; run < 3; ++run) {
        clock.Configure(50.0, 1000);
        double elapsed = 0.0;
        int i = 0;
        while (elapsed < 10.0) {
            const double dt = chops[run][i++ % 4];
            elapsed += dt;
            clock.Advance(dt);
        }
        totals[run] = clock.GetStepsRun();
        CHECK(totals[run] >= 499 && totals[run] <= 503);
    }
    std::printf("clock: ok (%llu %llu %llu steps for ~10 s)\n", (unsigned long long)totals[0],
                (unsigned long long)totals[1], (unsigned long long)totals[2]);
}

void
TestLabels()
{
    const char *labels[] = {"Move", "Jump", nullptr, "Move", "Look", ""};
    FLabelIndex index;
    index.Build(labels, 6);
    CHECK(index.Num() == 6);
    CHECK(index.Find("Move") == 0); // the first of two
    CHECK(index.Find("Jump") == 1);
    CHECK(index.Find("Look") == 4);
    CHECK(index.Find("") == 5);
    CHECK(index.Find("move") == FLabelIndex::None);
    CHECK(index.Find(nullptr) == FLabelIndex::None);
    // Many labels: every one found at its index.
    std::vector<std::vector<char>> storage;
    std::vector<const char *> many;
    for (int i = 0; i < 2000; ++i) {
        char text[32];
        std::snprintf(text, sizeof(text), "channel_%d", i);
        storage.emplace_back(text, text + std::strlen(text) + 1);
    }
    for (const auto &s : storage)
        many.push_back(s.data());
    index.Build(many.data(), uint32_t(many.size()));
    for (uint32_t i = 0; i < many.size(); ++i)
        CHECK(index.Find(many[i]) == i);
    index.Clear();
    CHECK(index.Find("channel_1") == FLabelIndex::None);
    std::printf("labels: ok\n");
}

brain_value
FloatValue(float x)
{
    brain_value v;
    std::memset(&v, 0, sizeof(v));
    v.type = BRAIN_FLOAT;
    v.f[0] = x;
    return v;
}

void
TestInputs()
{
    struct Push {
        uint32_t channel, source;
        float value;
    };
    std::vector<Push> pushes;
    const auto record = [](void *ctx, uint32_t channel, uint32_t source,
                           const brain_value &value) -> int {
        static_cast<std::vector<Push> *>(ctx)->push_back({channel, source, value.f[0]});
        return channel != 99;
    };
    FInputLatch latch;
    latch.SetHeld(3, 1, FloatValue(1));
    latch.SetHeld(1, 0, FloatValue(2));
    latch.SetHeld(3, 0, FloatValue(3));
    latch.SetHeld(3, 1, FloatValue(4)); // replaces
    latch.QueueOnce(7, 0, FloatValue(5));
    latch.QueueOnce(99, 0, FloatValue(6));
    CHECK(latch.NumHeld() == 3 && latch.NumQueued() == 2);
    CHECK(latch.Drain(record, &pushes) == 4);
    CHECK(pushes.size() == 5);
    // Held in (channel, source) order, then the queue in order.
    CHECK(pushes[0].channel == 1 && pushes[0].value == 2);
    CHECK(pushes[1].channel == 3 && pushes[1].source == 0 && pushes[1].value == 3);
    CHECK(pushes[2].channel == 3 && pushes[2].source == 1 && pushes[2].value == 4);
    CHECK(pushes[3].channel == 7 && pushes[4].channel == 99);
    // The queue drains once; held values every time.
    pushes.clear();
    CHECK(latch.Drain(record, &pushes) == 3 && pushes.size() == 3);
    CHECK(latch.ClearHeld(3, 0) && !latch.ClearHeld(3, 0));
    brain_value held;
    CHECK(latch.GetHeld(3, 1, &held) && held.f[0] == 4);
    CHECK(!latch.GetHeld(3, 0, &held));
    latch.ClearAllHeld();
    pushes.clear();
    CHECK(latch.Drain(record, &pushes) == 0 && pushes.empty());
    std::printf("inputs: ok\n");
}

void
TestSensors()
{
    FSensorObservation none;
    FSensorObservation found;
    found.bFound = true;
    found.Count = 3;
    found.DistanceMeters = 4.5;
    found.Offset[0] = 1;
    found.Offset[1] = 2;
    found.Offset[2] = 3;
    found.Confidence = 0.5f;
    brain_value result;
    float confidence = 1;
    const auto reset = [&]() {
        std::memset(&result, 0, sizeof(result));
        confidence = 1;
    };
    reset();
    CHECK(ShapeSensorAnswer(BRAIN_BOOL, none, false, &result, &confidence) == 1 && result.i == 0);
    reset();
    CHECK(ShapeSensorAnswer(BRAIN_BOOL, found, false, &result, &confidence) == 1 && result.i == 1 &&
          confidence == 0.5f);
    reset();
    CHECK(ShapeSensorAnswer(BRAIN_INT, found, false, &result, &confidence) == 1 && result.i == 3);
    reset();
    CHECK(ShapeSensorAnswer(BRAIN_FLOAT, none, false, &result, &confidence) == 0);
    reset();
    CHECK(ShapeSensorAnswer(BRAIN_FLOAT, found, false, &result, &confidence) == 1 &&
          result.f[0] == 4.5f);
    reset();
    CHECK(ShapeSensorAnswer(BRAIN_FLOAT2, found, false, &result, &confidence) == 1 &&
          result.f[0] == 1 && result.f[1] == 3);
    reset();
    CHECK(ShapeSensorAnswer(BRAIN_FLOAT2, found, true, &result, &confidence) == 1 &&
          result.f[0] == 1 && result.f[1] == 2);
    reset();
    CHECK(ShapeSensorAnswer(BRAIN_FLOAT3, found, false, &result, &confidence) == 1 &&
          result.f[2] == 3);
    reset();
    CHECK(ShapeSensorAnswer(BRAIN_QUATF, found, false, &result, &confidence) == 0);
    FSensorObservation bad = found;
    bad.DistanceMeters = std::nan("");
    reset();
    CHECK(ShapeSensorAnswer(BRAIN_FLOAT, bad, false, &result, &confidence) == 0);

    const double origin[3] = {0, 0, 0}, forward[3] = {2, 0, 0};
    const double ahead[3] = {100, 10, 0}, behind[3] = {-100, 0, 0}, far[3] = {1000, 0, 0};
    const double side[3] = {50, 60, 0};
    CHECK(WithinSensorCone(origin, forward, ahead, 500, 90));
    CHECK(!WithinSensorCone(origin, forward, behind, 500, 90));
    CHECK(WithinSensorCone(origin, forward, behind, 500, 360));
    CHECK(!WithinSensorCone(origin, forward, far, 500, 90));
    CHECK(!WithinSensorCone(origin, forward, side, 500, 90)); // 50 degrees off
    CHECK(WithinSensorCone(origin, forward, side, 500, 110));
    std::printf("sensors: ok\n");
}

void
TestMath()
{
    // Quaternion and matrix agree on what a rotation does to a vector.
    const double axes[4][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.48, 0.6, 0.64}};
    for (const auto &axis : axes)
        for (double degrees : {0.0, 30.0, 90.0, 179.0, 180.0, -135.0, 270.0}) {
            const Mat4 m = Rotation(axis, degrees);
            const Xform x = XformFromMatrix(m);
            const double v[3] = {0.3, -1.2, 2.5};
            double byMatrix[3], byQuat[3];
            Mat4TransformVector(m, v, byMatrix);
            QuatRotateVector(x.Rotation, v, byQuat);
            CHECK(NearVec(byMatrix, byQuat, 1e-12));
            CHECK(NearMat(MatrixFromXform(x), m, 1e-12));
        }
    // Right-hand rule in row-vector form: +90 about Z takes X to Y.
    {
        const double z[3] = {0, 0, 1}, x[3] = {1, 0, 0};
        double out[3];
        Mat4TransformVector(Rotation(z, 90), x, out);
        const double y[3] = {0, 1, 0};
        CHECK(NearVec(out, y, 1e-12));
    }
    // Scale, including a mirror, survives decomposition.
    {
        Xform x = XformIdentity();
        x.Scale[0] = -2;
        x.Scale[1] = 3;
        x.Scale[2] = 0.5;
        const double axis[3] = {0, 1, 0};
        const Xform r = XformFromMatrix(Rotation(axis, 40));
        std::memcpy(x.Rotation, r.Rotation, sizeof(x.Rotation));
        x.Translation[0] = 4;
        const Mat4 m = MatrixFromXform(x);
        CHECK(NearMat(MatrixFromXform(XformFromMatrix(m)), m, 1e-12));
    }
    // Inverse.
    {
        const double axis[3] = {0.48, 0.6, 0.64}, t[3] = {1, 2, 3};
        const Mat4 m = Rotation(axis, 33, t);
        bool ok = false;
        CHECK(NearMat(Mat4Multiply(m, Mat4Inverse(m, &ok)), Mat4Identity(), 1e-12) && ok);
        Mat4 singular = Mat4Identity();
        singular.M[0] = 0;
        Mat4Inverse(singular, &ok);
        CHECK(!ok);
    }
    // Interpolation: halfway between identity and 90 degrees about Z is 45.
    {
        const double z[3] = {0, 0, 1}, t[3] = {10, 0, 0};
        const Xform a = XformIdentity();
        const Xform b = XformFromMatrix(Rotation(z, 90, t));
        Xform mid;
        InterpolateXforms(&a, &b, 0.5, &mid, 1);
        const Xform expect = XformFromMatrix(Rotation(z, 45));
        CHECK(SameRotation(mid.Rotation, expect.Rotation, 1e-12));
        CHECK(Near(mid.Translation[0], 5));
        Xform end;
        InterpolateXforms(&a, &b, 1.0, &end, 1);
        CHECK(SameRotation(end.Rotation, b.Rotation, 1e-12));
        // The shortest arc, also when the stored signs differ.
        Xform negated = b;
        for (double &c : negated.Rotation)
            c = -c;
        InterpolateXforms(&a, &negated, 0.5, &mid, 1);
        CHECK(SameRotation(mid.Rotation, expect.Rotation, 1e-12));
    }
    std::printf("math: ok\n");
}

/// The defining property of the conversion: transforming a point in the
/// source and converting the result equals converting both first.
bool
Commutes(const FBasis &basis, const Mat4 &m)
{
    const Mat4 converted = basis.MatrixToUnreal(m);
    const double points[3][3] = {{0, 0, 0}, {1, 2, 3}, {-0.5, 4, 0.25}};
    for (const auto &p : points) {
        double moved[3], movedThenConverted[3], converted0[3], convertedThenMoved[3];
        Mat4TransformPoint(m, p, moved);
        basis.PointToUnreal(moved, movedThenConverted);
        basis.PointToUnreal(p, converted0);
        Mat4TransformPoint(converted, converted0, convertedThenMoved);
        if (!NearVec(movedThenConverted, convertedThenMoved, 1e-9))
            return false;
    }
    return true;
}

void
TestBasis()
{
    FConvention yUpMeters;
    yUpMeters.UpAxis = EUpAxis::Y;
    yUpMeters.MetersPerUnit = 1.0;
    FConvention zUpCm;
    zUpCm.UpAxis = EUpAxis::Z;
    zUpCm.MetersPerUnit = 0.01;
    const FBasis yUp(yUpMeters), zUp(zUpCm);
    CHECK(Near(yUp.GetScale(), 100.0) && Near(zUp.GetScale(), 1.0));

    // Axes. Y-up: up (0,1,0) becomes Unreal up (0,0,1); USD +Z (towards
    // the viewer) becomes Unreal +Y; X stays X. Z-up: Y flips.
    {
        double out[3];
        const double up[3] = {0, 1, 0}, z[3] = {0, 0, 1}, x[3] = {1, 0, 0};
        const double ueUp[3] = {0, 0, 1}, ueY[3] = {0, 1, 0}, ueX[3] = {1, 0, 0};
        yUp.DirectionToUnreal(up, out);
        CHECK(NearVec(out, ueUp));
        yUp.DirectionToUnreal(z, out);
        CHECK(NearVec(out, ueY));
        yUp.DirectionToUnreal(x, out);
        CHECK(NearVec(out, ueX));
        zUp.DirectionToUnreal(z, out);
        CHECK(NearVec(out, ueUp));
        zUp.DirectionToUnreal(up, out);
        const double minusY[3] = {0, -1, 0};
        CHECK(NearVec(out, minusY));
        // Handedness: the source's X cross Y (its Z) must map to the
        // NEGATIVE of the cross product of the mapped X and Y, since
        // Unreal's cross product is evaluated in a left-handed frame.
        double mx[3], my[3], mz[3];
        const double sy[3] = {0, 1, 0};
        for (const FBasis *b : {&yUp, &zUp}) {
            b->DirectionToUnreal(x, mx);
            b->DirectionToUnreal(sy, my);
            b->DirectionToUnreal(z, mz);
            const double cross[3] = {mx[1] * my[2] - mx[2] * my[1], mx[2] * my[0] - mx[0] * my[2],
                                     mx[0] * my[1] - mx[1] * my[0]};
            const double negated[3] = {-cross[0], -cross[1], -cross[2]};
            CHECK(NearVec(mz, negated));
        }
    }
    // Units.
    {
        const double p[3] = {1, 2, 3};
        double out[3], back[3];
        yUp.PointToUnreal(p, out);
        const double expect[3] = {100, 300, 200};
        CHECK(NearVec(out, expect));
        yUp.PointFromUnreal(out, back);
        CHECK(NearVec(back, p));
        zUp.PointToUnreal(p, out);
        const double expectZ[3] = {1, -2, 3};
        CHECK(NearVec(out, expectZ));
        FConvention decimetres;
        decimetres.MetersPerUnit = 0.1;
        const FBasis dm(decimetres);
        dm.PointToUnreal(p, out);
        const double expectDm[3] = {10, 30, 20};
        CHECK(NearVec(out, expectDm));
    }
    // Rotations about each source axis, with translation: the conversion
    // commutes with the transform, the converted matrix is a proper
    // rotation, and it rotates about the mapped axis by the negated angle
    // (a reflection reverses orientation).
    const double sourceAxes[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (const FBasis *basis : {&yUp, &zUp})
        for (const auto &axis : sourceAxes)
            for (double degrees : {15.0, 90.0, -120.0, 180.0}) {
                const double t[3] = {0.5, -1.0, 2.0};
                const Mat4 m = Rotation(axis, degrees, t);
                CHECK(Commutes(*basis, m));
                const Mat4 converted = basis->MatrixToUnreal(m);
                CHECK(Near(Mat4Determinant3x3(converted), 1.0, 1e-12));
                double mapped[3];
                basis->DirectionToUnreal(axis, mapped);
                const Mat4 expect = Rotation(mapped, -degrees);
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 3; ++c)
                        CHECK(Near(converted.M[r * 4 + c], expect.M[r * 4 + c], 1e-12));
                // The quaternion path agrees.
                const Xform x = XformFromMatrix(m);
                double q[4];
                basis->QuatToUnreal(x.Rotation, q);
                const Xform cx = basis->XformToUnreal(m);
                CHECK(SameRotation(q, cx.Rotation, 1e-12));
                // Round trip.
                CHECK(NearMat(basis->MatrixFromUnreal(converted), m, 1e-12));
            }
    // A parent chain: world = local * parentWorld in the source; converting
    // each world matrix and recomposing gives the converted locals, which
    // compose the same way in Unreal.
    {
        const double ax[3] = {0, 1, 0}, bx[3] = {1, 0, 0}, cx[3] = {0.48, 0.6, 0.64};
        const double ta[3] = {0, 1, 0}, tb[3] = {0, 0.5, 0.1}, tc[3] = {0.2, 0.3, 0};
        const Mat4 la = Rotation(ax, 30, ta), lb = Rotation(bx, -45, tb), lc = Rotation(cx, 70, tc);
        const Mat4 wa = la, wb = Mat4Multiply(lb, wa), wc = Mat4Multiply(lc, wb);
        for (const FBasis *basis : {&yUp, &zUp}) {
            const Mat4 ua = basis->MatrixToUnreal(wa), ub = basis->MatrixToUnreal(wb),
                       uc = basis->MatrixToUnreal(wc);
            const Mat4 localB = Mat4Multiply(ub, Mat4Inverse(ua));
            const Mat4 localC = Mat4Multiply(uc, Mat4Inverse(ub));
            CHECK(NearMat(Mat4Multiply(localC, Mat4Multiply(localB, ua)), uc, 1e-9));
            // A local converted by itself equals the local of the
            // converted worlds when there is no scale change.
            if (basis->GetScale() == 1.0)
                CHECK(NearMat(localB, basis->MatrixToUnreal(lb), 1e-9));
            CHECK(Commutes(*basis, wc));
        }
    }
    std::printf("basis: ok\n");
}

void
TestComposeLocalPose()
{
    // Skeleton: 0 root, 1 spine (child of 0), 2 arm (child of 1),
    // 3 hand (child of 2). The rig drives 0, 2 and 3; 1 is undriven.
    const int32_t parents[4] = {-1, 0, 1, 2};
    const double up[3] = {0, 0, 1}, side[3] = {1, 0, 0};
    const double t0[3] = {0, 0, 100}, t1[3] = {0, 0, 20}, t2[3] = {10, 0, 0}, t3[3] = {0, 15, 0};
    Xform refLocal[4] = {XformFromMatrix(Rotation(up, 10, t0)), XformFromMatrix(Rotation(side, 5, t1)),
                         XformFromMatrix(Rotation(up, 0, t2)), XformFromMatrix(Rotation(up, 0, t3))};
    // Rig component-space poses for 0, 2, 3 (rig joint indices 2, 0, 1).
    const Mat4 cs0 = Rotation(up, 30, t0);
    const Mat4 cs1 = Mat4Multiply(MatrixFromXform(refLocal[1]), cs0); // undriven follows
    const double t2w[3] = {15, 5, 120}, t3w[3] = {15, 25, 125};
    const Mat4 cs2 = Rotation(side, 40, t2w);
    const Mat4 cs3 = Rotation(up, -20, t3w);
    const Xform rig[3] = {XformFromMatrix(cs2), XformFromMatrix(cs3), XformFromMatrix(cs0)};
    const int32_t jointOfBone[4] = {2, -1, 0, 1};
    Mat4 scratch[4];
    Xform out[4];
    ComposeLocalPose(4, parents, refLocal, jointOfBone, rig, scratch, out);
    // Recompose the component space from the locals: it must give back
    // the rig's poses for the driven bones.
    Mat4 world[4];
    for (int b = 0; b < 4; ++b) {
        const Mat4 local = MatrixFromXform(out[b]);
        world[b] = parents[b] < 0 ? local : Mat4Multiply(local, world[parents[b]]);
    }
    CHECK(NearMat(world[0], cs0, 1e-9));
    CHECK(NearMat(world[1], cs1, 1e-9));
    CHECK(NearMat(world[2], cs2, 1e-9));
    CHECK(NearMat(world[3], cs3, 1e-9));
    // The undriven bone keeps its reference local.
    CHECK(NearMat(MatrixFromXform(out[1]), MatrixFromXform(refLocal[1]), 1e-12));
    std::printf("compose: ok\n");
}

} // namespace

int
main()
{
    TestClock();
    TestLabels();
    TestInputs();
    TestSensors();
    TestMath();
    TestBasis();
    TestComposeLocalPose();
    if (gFailures) {
        std::printf("testCore: %d failures\n", gFailures);
        return 1;
    }
    std::printf("testCore: all passed\n");
    return 0;
}
