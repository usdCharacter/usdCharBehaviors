#include "core/xform.h"

#include <cmath>

namespace usdbrain {

namespace {

template <class T>
Xform
FromRowVector(const T m[16])
{
    Xform x;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c)
            x.basis[r][c] = float(m[c * 4 + r]);
        x.origin[r] = float(m[12 + r]);
    }
    return x;
}

// The change of basis of a Z-up rig: (x, y, z) -> (x, z, -y).
void
ZUpToYUp(const float in[3], float out[3])
{
    const float x = in[0], y = in[1], z = in[2];
    out[0] = x;
    out[1] = z;
    out[2] = -y;
}

Xform
ToEngine(Xform x, const RigSpace &space)
{
    const float scale = float(space.metersPerUnit);
    if (space.up == UpAxis::Z) {
        // C * A * C^T: map each column (an axis image) through C, then
        // permute the columns the same way.
        float cols[3][3];
        for (int c = 0; c < 3; ++c) {
            const float col[3] = {x.basis[0][c], x.basis[1][c], x.basis[2][c]};
            ZUpToYUp(col, cols[c]);
        }
        // Column c of C*A*C^T is C applied to column (C^T e_c) of A:
        // e_x -> x, e_y -> -z, e_z -> y.
        for (int r = 0; r < 3; ++r) {
            x.basis[r][0] = cols[0][r];
            x.basis[r][1] = cols[2][r];
            x.basis[r][2] = -cols[1][r];
        }
        float t[3];
        ZUpToYUp(x.origin, t);
        for (int r = 0; r < 3; ++r)
            x.origin[r] = t[r];
    }
    for (int r = 0; r < 3; ++r)
        x.origin[r] *= scale;
    return x;
}

} // namespace

Xform
XformFromRowVector(const float m[16])
{
    return FromRowVector(m);
}

Xform
XformFromRowVector(const double m[16])
{
    return FromRowVector(m);
}

Xform
XformFromRig(const float m[16], const RigSpace &space)
{
    return ToEngine(FromRowVector(m), space);
}

Xform
XformFromRig(const double m[16], const RigSpace &space)
{
    return ToEngine(FromRowVector(m), space);
}

void
XformToRowVector(const Xform &x, double out[16])
{
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c)
            out[c * 4 + r] = double(x.basis[r][c]);
        out[r * 4 + 3] = 0.0;
        out[12 + r] = double(x.origin[r]);
    }
    out[15] = 1.0;
}

void
DirectionFromRig(const double in[3], const RigSpace &space, float out[3])
{
    const float v[3] = {float(in[0]), float(in[1]), float(in[2])};
    if (space.up == UpAxis::Z) {
        ZUpToYUp(v, out);
    } else {
        out[0] = v[0];
        out[1] = v[1];
        out[2] = v[2];
    }
}

void
PointFromRig(const double in[3], const RigSpace &space, float out[3])
{
    DirectionFromRig(in, space, out);
    const float scale = float(space.metersPerUnit);
    for (int k = 0; k < 3; ++k)
        out[k] *= scale;
}

void
PointToRig(const float in[3], const RigSpace &space, double out[3])
{
    const double inv =
        space.metersPerUnit != 0.0 ? 1.0 / space.metersPerUnit : 1.0;
    if (space.up == UpAxis::Z) {
        // Inverse of (x, y, z) -> (x, z, -y): (x, y, z) -> (x, -z, y).
        out[0] = double(in[0]) * inv;
        out[1] = -double(in[2]) * inv;
        out[2] = double(in[1]) * inv;
    } else {
        for (int k = 0; k < 3; ++k)
            out[k] = double(in[k]) * inv;
    }
}

void
TransformPoint(const Xform &x, const float p[3], float out[3])
{
    for (int r = 0; r < 3; ++r)
        out[r] = x.basis[r][0] * p[0] + x.basis[r][1] * p[1] +
                 x.basis[r][2] * p[2] + x.origin[r];
}

