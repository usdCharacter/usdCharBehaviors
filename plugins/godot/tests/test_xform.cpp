// The matrix convention: rigExec's row-major, row-vector matrices to the
// engine's column-vector transforms, the Z-up change of basis, units, and
// the pose interpolation.
#include "test_support.h"

#include "core/xform.h"

#include <cmath>

using namespace usdbrain;

namespace {

const double kPi = 3.14159265358979323846;

bool
NearVec(const float a[3], float x, float y, float z, double tol = 1e-5)
{
    return test::Near(a[0], x, tol) && test::Near(a[1], y, tol) && test::Near(a[2], z, tol);
}

// A row-vector matrix (USD/rigExec layout) rotating by \p degrees about
// axis \p axis (0 x, 1 y, 2 z) and translating by t: p' = p * M.
void
RowVectorRotation(int axis, double degrees, const double t[3], double m[16])
{
    const double a = degrees * kPi / 180.0, c = std::cos(a), s = std::sin(a);
    // Column-vector rotation R (p' = R p); the row-vector matrix is R^T.
    double r[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    const int i = (axis + 1) % 3, j = (axis + 2) % 3;
    r[i][i] = c;
    r[i][j] = -s;
    r[j][i] = s;
    r[j][j] = c;
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col)
            m[row * 4 + col] = r[col][row];
        m[row * 4 + 3] = 0;
    }
    m[12] = t[0];
    m[13] = t[1];
    m[14] = t[2];
    m[15] = 1;
}

// p * M for a row-vector matrix.
void
RowVectorApply(const double m[16], const double p[3], double out[3])
{
    for (int c = 0; c < 3; ++c)
        out[c] = p[0] * m[0 * 4 + c] + p[1] * m[1 * 4 + c] + p[2] * m[2 * 4 + c] + m[12 + c];
}

} // namespace

