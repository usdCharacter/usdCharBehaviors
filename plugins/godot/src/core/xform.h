#ifndef USDBRAIN_GODOT_CORE_XFORM_H
#define USDBRAIN_GODOT_CORE_XFORM_H

/// Rigid transforms between rigExec's matrix convention and the engine's,
/// and the pose interpolation the render frames use. No Godot header.
///
/// rigExec and the brain write a 4x4 matrix as 16 numbers, row-major,
/// in the row-vector convention: a point p (a row) maps to p * M, so
/// rows 0-2 are the images of the x, y and z axes and row 3 (elements
/// 12-14) is the translation (docs/tick.md, "Conversion to the host
/// kind"; rigExec's RrMat4T::_mtx[4][4]).
///
/// Xform is the column-vector form Godot's Transform3D uses:
/// p' = basis * p + origin, basis[r][c] being row r, column c, so the
/// basis columns are the images of the axes. Converting is a transpose
/// of the 3x3 block plus the translation row:
///
///     basis[r][c] = M[c][r]     origin[r] = M[3][r]
///
/// Both sides are right-handed. A rig authored Z-up is turned Y-up by
/// the change of basis C (x, y, z) -> (x, z, -y), as C * A * C^T for the
/// rotation and C * t for the translation; metres per rig unit scales
/// the translation only.

#include <cstdint>

namespace usdbrain {

/// A transform in the column-vector convention (Godot's Transform3D).
struct Xform {
    float basis[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    float origin[3] = {0, 0, 0};
};

/// A rotation as x, y, z, w (the brain's Quatf order, and Godot's).
struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
};

enum class UpAxis : uint8_t { Y = 0, Z = 1 };

/// How the rig's asset space relates to the engine's: its up axis and
/// metres per rig unit.
struct RigSpace {
    UpAxis up = UpAxis::Y;
    double metersPerUnit = 1.0;
};

/// The column-vector transform of a row-major, row-vector matrix.
Xform XformFromRowVector(const float m[16]);
Xform XformFromRowVector(const double m[16]);
/// The same, then from the rig's space to the engine's (Y up, metres).
Xform XformFromRig(const float m[16], const RigSpace &space);
Xform XformFromRig(const double m[16], const RigSpace &space);
/// The row-major, row-vector matrix of \p x.
void XformToRowVector(const Xform &x, double out[16]);

/// A point or direction of the rig's space in the engine's.
void PointFromRig(const double in[3], const RigSpace &space, float out[3]);
void DirectionFromRig(const double in[3], const RigSpace &space, float out[3]);
/// A point of the engine's space in the rig's.
void PointToRig(const float in[3], const RigSpace &space, double out[3]);

/// \p x applied to point \p p.
void TransformPoint(const Xform &x, const float p[3], float out[3]);

/// The rotation of an orthonormal 3x3 basis (column-vector convention).
Quat QuatFromBasis(const float basis[3][3]);
/// The basis of a unit quaternion.
void BasisFromQuat(const Quat &q, float basis[3][3]);

/// A transform split into translation, rotation and per-axis scale. A
/// basis with a negative determinant takes the sign on its z scale.
/// Shear is not represented.
struct Trs {
    float translation[3] = {0, 0, 0};
    Quat rotation;
    float scale[3] = {1, 1, 1};
};
Trs Decompose(const Xform &x);
Xform Compose(const Trs &trs);

/// Spherical interpolation from \p a to \p b along the shorter arc; a
/// normalised lerp when the two are within about 0.06 degrees.
Quat Slerp(const Quat &a, const Quat &b, float t);

/// The render-frame pose between the last two fixed steps: translation
/// and scale lerp, rotation slerps, at \p t in [0, 1] (0 gives \p a, 1
/// gives \p b up to rounding).
Xform Interpolate(const Xform &a, const Xform &b, float t);

} // namespace usdbrain

#endif
