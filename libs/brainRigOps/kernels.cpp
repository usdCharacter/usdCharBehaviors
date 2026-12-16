#include "brainRigOps/kernels.h"

#include <cmath>

namespace brainRigOps {

namespace {

/// The Catmull-Rom tangent at key \p k: the slope between its
/// neighbours, or towards its one neighbour at an end of the curve.
double
Tangent(const Curve &c, size_t k)
{
    const size_t lo = k > 0 ? k - 1 : k;
    const size_t hi = k + 1 < c.count ? k + 1 : k;
    const double span = c.times[hi] - c.times[lo];
    return span > 0 ? (c.values[hi] - c.values[lo]) / span : 0.0;
}

double
Clamp01(double v)
{
    return v < 0 ? 0.0 : v > 1 ? 1.0 : v;
}

} // namespace

double
SampleCurve(const Curve &c, double time)
{
    if (!c.count)
        return 0;
    if (!(time > c.times[0]))
        return c.values[0];
    if (time >= c.times[c.count - 1])
        return c.values[c.count - 1];
    // The last key at or before `time`: times[k] <= time < times[k + 1].
    size_t lo = 0, hi = c.count - 1;
    while (hi - lo > 1) {
        const size_t mid = lo + (hi - lo) / 2;
        if (c.times[mid] <= time)
            lo = mid;
        else
            hi = mid;
    }
    const size_t k = lo;
    if (time == c.times[k])
        return c.values[k];
    const double span = c.times[k + 1] - c.times[k];
    const double u = (time - c.times[k]) / span;
    const double p0 = c.values[k], p1 = c.values[k + 1];
    switch (Interp(c.interp ? c.interp[k] : uint8_t(Interp::Linear))) {
    case Interp::Held:
        return p0;
    case Interp::Cubic: {
        const double m0 = Tangent(c, k) * span, m1 = Tangent(c, k + 1) * span;
        const double u2 = u * u, u3 = u2 * u;
        return (2 * u3 - 3 * u2 + 1) * p0 + (u3 - 2 * u2 + u) * m0 +
               (-2 * u3 + 3 * u2) * p1 + (u3 - u2) * m1;
    }
    default:
        return p0 + (p1 - p0) * u;
    }
}

double
WrapTime(double time, double length, Loop loop)
{
    if (!(length > 0) || !std::isfinite(time) || !std::isfinite(length))
        return 0;
    switch (loop) {
    case Loop::Once:
        return time < 0 ? 0.0 : time > length ? length : time;
    case Loop::PingPong: {
        const double period = 2 * length;
        double t = time - std::floor(time / period) * period;
        if (t < 0)
            t = 0;
        return t > length ? period - t : t;
    }
    default: {
        double t = time - std::floor(time / length) * length;
        // The subtraction may round to the length itself, or under 0.
        if (t >= length || t < 0)
            t = 0;
        return t;
    }
    }
}

int64_t
CountWraps(double rawFrom, double rawTo, double length, Loop loop)
{
    if (loop != Loop::Loop || !(length > 0) || !(rawFrom == rawFrom) ||
        !(rawTo == rawTo))
        return 0;
    const double passes = std::floor(rawTo / length) - std::floor(rawFrom / length);
    if (!(passes > -9e15 && passes < 9e15))
        return 0;
    return int64_t(passes);
}

void
BlendWeights1D(const double *points, size_t count, double param, double *weights)
{
    for (size_t i = 0; i < count; ++i)
        weights[i] = 0;
    if (!count)
        return;
    if (!(param > points[0])) {
        weights[0] = 1;
        return;
    }
    if (param >= points[count - 1]) {
        weights[count - 1] = 1;
        return;
    }
    size_t k = 0;
    while (k + 2 < count && points[k + 1] <= param)
        ++k;
    const double span = points[k + 1] - points[k];
    const double u = span > 0 ? Clamp01((param - points[k]) / span) : 0.0;
    weights[k] = 1 - u;
    weights[k + 1] = u;
}

void
BlendWeights2D(const double *points, size_t count, const uint32_t *triangles,
               size_t triangleCount, double x, double y, double *weights)
{
    for (size_t i = 0; i < count; ++i)
        weights[i] = 0;
    if (!count)
        return;
    bool haveEdge = false;
    double best = 0, bestU = 0;
    uint32_t bestA = 0, bestB = 0;
    for (size_t t = 0; t < triangleCount; ++t) {
        const uint32_t i[3] = {triangles[3 * t], triangles[3 * t + 1],
                               triangles[3 * t + 2]};
        if (i[0] >= count || i[1] >= count || i[2] >= count)
            continue;
        const double ax = points[2 * i[0]], ay = points[2 * i[0] + 1];
        const double bx = points[2 * i[1]], by = points[2 * i[1] + 1];
        const double cx = points[2 * i[2]], cy = points[2 * i[2] + 1];
        const double area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
        if (area == 0 || !(area == area))
            continue;
        // Barycentric coordinates, as signed sub-areas over the area.
        const double wa = ((bx - x) * (cy - y) - (cx - x) * (by - y)) / area;
        const double wb = ((cx - x) * (ay - y) - (ax - x) * (cy - y)) / area;
        const double wc = 1 - wa - wb;
        if (wa >= 0 && wb >= 0 && wc >= 0) {
            weights[i[0]] = wa;
            weights[i[1]] = wb;
            weights[i[2]] = wc;
            return;
        }
        // Outside: its three edges are candidates for the nearest point.
        for (int e = 0; e < 3; ++e) {
            const uint32_t p = i[e], q = i[(e + 1) % 3];
            const double px = points[2 * p], py = points[2 * p + 1];
            const double dx = points[2 * q] - px, dy = points[2 * q + 1] - py;
            const double length2 = dx * dx + dy * dy;
            const double u =
                length2 > 0 ? Clamp01(((x - px) * dx + (y - py) * dy) / length2)
                            : 0.0;
            const double ex = px + dx * u - x, ey = py + dy * u - y;
            const double distance2 = ex * ex + ey * ey;
            if (!haveEdge || distance2 < best) {
                haveEdge = true;
                best = distance2;
                bestU = u;
                bestA = p;
                bestB = q;
            }
        }
    }
    if (haveEdge) {
        weights[bestA] = 1 - bestU;
        weights[bestB] += bestU; // one sample when the edge has no length
        return;
    }
    // No usable triangle: the nearest sample.
    size_t nearest = 0;
    double nearest2 = 0;
    for (size_t i = 0; i < count; ++i) {
        const double dx = points[2 * i] - x, dy = points[2 * i + 1] - y;
        const double d2 = dx * dx + dy * dy;
        if (i == 0 || d2 < nearest2) {
            nearest = i;
            nearest2 = d2;
        }
    }
    weights[nearest] = 1;
}

void
ApplyAvarMask(const double *base, const double *layer, const double *mask,
              double weight, size_t count, double *out)
{
    for (size_t i = 0; i < count; ++i) {
        const double w = (mask ? mask[i] : 1.0) * weight;
        out[i] = base[i] + (layer[i] - base[i]) * w;
    }
}

void
InertialStart(InertialState &s, double input, double duration, double dt)
{
    const uint8_t outputs = s.outputs;
    const double out1 = s.out1, out2 = s.out2;
    s = InertialState();
    s.outputs = outputs;
    s.out1 = out1;
    s.out2 = out2;
    if (!outputs || !(duration > 0) || !(input == input))
        return;
    double x0 = out1 - input;
    double v0 = outputs >= 2 && dt > 0 ? (out1 - out2) / dt : 0.0;
    if (x0 == 0 || !(x0 == x0))
        return;
    // Solved for a positive offset; the sign is put back at the end.
    const double sign = x0 < 0 ? -1.0 : 1.0;
    x0 *= sign;
    v0 *= sign;
    if (v0 > 0)
        v0 = 0; // never start by moving further from the target
    double t1 = duration;
    if (v0 < 0) {
        const double limit = -5 * x0 / v0;
        if (limit < t1)
            t1 = limit;
    }
    const double t2 = t1 * t1, t3 = t2 * t1, t4 = t3 * t1, t5 = t4 * t1;
    double a0 = (-8 * v0 * t1 - 20 * x0) / t2;
    if (a0 < 0)
        a0 = 0;
    const double a = -(a0 * t2 + 6 * v0 * t1 + 12 * x0) / (2 * t5);
    const double b = (3 * a0 * t2 + 16 * v0 * t1 + 30 * x0) / (2 * t4);
    const double c = -(3 * a0 * t2 + 12 * v0 * t1 + 20 * x0) / (2 * t3);
    // A blend so short that its powers underflow (t1 near 1e-62 s and
    // under) has coefficients that are not finite, and an offset of
    // 0 * inf = NaN at t = 0: there is no blend that short to make.
    if (!(std::isfinite(a) && std::isfinite(b) && std::isfinite(c) &&
          std::isfinite(a0) && t5 > 0))
        return;
    s.x0 = sign * x0;
    s.v0 = sign * v0;
    s.a0 = sign * a0;
    s.a = sign * a;
    s.b = sign * b;
    s.c = sign * c;
    s.duration = t1;
    s.t = 0;
    s.startInput = input;
}

double
InertialOffset(const InertialState &s)
{
    if (!(s.duration > 0) || s.t >= s.duration)
        return 0;
    const double t = s.t;
    // Horner, from the highest power down; exactly x0 at t = 0.
    return s.x0 + t * (s.v0 + t * (s.a0 / 2 + t * (s.c + t * (s.b + t * s.a))));
}

double
InertialStep(InertialState &s, double input, double dt)
{
    // At the start of a blend, on the input it started on, the output is
    // the last output itself.
    const double out = s.duration > 0 && s.t == 0 && input == s.startInput
                           ? s.out1
                           : input + InertialOffset(s);
    s.out2 = s.out1;
    s.out1 = out;
    if (s.outputs < 2)
        ++s.outputs;
    if (s.duration > 0 && dt > 0) {
        s.t += dt;
        if (s.t >= s.duration) {
            // Done: nothing of the blend is kept.
            const uint8_t outputs = s.outputs;
            const double out1 = s.out1, out2 = s.out2;
            s = InertialState();
            s.outputs = outputs;
            s.out1 = out1;
            s.out2 = out2;
        }
    }
    return out;
}

} // namespace brainRigOps
