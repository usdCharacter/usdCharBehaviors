#include "BrainCoreMath.h"

#include <cmath>
#include <cstring>

namespace UsdBrainCore
{

Mat4 Mat4Identity()
{
    Mat4 Result;
    std::memset(Result.M, 0, sizeof(Result.M));
    Result.M[0] = Result.M[5] = Result.M[10] = Result.M[15] = 1.0;
    return Result;
}

Xform XformIdentity()
{
    Xform Result;
    Result.Translation[0] = Result.Translation[1] = Result.Translation[2] = 0.0;
    Result.Rotation[0] = Result.Rotation[1] = Result.Rotation[2] = 0.0;
    Result.Rotation[3] = 1.0;
    Result.Scale[0] = Result.Scale[1] = Result.Scale[2] = 1.0;
    return Result;
}

Mat4 Mat4Multiply(const Mat4& A, const Mat4& B)
{
    Mat4 Result;
    for (int Row = 0; Row < 4; ++Row)
    {
        for (int Col = 0; Col < 4; ++Col)
        {
            double Sum = 0.0;
            for (int K = 0; K < 4; ++K)
            {
                Sum += A.M[Row * 4 + K] * B.M[K * 4 + Col];
            }
            Result.M[Row * 4 + Col] = Sum;
        }
    }
    return Result;
}

Mat4 Mat4Inverse(const Mat4& A, bool* bOk)
{
    const double* m = A.M;
    double Inv[16];
    Inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    Inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    Inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    Inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    Inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    Inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    Inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    Inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    Inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    Inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    Inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    Inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    Inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    Inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    Inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    Inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];

    const double Det = m[0] * Inv[0] + m[1] * Inv[4] + m[2] * Inv[8] + m[3] * Inv[12];
    if (Det == 0.0 || !std::isfinite(Det))
    {
        if (bOk)
        {
            *bOk = false;
        }
        return Mat4Identity();
    }
    Mat4 Result;
    const double InvDet = 1.0 / Det;
    for (int I = 0; I < 16; ++I)
    {
        Result.M[I] = Inv[I] * InvDet;
    }
    if (bOk)
    {
        *bOk = true;
    }
    return Result;
}

double Mat4Determinant3x3(const Mat4& A)
{
    const double* m = A.M;
    return m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) +
           m[2] * (m[4] * m[9] - m[5] * m[8]);
}

void Mat4TransformPoint(const Mat4& A, const double P[3], double Out[3])
{
    double Result[3];
    for (int Col = 0; Col < 3; ++Col)
    {
        Result[Col] = P[0] * A.M[0 * 4 + Col] + P[1] * A.M[1 * 4 + Col] + P[2] * A.M[2 * 4 + Col] +
                      A.M[3 * 4 + Col];
    }
    Out[0] = Result[0];
    Out[1] = Result[1];
    Out[2] = Result[2];
}

void Mat4TransformVector(const Mat4& A, const double V[3], double Out[3])
{
    double Result[3];
    for (int Col = 0; Col < 3; ++Col)
    {
        Result[Col] = V[0] * A.M[0 * 4 + Col] + V[1] * A.M[1 * 4 + Col] + V[2] * A.M[2 * 4 + Col];
    }
    Out[0] = Result[0];
    Out[1] = Result[1];
    Out[2] = Result[2];
}

