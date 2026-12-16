#include "BrainCoreSensors.h"

#include <cmath>

namespace UsdBrainCore
{

int ShapeSensorAnswer(uint8_t ResultType, const FSensorObservation& Observation, bool bUpIsZ,
    brain_value* Result, float* Confidence)
{
    if (!Result || !Confidence)
    {
        return 0;
    }
    if (!std::isfinite(Observation.Confidence))
    {
        return 0;
    }
    switch (ResultType)
    {
    case BRAIN_BOOL:
    case BRAIN_EVENT:
        Result->i = Observation.bFound ? 1 : 0;
        break;
    case BRAIN_INT:
        Result->i = Observation.Count;
        break;
    case BRAIN_FLOAT:
        if (!Observation.bFound)
        {
            return 0;
        }
        Result->f[0] = float(Observation.DistanceMeters);
        break;
    case BRAIN_FLOAT2:
        if (!Observation.bFound)
        {
            return 0;
        }
        Result->f[0] = float(Observation.Offset[0]);
        Result->f[1] = float(bUpIsZ ? Observation.Offset[1] : Observation.Offset[2]);
        break;
    case BRAIN_FLOAT3:
        if (!Observation.bFound)
        {
            return 0;
        }
        Result->f[0] = float(Observation.Offset[0]);
        Result->f[1] = float(Observation.Offset[1]);
        Result->f[2] = float(Observation.Offset[2]);
        break;
    default:
        return 0;
    }
    for (int I = 0; I < 4; ++I)
    {
        if (!std::isfinite(Result->f[I]))
        {
            return 0;
        }
    }
    *Confidence = Observation.Confidence;
    return 1;
}

bool WithinSensorCone(const double Origin[3], const double Forward[3], const double Target[3],
    double RangeCm, double FovDegrees)
{
    const double D[3] = {Target[0] - Origin[0], Target[1] - Origin[1], Target[2] - Origin[2]};
    const double DistanceSquared = D[0] * D[0] + D[1] * D[1] + D[2] * D[2];
    if (RangeCm > 0.0 && DistanceSquared > RangeCm * RangeCm)
    {
        return false;
    }
    if (FovDegrees <= 0.0 || FovDegrees >= 360.0)
    {
        return true;
    }
    const double ForwardLength =
        std::sqrt(Forward[0] * Forward[0] + Forward[1] * Forward[1] + Forward[2] * Forward[2]);
    const double Distance = std::sqrt(DistanceSquared);
    if (ForwardLength <= 0.0 || Distance <= 0.0)
    {
        return true;
    }
    const double Cos = (D[0] * Forward[0] + D[1] * Forward[1] + D[2] * Forward[2]) / (ForwardLength * Distance);
    const double HalfAngle = 0.5 * FovDegrees * 3.14159265358979323846 / 180.0;
    return Cos >= std::cos(HalfAngle);
}

} // namespace UsdBrainCore
