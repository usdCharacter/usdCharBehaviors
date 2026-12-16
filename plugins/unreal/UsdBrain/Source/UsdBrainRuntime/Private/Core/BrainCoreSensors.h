#pragma once

// How the world query bridge turns what the engine found into the answer
// a sensor's result type takes. Engine-independent.
//
// The brain fixes a sensor's result type at compile time
// (brain_program_sensor_result_type); the engine finds things in its own
// units. An observation is what the engine found, already converted to
// the brain's convention (metres, character axes); ShapeSensorAnswer picks
// the answer by result type:
//
//   Bool / Event  whether something was found (always an answer)
//   Int           how many were found (always an answer)
//   Float         distance in metres to the nearest (no answer when none)
//   Float2        the nearest's offset on the ground plane, the two
//                 horizontal axes of the character's convention (none
//                 when nothing was found)
//   Float3        the nearest's offset from the sensor origin in the
//                 character's axes, metres (none when nothing was found)
//   Quatf         no answer
//
// "No answer" leaves the slot with its previous value, which ages.

#include "brain_c.h"

#include <cstdint>

namespace UsdBrainCore
{

struct FSensorObservation
{
    bool bFound = false;
    int32_t Count = 0;
    double DistanceMeters = 0.0;
    /// Offset of the nearest find from the origin, character axes, metres.
    double Offset[3] = {0.0, 0.0, 0.0};
    float Confidence = 1.0f;
};

/// The brain_c sensor kinds (brain_program_sensor_kind).
enum class ESensorKind : uint8_t
{
    Sight = 0,
    Hearing = 1,
    NavQuery = 2,
    Raycast = 3,
    Proximity = 4,
};

/// Fills Result (preset by the brain to the type's zero) and Confidence.
/// UpIsZ selects the horizontal axes for Float2: (x, y) when the
/// character's up axis is Z, (x, z) when it is Y. Returns 1 to answer, 0
/// for no answer.
int ShapeSensorAnswer(uint8_t ResultType, const FSensorObservation& Observation, bool bUpIsZ,
    brain_value* Result, float* Confidence);

/// True when Target lies within RangeCm of Origin and inside the cone of
/// full angle FovDegrees around Forward (a fov of 360 or more, or 0 or
/// less, accepts every direction). Forward need not be normalised.
bool WithinSensorCone(const double Origin[3], const double Forward[3], const double Target[3],
    double RangeCm, double FovDegrees);

} // namespace UsdBrainCore