void QuatFromRotationRows(const double R[3][3], double Out[4])
{
    // The trace method, branch for branch as FQuat(const FMatrix&): for a
    // row-vector matrix the vector part is built from R[j][k] - R[k][j].
    const double Trace = R[0][0] + R[1][1] + R[2][2];
    if (Trace > 0.0)
    {
        const double InvS = 1.0 / std::sqrt(Trace + 1.0);
        const double S = 0.5 * InvS;
        Out[3] = 0.5 / InvS;
        Out[0] = (R[1][2] - R[2][1]) * S;
        Out[1] = (R[2][0] - R[0][2]) * S;
        Out[2] = (R[0][1] - R[1][0]) * S;
    }
    else
    {
        int I = 0;
        if (R[1][1] > R[0][0])
        {
            I = 1;
        }
        if (R[2][2] > R[I][I])
        {
            I = 2;
        }
        static const int Next[3] = {1, 2, 0};
        const int J = Next[I];
        const int K = Next[J];
        const double S0 = R[I][I] - R[J][J] - R[K][K] + 1.0;
        const double InvS = 1.0 / std::sqrt(S0);
        const double S = 0.5 * InvS;
        double Q[4];
        Q[I] = 0.5 / InvS;
        Q[3] = (R[J][K] - R[K][J]) * S;
        Q[J] = (R[I][J] + R[J][I]) * S;
        Q[K] = (R[I][K] + R[K][I]) * S;
        Out[0] = Q[0];
        Out[1] = Q[1];
        Out[2] = Q[2];
        Out[3] = Q[3];
    }
    QuatNormalize(Out);
}

void RotationRowsFromQuat(const double Q[4], double Out[3][3])
{
    const double X = Q[0], Y = Q[1], Z = Q[2], W = Q[3];
    const double X2 = X + X, Y2 = Y + Y, Z2 = Z + Z;
    const double XX = X * X2, XY = X * Y2, XZ = X * Z2;
    const double YY = Y * Y2, YZ = Y * Z2, ZZ = Z * Z2;
    const double WX = W * X2, WY = W * Y2, WZ = W * Z2;
    // Row-vector form: the transpose of the usual column-vector matrix.
    Out[0][0] = 1.0 - (YY + ZZ);
    Out[0][1] = XY + WZ;
    Out[0][2] = XZ - WY;
    Out[1][0] = XY - WZ;
    Out[1][1] = 1.0 - (XX + ZZ);
    Out[1][2] = YZ + WX;
    Out[2][0] = XZ + WY;
    Out[2][1] = YZ - WX;
    Out[2][2] = 1.0 - (XX + YY);
}

void QuatRotateVector(const double Q[4], const double V[3], double Out[3])
{
    // v' = v + 2w (q x v) + 2 q x (q x v), q the vector part.
    const double QX = Q[0], QY = Q[1], QZ = Q[2], W = Q[3];
    const double TX = 2.0 * (QY * V[2] - QZ * V[1]);
    const double TY = 2.0 * (QZ * V[0] - QX * V[2]);
    const double TZ = 2.0 * (QX * V[1] - QY * V[0]);
    Out[0] = V[0] + W * TX + (QY * TZ - QZ * TY);
    Out[1] = V[1] + W * TY + (QZ * TX - QX * TZ);
    Out[2] = V[2] + W * TZ + (QX * TY - QY * TX);
}

void QuatNormalize(double Q[4])
{
    const double Length = std::sqrt(Q[0] * Q[0] + Q[1] * Q[1] + Q[2] * Q[2] + Q[3] * Q[3]);
    if (Length > 0.0 && std::isfinite(Length))
    {
        for (int I = 0; I < 4; ++I)
        {
            Q[I] /= Length;
        }
    }
    else
    {
        Q[0] = Q[1] = Q[2] = 0.0;
        Q[3] = 1.0;
    }
}

void QuatSlerp(const double A[4], const double B[4], double Alpha, double Out[4])
{
    double Cos = A[0] * B[0] + A[1] * B[1] + A[2] * B[2] + A[3] * B[3];
    double Sign = 1.0;
    if (Cos < 0.0)
    {
        Cos = -Cos;
        Sign = -1.0;
    }
    double WeightA = 1.0 - Alpha;
    double WeightB = Alpha;
    if (Cos < 0.9999)
    {
        const double Omega = std::acos(Cos);
        const double InvSin = 1.0 / std::sin(Omega);
        WeightA = std::sin((1.0 - Alpha) * Omega) * InvSin;
        WeightB = std::sin(Alpha * Omega) * InvSin;
    }
    WeightB *= Sign;
    for (int I = 0; I < 4; ++I)
    {
        Out[I] = WeightA * A[I] + WeightB * B[I];
    }
    QuatNormalize(Out);
}

