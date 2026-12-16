#pragma once

// Engine-independent pose math for the usdBrain Unreal plugin. No Unreal
// header, no exceptions, no RTTI: compiled both inside the UE module and by
// the native tests (plugins/unreal/Native/tests).
//
// Matrices are 4x4 doubles, row-major, row-vector convention: a point p
// (a row) maps to p * M, and the translation sits in elements 12-14. This is
// rigExec's layout and also Unreal's FMatrix layout (FMatrix::M[row][col],
// TransformPosition multiplies a row vector), so no transpose happens
// anywhere between the two.

#include <cstdint>

namespace UsdBrainCore
{

/// 16 doubles, row-major, row-vector convention.
struct Mat4
{
    double M[16];
};

/// Translation, rotation (unit quaternion x, y, z, w) and scale, composed
/// as scale, then rotation, then translation, as FTransform composes them.
struct Xform
{
    double Translation[3];
    double Rotation[4];
    double Scale[3];
};

Mat4 Mat4Identity();
Xform XformIdentity();

/// a * b: applies a first, then b (row vectors).
Mat4 Mat4Multiply(const Mat4& A, const Mat4& B);
/// The inverse of a general 4x4; the identity for a singular matrix, with
/// *bOk false (bOk may be null).
Mat4 Mat4Inverse(const Mat4& A, bool* bOk = nullptr);
double Mat4Determinant3x3(const Mat4& A);

/// p * M for a point (w = 1) and for a direction (w = 0).
void Mat4TransformPoint(const Mat4& A, const double P[3], double Out[3]);
void Mat4TransformVector(const Mat4& A, const double V[3], double Out[3]);

/// The rotation part of a row-vector matrix as a quaternion, by the same
/// algorithm FQuat(const FMatrix&) uses, so both give the same quaternion
/// (up to sign) for the same rotation. The upper 3x3 must be orthonormal.
void QuatFromRotationRows(const double R[3][3], double Out[4]);
/// The row-vector rotation matrix of a unit quaternion.
void RotationRowsFromQuat(const double Q[4], double Out[3][3]);
/// Rotates v by unit quaternion q (Hamilton product q v q*), as
/// FQuat::RotateVector does.
void QuatRotateVector(const double Q[4], const double V[3], double Out[3]);
void QuatNormalize(double Q[4]);
/// Shortest-arc spherical interpolation; alpha 0 gives a, 1 gives b.
void QuatSlerp(const double A[4], const double B[4], double Alpha, double Out[4]);

/// Decomposes an affine row-vector matrix into translation, rotation and
/// scale (scale from the row lengths; a negative determinant flips the
/// sign of the X scale). Shear is lost.
Xform XformFromMatrix(const Mat4& A);
Mat4 MatrixFromXform(const Xform& X);

/// Per-transform interpolation: translation and scale lerp, rotation
/// slerp along the shortest arc.
void InterpolateXforms(const Xform* Previous, const Xform* Current, double Alpha,
    Xform* Out, uint32_t Count);

/// Local bone transforms for a skeleton whose bones are listed parents
/// first, from a rig that gives some of them in component space.
///
/// Parents[b] is b's parent index (below b) or -1. RefLocal[b] is b's
/// local reference transform. RigJointOfBone[b] is the index into
/// RigComponent of the rig joint that drives b, or -1. A driven bone's
/// component-space transform is RigComponent[RigJointOfBone[b]]; an
/// undriven one's is RefLocal[b] composed with its parent's. Out[b] is
/// then each bone's local transform: CS(b) * inverse(CS(parent)) for a
/// driven bone and RefLocal[b] for an undriven one. ScratchComponent must
/// hold BoneCount matrices.
void ComposeLocalPose(uint32_t BoneCount, const int32_t* Parents, const Xform* RefLocal,
    const int32_t* RigJointOfBone, const Xform* RigComponent, Mat4* ScratchComponent,
    Xform* Out);

} // namespace UsdBrainCore