TEST_SUITE(xform)
{
    // 90 degrees about Z, then translate (1, 2, 3), written as USD writes
    // it: row 0 is the image of x, (0, 1, 0); the translation is elements
    // 12..14.
    {
        const double m[16] = {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 1, 2, 3, 1};
        const Xform x = XformFromRowVector(m);
        const float px[3] = {1, 0, 0}, py[3] = {0, 1, 0}, pz[3] = {0, 0, 1};
        float out[3];
        TransformPoint(x, px, out);
        CHECK(NearVec(out, 1, 3, 3)); // x -> y, plus t
        TransformPoint(x, py, out);
        CHECK(NearVec(out, 0, 2, 3)); // y -> -x, plus t
        TransformPoint(x, pz, out);
        CHECK(NearVec(out, 1, 2, 4));
        CHECK(NearVec(x.origin, 1, 2, 3));
        // Godot's basis columns are the axis images: column 0 is (0, 1, 0).
        CHECK(x.basis[0][0] == 0 && x.basis[1][0] == 1 && x.basis[2][0] == 0);
        // The float overload and the round trip.
        float mf[16];
        for (int k = 0; k < 16; ++k)
            mf[k] = float(m[k]);
        const Xform xf = XformFromRowVector(mf);
        bool same = true;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                same = same && xf.basis[r][c] == x.basis[r][c];
        CHECK(same);
        double back[16];
        XformToRowVector(x, back);
        bool roundTrip = true;
        for (int k = 0; k < 16; ++k)
            roundTrip = roundTrip && back[k] == m[k];
        CHECK(roundTrip);
    }
    // For arbitrary rotations the converted transform maps points as the
    // row-vector matrix does.
    for (int axis = 0; axis < 3; ++axis) {
        for (double deg : {-135.0, -30.0, 17.0, 90.0, 179.0}) {
            const double t[3] = {0.5, -2, 7};
            double m[16];
            RowVectorRotation(axis, deg, t, m);
            const Xform x = XformFromRowVector(m);
            const double p[3] = {0.3, -1.7, 2.2};
            double want[3];
            RowVectorApply(m, p, want);
            const float pf[3] = {float(p[0]), float(p[1]), float(p[2])};
            float got[3];
            TransformPoint(x, pf, got);
            CHECK_MSG(NearVec(got, float(want[0]), float(want[1]), float(want[2]), 1e-5),
                      "axis %d, %g degrees", axis, deg);
        }
    }
    // Quaternion extraction agrees with the brain's Quatf convention
    // (x, y, z, w): +90 degrees about Y maps x to -z.
    {
        const double t[3] = {0, 0, 0};
        double m[16];
        RowVectorRotation(1, 90, t, m);
        const Quat q = QuatFromBasis(XformFromRowVector(m).basis);
        const double h = std::sqrt(0.5);
        CHECK_MSG(test::Near(q.x, 0) && test::Near(q.y, h) && test::Near(q.z, 0) &&
                      test::Near(q.w, h),
                  "q = %f %f %f %f", q.x, q.y, q.z, q.w);
        float basis[3][3];
        BasisFromQuat(q, basis);
        CHECK(test::Near(basis[2][0], -1.0)); // column 0 = image of x = -z
    }
    // Z-up rig: the engine transform of a point mapped into Y-up equals the
    // Y-up image of the rig-space result, and units scale translations.
    {
        RigSpace space;
        space.up = UpAxis::Z;
        space.metersPerUnit = 0.01; // centimetres
        const double t[3] = {100, 200, 300};
        for (int axis = 0; axis < 3; ++axis) {
            double m[16];
            RowVectorRotation(axis, 37, t, m);
            const Xform x = XformFromRig(m, space);
            const double p[3] = {10, -20, 30};
            double rigOut[3];
            RowVectorApply(m, p, rigOut);
            float want[3];
            PointFromRig(rigOut, space, want);
            float pEngine[3];
            PointFromRig(p, space, pEngine);
            // The basis is unitless: apply it to the engine-unit point.
            float got[3];
            TransformPoint(x, pEngine, got);
            CHECK_MSG(NearVec(got, want[0], want[1], want[2], 1e-4), "axis %d", axis);
        }
        // Z up becomes Y up; Y becomes -Z.
        const double up[3] = {0, 0, 1}, fwd[3] = {0, 1, 0};
        float out[3];
        DirectionFromRig(up, space, out);
        CHECK(NearVec(out, 0, 1, 0));
        DirectionFromRig(fwd, space, out);
        CHECK(NearVec(out, 0, 0, -1));
        double back[3];
        const float engine[3] = {1, 2, 3};
        PointToRig(engine, space, back);
        PointFromRig(back, space, out);
        CHECK(NearVec(out, 1, 2, 3));
    }
    // Decompose and compose, with scale and a mirrored basis.
    {
        const double t[3] = {1, 2, 3};
        double m[16];
        RowVectorRotation(0, 60, t, m);
        Xform x = XformFromRowVector(m);
        for (int r = 0; r < 3; ++r) {
            x.basis[r][0] *= 2.0f;
            x.basis[r][2] *= -0.5f;
        }
        const Trs trs = Decompose(x);
        CHECK(test::Near(trs.scale[0], 2.0) && test::Near(trs.scale[1], 1.0) &&
              test::Near(trs.scale[2], -0.5));
        const Xform y = Compose(trs);
        bool same = true;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                same = same && test::Near(y.basis[r][c], x.basis[r][c], 1e-5);
        CHECK(same);
    }
    // Interpolation: ends are exact, the middle of a 90 degree turn is 45
    // degrees, translation lerps, the shorter arc is taken.
    {
        const double t0[3] = {0, 0, 0}, t1[3] = {2, 4, -6};
        double m0[16], m1[16];
        RowVectorRotation(1, 0, t0, m0);
        RowVectorRotation(1, 90, t1, m1);
        const Xform a = XformFromRowVector(m0), b = XformFromRowVector(m1);
        const Xform at0 = Interpolate(a, b, 0), at1 = Interpolate(a, b, 1);
        CHECK(NearVec(at0.origin, 0, 0, 0) && NearVec(at1.origin, 2, 4, -6));
        const Xform mid = Interpolate(a, b, 0.5f);
        CHECK(NearVec(mid.origin, 1, 2, -3));
        const Quat q = QuatFromBasis(mid.basis);
        const double half = 22.5 * kPi / 180.0;
        CHECK_MSG(test::Near(q.y, std::sin(half), 1e-5) && test::Near(q.w, std::cos(half), 1e-5),
                  "q = %f %f %f %f", q.x, q.y, q.z, q.w);
        Quat qa, qb;
        qa.w = 1;
        qb.w = -1; // the same rotation, other sign
        const Quat s = Slerp(qa, qb, 0.5f);
        CHECK(test::Near(std::fabs(s.w), 1.0));
    }
}