Xform XformFromMatrix(const Mat4& A)
{
    Xform Result = XformIdentity();
    double Rows[3][3];
    for (int Row = 0; Row < 3; ++Row)
    {
        for (int Col = 0; Col < 3; ++Col)
        {
            Rows[Row][Col] = A.M[Row * 4 + Col];
        }
        Result.Translation[Row] = A.M[12 + Row];
    }
    for (int Row = 0; Row < 3; ++Row)
    {
        const double Length = std::sqrt(Rows[Row][0] * Rows[Row][0] + Rows[Row][1] * Rows[Row][1] +
                                         Rows[Row][2] * Rows[Row][2]);
        Result.Scale[Row] = Length;
        if (Length > 0.0)
        {
            for (int Col = 0; Col < 3; ++Col)
            {
                Rows[Row][Col] /= Length;
            }
        }
    }
    if (Mat4Determinant3x3(A) < 0.0)
    {
        Result.Scale[0] = -Result.Scale[0];
        for (int Col = 0; Col < 3; ++Col)
        {
            Rows[0][Col] = -Rows[0][Col];
        }
    }
    QuatFromRotationRows(Rows, Result.Rotation);
    return Result;
}

Mat4 MatrixFromXform(const Xform& X)
{
    double Rows[3][3];
    RotationRowsFromQuat(X.Rotation, Rows);
    Mat4 Result = Mat4Identity();
    for (int Row = 0; Row < 3; ++Row)
    {
        for (int Col = 0; Col < 3; ++Col)
        {
            Result.M[Row * 4 + Col] = Rows[Row][Col] * X.Scale[Row];
        }
        Result.M[12 + Row] = X.Translation[Row];
    }
    return Result;
}

void InterpolateXforms(const Xform* Previous, const Xform* Current, double Alpha, Xform* Out,
    uint32_t Count)
{
    const double Clamped = Alpha < 0.0 ? 0.0 : (Alpha > 1.0 ? 1.0 : Alpha);
    for (uint32_t I = 0; I < Count; ++I)
    {
        Xform Result;
        for (int K = 0; K < 3; ++K)
        {
            Result.Translation[K] = Previous[I].Translation[K] +
                                    (Current[I].Translation[K] - Previous[I].Translation[K]) * Clamped;
            Result.Scale[K] = Previous[I].Scale[K] + (Current[I].Scale[K] - Previous[I].Scale[K]) * Clamped;
        }
        QuatSlerp(Previous[I].Rotation, Current[I].Rotation, Clamped, Result.Rotation);
        Out[I] = Result;
    }
}

void ComposeLocalPose(uint32_t BoneCount, const int32_t* Parents, const Xform* RefLocal,
    const int32_t* RigJointOfBone, const Xform* RigComponent, Mat4* ScratchComponent, Xform* Out)
{
    for (uint32_t Bone = 0; Bone < BoneCount; ++Bone)
    {
        const int32_t Parent = Parents[Bone];
        const bool bHasParent = Parent >= 0 && uint32_t(Parent) < Bone;
        const int32_t Joint = RigJointOfBone ? RigJointOfBone[Bone] : -1;
        if (Joint >= 0)
        {
            ScratchComponent[Bone] = MatrixFromXform(RigComponent[Joint]);
            if (bHasParent)
            {
                const Mat4 ParentInverse = Mat4Inverse(ScratchComponent[Parent]);
                Out[Bone] = XformFromMatrix(Mat4Multiply(ScratchComponent[Bone], ParentInverse));
            }
            else
            {
                Out[Bone] = RigComponent[Joint];
            }
        }
        else
        {
            const Mat4 Local = MatrixFromXform(RefLocal[Bone]);
            ScratchComponent[Bone] = bHasParent ? Mat4Multiply(Local, ScratchComponent[Parent]) : Local;
            Out[Bone] = RefLocal[Bone];
        }
    }
}

} // namespace UsdBrainCore
