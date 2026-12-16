#ifndef BRAIN_RIG_OPS_KERNELS_H
#define BRAIN_RIG_OPS_KERNELS_H

/// The math of the four blend ops usdBrain proposes for rigExec
/// (RigExecClipPlayer, RigExecBlendSpace, RigExecAvarMask,
/// RigExecInertialize), as pure functions: no rigExec type, no USD type,
/// no state but what the caller passes, no allocation. ops.cpp wraps them
/// as a rigExec op library; docs/rigexec-additions.md describes the ops.
///
/// Everything is double arithmetic in a fixed order (+ - * /, floor and
/// sqrt, all exactly rounded), so equal inputs give equal bits.

#include <cstddef>
#include <cstdint>

namespace brainRigOps {

/// How a key reaches the next one. Numbers are part of a clip's saved
/// form.
enum class Interp : uint8_t {
    Held = 0,   // the key's value until the next key
    Linear = 1, // a straight line to the next key
    /// A cubic Hermite segment whose tangents at both keys are those of
    /// the Catmull-Rom spline through the neighbouring keys (one-sided
    /// at the ends of the curve): smooth through every key.
    Cubic = 2,
};

/// What a clip's time does outside [0, length]. Numbered as
/// brain::LoopMode and as the op's loop token.
enum class Loop : uint8_t { Loop = 0, Once = 1, PingPong = 2 };

/// One avar's keys: \p count of them, times strictly ascending, in
/// seconds. \p interp[k] says how key k reaches key k + 1.
struct Curve {
    const double *times = nullptr;
    const double *values = nullptr;
    const uint8_t *interp = nullptr; // Interp per key
    size_t count = 0;
};

/// The curve at \p time: the first key's value at or before it, the last
/// key's at or after it, and the interpolation of the two keys around it
/// in between. Exactly a key's value at a key's time. 0 for a curve with
/// no keys.
double SampleCurve(const Curve &curve, double time);

/// \p time brought into [0, length] by \p loop: Loop wraps (length itself
/// wraps to 0), Once clamps, PingPong reflects with period 2 * length. A
/// length that is not finite and above 0, or a time that is not finite,
/// gives 0.
double WrapTime(double time, double length, Loop loop);

/// How far the clip's time ran from \p from to \p to, both wrapped
/// times, as whole passes and a remainder, for root motion: with \p
/// wraps passes through the clip's end (negative: through its start),
/// the root moved by sample(to) - sample(from) + wraps * (sample(length)
/// - sample(0)). \p rawFrom and \p rawTo are the unwrapped times. Once
/// and PingPong never wrap (0).
int64_t CountWraps(double rawFrom, double rawTo, double length, Loop loop);

/// Blend weights of \p count samples placed at ascending \p points on a
/// line, for parameter \p param: 1 on the first sample at or below the
/// first point and on the last at or above the last, and in between the
/// two neighbours share the weight linearly. The weights sum to 1.
/// \p count 0 writes nothing.
void BlendWeights1D(const double *points, size_t count, double param,
                    double *weights);

/// Blend weights of \p count samples at 2D \p points (x0, y0, x1, y1,
/// ...) for parameter (\p x, \p y), over a triangulation given as
/// \p triangleCount index triples. Inside a triangle (edges included) the
/// weights are the barycentric coordinates of its three corners; outside
/// every triangle the parameter is moved to the nearest point on any
/// triangle edge and takes the two weights of that edge. The weights sum
/// to 1, none is negative, and they are 0 for every sample not involved.
/// Ties go to the lowest triangle, then the lowest edge. With no
/// triangle the nearest sample gets 1 (lowest index on a tie); with no
/// sample nothing is written. A triangle with no area is skipped.
void BlendWeights2D(const double *points, size_t count,
                    const uint32_t *triangles, size_t triangleCount, double x,
                    double y, double *weights);

/// A layer over a base with a weight per avar:
/// out[i] = base[i] + (layer[i] - base[i]) * mask[i] * weight.
/// \p mask null means 1 everywhere. \p out may be \p base or \p layer.
void ApplyAvarMask(const double *base, const double *layer, const double *mask,
                   double weight, size_t count, double *out);

/// One avar of RigExecInertialize: the offset between the pose before a
/// switch and the pose after it, decayed to zero.
struct InertialState {
    // The blend in progress: x(t) = x0 + v0 t + a0/2 t^2 + c t^3 + b t^4
    // + a t^5 for t in [0, duration), and 0 from duration on.
    double x0 = 0, v0 = 0, a0 = 0, c = 0, b = 0, a = 0;
    double t = 0;        // seconds into the blend
    double duration = 0; // 0: no blend in progress
    double startInput = 0; // the input the blend started on
    // The last two outputs, for the offset and velocity at a switch.
    double out1 = 0, out2 = 0;
    uint8_t outputs = 0; // how many of them are set, 0 to 2
};

/// Starts a blend on \p state at a switch: the input has just become
/// \p input and the pose should not jump. The offset is the last output
/// minus the new input, and its velocity the last output's (last two
/// outputs over \p dt; 0 with fewer than two outputs or a dt that is not
/// above 0). The curve is the quintic that starts at that offset and
/// velocity and reaches zero offset, velocity and acceleration at the
/// end; a velocity that would carry the offset further from zero is
/// dropped, the blend is shortened so the curve does not cross zero
/// (duration = min(duration, -5 x0 / v0)), and the starting acceleration
/// is chosen for zero jerk at the end and kept from pulling away from
/// zero. With no output yet, or a duration that is not above 0, there is
/// nothing to blend and the state holds no offset; nor is there for a
/// blend so short (about 1e-62 s) that its coefficients overflow.
void InertialStart(InertialState &state, double input, double duration,
                   double dt);

/// The blend's offset at its current time, exactly x0 at time 0 and
/// exactly 0 from its duration on.
double InertialOffset(const InertialState &state);

/// One evaluation: returns \p input plus the offset, records it as the
/// last output, and moves the blend on by \p dt (a dt that is not above 0
/// moves nothing). The evaluation of a switch calls InertialStart first:
/// its output is then the output before the switch, bit for bit (the sum
/// input + x0 could be one rounding away from it), so nothing jumps.
double InertialStep(InertialState &state, double input, double dt);

} // namespace brainRigOps

#endif