Quat
QuatFromBasis(const float m[3][3])
{
    // Shepperd's method on the column-vector rotation matrix.
    Quat q;
    const float trace = m[0][0] + m[1][1] + m[2][2];
    if (trace > 0.0f) {
        const float s = std::sqrt(trace + 1.0f) * 2.0f;
        q.w = 0.25f * s;
        q.x = (m[2][1] - m[1][2]) / s;
        q.y = (m[0][2] - m[2][0]) / s;
        q.z = (m[1][0] - m[0][1]) / s;
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        const float s = std::sqrt(1.0f + m[0][0] - m[1][1] - m[2][2]) * 2.0f;
        q.w = (m[2][1] - m[1][2]) / s;
        q.x = 0.25f * s;
        q.y = (m[0][1] + m[1][0]) / s;
        q.z = (m[0][2] + m[2][0]) / s;
    } else if (m[1][1] > m[2][2]) {
        const float s = std::sqrt(1.0f + m[1][1] - m[0][0] - m[2][2]) * 2.0f;
        q.w = (m[0][2] - m[2][0]) / s;
        q.x = (m[0][1] + m[1][0]) / s;
        q.y = 0.25f * s;
        q.z = (m[1][2] + m[2][1]) / s;
    } else {
        const float s = std::sqrt(1.0f + m[2][2] - m[0][0] - m[1][1]) * 2.0f;
        q.w = (m[1][0] - m[0][1]) / s;
        q.x = (m[0][2] + m[2][0]) / s;
        q.y = (m[1][2] + m[2][1]) / s;
        q.z = 0.25f * s;
    }
    const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (n > 0.0f) {
        q.x /= n;
        q.y /= n;
        q.z /= n;
        q.w /= n;
    }
    return q;
}

void
BasisFromQuat(const Quat &q, float m[3][3])
{
    const float x = q.x, y = q.y, z = q.z, w = q.w;
    m[0][0] = 1 - 2 * (y * y + z * z);
    m[0][1] = 2 * (x * y - z * w);
    m[0][2] = 2 * (x * z + y * w);
    m[1][0] = 2 * (x * y + z * w);
    m[1][1] = 1 - 2 * (x * x + z * z);
    m[1][2] = 2 * (y * z - x * w);
    m[2][0] = 2 * (x * z - y * w);
    m[2][1] = 2 * (y * z + x * w);
    m[2][2] = 1 - 2 * (x * x + y * y);
}

Trs
Decompose(const Xform &x)
{
    Trs trs;
    float rot[3][3];
    for (int c = 0; c < 3; ++c) {
        const float len = std::sqrt(x.basis[0][c] * x.basis[0][c] +
                                    x.basis[1][c] * x.basis[1][c] +
                                    x.basis[2][c] * x.basis[2][c]);
        trs.scale[c] = len;
        for (int r = 0; r < 3; ++r)
            rot[r][c] = len > 0.0f ? x.basis[r][c] / len : (r == c ? 1.0f : 0.0f);
    }
    const float det =
        rot[0][0] * (rot[1][1] * rot[2][2] - rot[1][2] * rot[2][1]) -
        rot[0][1] * (rot[1][0] * rot[2][2] - rot[1][2] * rot[2][0]) +
        rot[0][2] * (rot[1][0] * rot[2][1] - rot[1][1] * rot[2][0]);
    if (det < 0.0f) {
        trs.scale[2] = -trs.scale[2];
        for (int r = 0; r < 3; ++r)
            rot[r][2] = -rot[r][2];
    }
    trs.rotation = QuatFromBasis(rot);
    for (int r = 0; r < 3; ++r)
        trs.translation[r] = x.origin[r];
    return trs;
}

Xform
Compose(const Trs &trs)
{
    Xform x;
    BasisFromQuat(trs.rotation, x.basis);
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c)
            x.basis[r][c] *= trs.scale[c];
        x.origin[r] = trs.translation[r];
    }
    return x;
}

Quat
Slerp(const Quat &a, const Quat &bIn, float t)
{
    Quat b = bIn;
    float cosom = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (cosom < 0.0f) {
        cosom = -cosom;
        b.x = -b.x;
        b.y = -b.y;
        b.z = -b.z;
        b.w = -b.w;
    }
    float s0 = 1.0f - t, s1 = t;
    if (cosom < 0.9999995f) {
        const float omega = std::acos(cosom);
        const float sinom = std::sin(omega);
        s0 = std::sin((1.0f - t) * omega) / sinom;
        s1 = std::sin(t * omega) / sinom;
    }
    Quat q;
    q.x = s0 * a.x + s1 * b.x;
    q.y = s0 * a.y + s1 * b.y;
    q.z = s0 * a.z + s1 * b.z;
    q.w = s0 * a.w + s1 * b.w;
    const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (n > 0.0f) {
        q.x /= n;
        q.y /= n;
        q.z /= n;
        q.w /= n;
    }
    return q;
}

Xform
Interpolate(const Xform &a, const Xform &b, float t)
{
    if (t <= 0.0f)
        return a;
    if (t >= 1.0f)
        return b;
    const Trs ta = Decompose(a), tb = Decompose(b);
    Trs out;
    for (int k = 0; k < 3; ++k) {
        out.translation[k] =
            ta.translation[k] + (tb.translation[k] - ta.translation[k]) * t;
        out.scale[k] = ta.scale[k] + (tb.scale[k] - ta.scale[k]) * t;
    }
    out.rotation = Slerp(ta.rotation, tb.rotation, t);
    return Compose(out);
}

} // namespace usdbrain
