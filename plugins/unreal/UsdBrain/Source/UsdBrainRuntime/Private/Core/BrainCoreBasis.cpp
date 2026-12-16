#include "BrainCoreBasis.h"

#include <cstring>

namespace UsdBrainCore
{

FBasis::FBasis(const FConvention& InSource)
    : Source(InSource)
{
    Scale = Source.MetersPerUnit * 100.0;
    std::memset(C, 0, sizeof(C));
    C[0][0] = 1.0;
    if (Source.UpAxis == EUpAxis::Y)
    {
        C[1][2] = 1.0;
        C[2][1] = 1.0;
    }
    else
    {
        C[1][1] = -1.0;
        C[2][2] = 1.0;
    }
}

void FBasis::DirectionToUnreal(const double In[3], double Out[3]) const
{
    double Result[3];
    for (int Row = 0; Row < 3; ++Row)
    {
        Result[Row] = C[Row][0] * In[0] + C[Row][1] * In[1] + C[Row][2] * In[2];
    }
    Out[0] = Result[0];
    Out[1] = Result[1];
    Out[2] = Result[2];
}

void FBasis::DirectionFromUnreal(const double In[3], double Out[3]) const
{
    double Result[3];
    for (int Row = 0; Row < 3; ++Row)
    {
        Result[Row] = C[0][Row] * In[0] + C[1][Row] * In[1] + C[2][Row] * In[2];
    }
    Out[0] = Result[0];
    Out[1] = Result[1];
    Out[2] = Result[2];
}

void FBasis::PointToUnreal(const double In[3], double Out[3]) const
{
    DirectionToUnreal(In, Out);
    Out[0] *= Scale;
    Out[1] *= Scale;
    Out[2] *= Scale;
}

void FBasis::PointFromUnreal(const double In[3], double Out[3]) const
{
    DirectionFromUnreal(In, Out);
    const double Inverse = Scale != 0.0 ? 1.0 / Scale : 0.0;
    Out[0] *= Inverse;
    Out[1] *= Inverse;
    Out[2] *= Inverse;
}

Mat4 FBasis::MatrixToUnreal(const Mat4& In) const
{
    Mat4 Result = Mat4Identity();
    // A' = C * A * C^T.
    for (int Row = 0; Row < 3; ++Row)
    {
        for (int Col = 0; Col < 3; ++Col)
        {
            double Sum = 0.0;
            for (int K = 0; K < 3; ++K)
            {
                for (int L = 0; L < 3; ++L)
                {
                    Sum += C[Row][K] * In.M[K * 4 + L] * C[Col][L];
                }
            }
            Result.M[Row * 4 + Col] = Sum;
        }
    }
    // t' = S * (t * C^T) = S * C * t for the column t.
    const double Translation[3] = {In.M[12], In.M[13], In.M[14]};
    double Converted[3];
    PointToUnreal(Translation, Converted);
    Result.M[12] = Converted[0];
    Result.M[13] = Converted[1];
    Result.M[14] = Converted[2];
    return Result;
}

Mat4 FBasis::MatrixFromUnreal(const Mat4& In) const
{
    Mat4 Result = Mat4Identity();
    // A = C^T * A' * C.
    for (int Row = 0; Row < 3; ++Row)
    {
        for (int Col = 0; Col < 3; ++Col)
        {
            double Sum = 0.0;
            for (int K = 0; K < 3; ++K)
            {
                for (int L = 0; L < 3; ++L)
                {
                    Sum += C[K][Row] * In.M[K * 4 + L] * C[L][Col];
                }
            }
            Result.M[Row * 4 + Col] = Sum;
        }
    }
    const double Translation[3] = {In.M[12], In.M[13], In.M[14]};
    double Converted[3];
    PointFromUnreal(Translation, Converted);
    Result.M[12] = Converted[0];
    Result.M[13] = Converted[1];
    Result.M[14] = Converted[2];
    return Result;
}

Xform FBasis::XformToUnreal(const Mat4& In) const
{
    return XformFromMatrix(MatrixToUnreal(In));
}

void FBasis::QuatToUnreal(const double In[4], double Out[4]) const
{
    double Rows[3][3];
    RotationRowsFromQuat(In, Rows);
    Mat4 SourceMatrix = Mat4Identity();
    for (int Row = 0; Row < 3; ++Row)
    {
        for (int Col = 0; Col < 3; ++Col)
        {
            SourceMatrix.M[Row * 4 + Col] = Rows[Row][Col];
        }
    }
    const Mat4 Converted = MatrixToUnreal(SourceMatrix);
    double ConvertedRows[3][3];
    for (int Row = 0; Row < 3; ++Row)
    {
        for (int Col = 0; Col < 3; ++Col)
        {
            ConvertedRows[Row][Col] = Converted.M[Row * 4 + Col];
        }
    }
    QuatFromRotationRows(ConvertedRows, Out);
}

void FBasis::JointsToUnreal(const double* Matrices, uint32_t Count, Xform* Out) const
{
    for (uint32_t Joint = 0; Joint < Count; ++Joint)
    {
        Mat4 JointMatrix;
        std::memcpy(JointMatrix.M, Matrices + size_t(Joint) * 16, sizeof(JointMatrix.M));
        Out[Joint] = XformToUnreal(JointMatrix);
    }
}

} // namespace UsdBrainCore
