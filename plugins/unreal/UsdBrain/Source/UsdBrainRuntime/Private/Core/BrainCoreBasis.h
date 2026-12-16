#pragma once

// The change of basis between a USD stage's convention and Unreal's, for
// the rig's joint matrices and for the brain's vectors. Engine-independent.
//
// USD is right-handed with the up axis the stage records (upAxis "Y" or
// "Z") in the stage's units (metersPerUnit; USD's own fallback is 0.01).
// Unreal is left-handed, Z-up, in centimetres, X forward, Y right.
//
// Mapping a right-handed frame to a left-handed one needs a reflection
// (a matrix with determinant -1); no rotation can do it. The reflection
// that keeps "up" up and keeps X is, written as Unreal = C * USD for
// column vectors:
//
//   upAxis Y:  C = [1 0 0; 0 0 1; 0 1 0]    (x, y, z) -> (x, z, y)
//   upAxis Z:  C = [1 0 0; 0 -1 0; 0 0 1]   (x, y, z) -> (x, -y, z)
//
// These are the conversions Unreal's own USD importer applies (swap Y and Z
// for a Y-up stage, negate Y for a Z-up stage), so a skeletal mesh imported
// through it and a rig converted here agree.
//
// A point also scales by S = metersPerUnit * 100 (stage units to cm).
// For a row-vector matrix M (p' = p * M) with linear block A and
// translation row t, the same transform expressed in Unreal is
//
//   A' = C * A * C^T          t' = S * (t * C^T)
//
// (derivation: p_ue = S * p * C^T for a row p, so p_ue * M' must equal
// S * (p * M) * C^T for every p; C is orthogonal, so C^-T = C). A' is a
// proper rotation again whenever A is one, because the two reflections
// cancel, so it converts to an FQuat without a sign flip. Rotation angles
// change sign (a reflection reverses orientation) while points move to the
// mirrored places, which is exactly what keeps a pose looking the same.

#include "BrainCoreMath.h"

namespace UsdBrainCore
{

enum class EUpAxis : uint8_t
{
    Y = 0,
    Z = 1,
};

/// A source convention: the stage's up axis and units.
struct FConvention
{
    EUpAxis UpAxis = EUpAxis::Y;
    double MetersPerUnit = 1.0;
};

/// Converts between one source convention and Unreal's (Z-up, left-handed,
/// centimetres).
class FBasis
{
public:
    explicit FBasis(const FConvention& Source = FConvention());

    const FConvention& GetSource() const { return Source; }
    /// Centimetres per source unit.
    double GetScale() const { return Scale; }
    /// The 3x3 C above, row-major.
    const double (&GetC() const)[3][3] { return C; }

    /// Source point to Unreal (axes and units).
    void PointToUnreal(const double In[3], double Out[3]) const;
    /// Source direction to Unreal (axes only).
    void DirectionToUnreal(const double In[3], double Out[3]) const;
    /// Unreal point to source (axes and units).
    void PointFromUnreal(const double In[3], double Out[3]) const;
    /// Unreal direction to source (axes only).
    void DirectionFromUnreal(const double In[3], double Out[3]) const;

    /// A source row-vector matrix to the same transform in Unreal.
    Mat4 MatrixToUnreal(const Mat4& In) const;
    /// An Unreal row-vector matrix back to the source convention.
    Mat4 MatrixFromUnreal(const Mat4& In) const;
    /// MatrixToUnreal, decomposed.
    Xform XformToUnreal(const Mat4& In) const;

    /// A source quaternion (x, y, z, w) to Unreal: the rotation of
    /// C * R(q) * C^T.
    void QuatToUnreal(const double In[4], double Out[4]) const;

    /// Converts Count matrices (16 doubles each, as brain_rig gives them)
    /// into Unreal transforms.
    void JointsToUnreal(const double* Matrices, uint32_t Count, Xform* Out) const;

private:
    FConvention Source;
    double Scale = 100.0;
    double C[3][3];
};

/// The brain's own vectors (capsule velocity, sensor answers) are in
/// metres, in the character's axes. Their axes follow the rig's up axis,
/// their units are always metres: this is the convention to use for them.
inline FConvention BrainVectorConvention(EUpAxis UpAxis)
{
    FConvention Result;
    Result.UpAxis = UpAxis;
    Result.MetersPerUnit = 1.0;
    return Result;
}

} // namespace UsdBrainCore
