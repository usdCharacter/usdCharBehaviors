// The blend op kernels against values written here: literals worked by
// hand, and where a sweep is needed, independent code (a direct
// evaluation of the definition, never a call into the kernel under test).
#include "brainRigOps/kernels.h"

#include "rigOpsTestSupport.h"

#include <cmath>
#include <limits>
#include <vector>

using namespace brainRigOps;

namespace {

Curve
MakeCurve(const std::vector<double> &times, const std::vector<double> &values,
          const std::vector<uint8_t> &interp)
{
    Curve c;
    c.times = times.data();
    c.values = values.data();
    c.interp = interp.empty() ? nullptr : interp.data();
    c.count = times.size();
    return c;
}

void
TestSampleCurve()
{
    const std::vector<double> times = {0, 1, 3, 4};
    const std::vector<double> values = {2, 4, 0, 10};
    // Linear.
    {
        const std::vector<uint8_t> interp(4, uint8_t(Interp::Linear));
        const Curve c = MakeCurve(times, values, interp);
        CHECK(SampleCurve(c, -5) == 2 && SampleCurve(c, 0) == 2);
        CHECK(SampleCurve(c, 0.25) == 2.5);
        CHECK(SampleCurve(c, 1) == 4);
        CHECK(SampleCurve(c, 2) == 2); // halfway from 4 to 0
        CHECK(SampleCurve(c, 3) == 0);
        CHECK(SampleCurve(c, 3.5) == 5);
        CHECK(SampleCurve(c, 4) == 10 && SampleCurve(c, 99) == 10);
        // No interp array means linear.
        const Curve plain = MakeCurve(times, values, {});
        CHECK(SampleCurve(plain, 2) == 2);
    }
    // Held: a key's value until the next key.
    {
        const std::vector<uint8_t> interp(4, uint8_t(Interp::Held));
        const Curve c = MakeCurve(times, values, interp);
        CHECK(SampleCurve(c, 0.999) == 2 && SampleCurve(c, 1) == 4);
        CHECK(SampleCurve(c, 2.999) == 4 && SampleCurve(c, 3) == 0);
        CHECK(SampleCurve(c, 3.999) == 0 && SampleCurve(c, 4) == 10);
    }
    // Mixed, per key.
    {
        const std::vector<uint8_t> interp = {uint8_t(Interp::Held),
                                             uint8_t(Interp::Linear),
                                             uint8_t(Interp::Held), 0};
        const Curve c = MakeCurve(times, values, interp);
        CHECK(SampleCurve(c, 0.5) == 2 && SampleCurve(c, 2) == 2 &&
              SampleCurve(c, 3.5) == 0);
    }
    // Cubic: through every key; on keys of a straight line it is the
    // line; and between keys it is the Catmull-Rom segment, here by its
    // textbook form for uniform keys:
    // 0.5 * (2 p1 + (p2 - p0) u + (2 p0 - 5 p1 + 4 p2 - p3) u^2
    //        + (3 p1 - p0 - 3 p2 + p3) u^3).
    {
        const std::vector<double> t = {0, 1, 2, 3};
        const std::vector<double> v = {1, 3, 2, 6};
        const std::vector<uint8_t> interp(4, uint8_t(Interp::Cubic));
        const Curve c = MakeCurve(t, v, interp);
        for (size_t k = 0; k < 4; ++k)
            CHECK(SampleCurve(c, t[k]) == v[k]);
        for (double u : {0.1, 0.25, 0.5, 0.9}) {
            const double p0 = 1, p1 = 3, p2 = 2, p3 = 6;
            const double want =
                0.5 * (2 * p1 + (p2 - p0) * u + (2 * p0 - 5 * p1 + 4 * p2 - p3) * u * u +
                       (3 * p1 - p0 - 3 * p2 + p3) * u * u * u);
            CHECK_NEAR(SampleCurve(c, 1 + u), want, 1e-12);
        }
        const std::vector<double> line = {0, 2, 4, 6};
        const Curve straight = MakeCurve(t, line, interp);
        for (double x : {0.3, 1.5, 2.9})
            CHECK_NEAR(SampleCurve(straight, x), 2 * x, 1e-12);
        // Smooth through a key: the slope just before and after key 1 is
        // the Catmull-Rom tangent (2 - 1) / 2 = 0.5.
        const double h = 1e-6;
        CHECK_NEAR((SampleCurve(c, 1 + h) - SampleCurve(c, 1)) / h, 0.5, 1e-4);
        CHECK_NEAR((SampleCurve(c, 1) - SampleCurve(c, 1 - h)) / h, 0.5, 1e-4);
    }
    // Uneven key spacing keeps the cubic through its keys and continuous.
    {
        const std::vector<uint8_t> interp(4, uint8_t(Interp::Cubic));
        const Curve c = MakeCurve(times, values, interp);
        for (size_t k = 0; k < 4; ++k)
            CHECK(SampleCurve(c, times[k]) == values[k]);
        CHECK_NEAR(SampleCurve(c, 3 - 1e-9), 0, 1e-6);
        CHECK_NEAR(SampleCurve(c, 1 + 1e-9), 4, 1e-6);
    }
    // One key, and none.
    {
        const std::vector<double> t = {2}, v = {7};
        const Curve one = MakeCurve(t, v, {});
        CHECK(SampleCurve(one, -1) == 7 && SampleCurve(one, 2) == 7 &&
              SampleCurve(one, 5) == 7);
        CHECK(SampleCurve(Curve(), 1) == 0);
    }
}

void
TestWrapTime()
{
    CHECK(WrapTime(0, 2, Loop::Loop) == 0);
    CHECK(WrapTime(1.5, 2, Loop::Loop) == 1.5);
    CHECK(WrapTime(2, 2, Loop::Loop) == 0);
    CHECK(WrapTime(2.5, 2, Loop::Loop) == 0.5);
    CHECK(WrapTime(7.25, 2, Loop::Loop) == 1.25);
    CHECK(WrapTime(-0.5, 2, Loop::Loop) == 1.5);
    CHECK(WrapTime(-4, 2, Loop::Loop) == 0);
    CHECK(WrapTime(-1, 2, Loop::Once) == 0 && WrapTime(1, 2, Loop::Once) == 1 &&
          WrapTime(2, 2, Loop::Once) == 2 && WrapTime(9, 2, Loop::Once) == 2);
    CHECK(WrapTime(0.5, 2, Loop::PingPong) == 0.5);
    CHECK(WrapTime(2, 2, Loop::PingPong) == 2);
    CHECK(WrapTime(2.5, 2, Loop::PingPong) == 1.5);
    CHECK(WrapTime(4, 2, Loop::PingPong) == 0);
    CHECK(WrapTime(5, 2, Loop::PingPong) == 1);
    CHECK(WrapTime(-0.5, 2, Loop::PingPong) == 0.5);
    // Always inside [0, length], whatever comes in.
    for (const Loop loop : {Loop::Loop, Loop::Once, Loop::PingPong})
        for (double t = -50; t < 50; t += 0.37) {
            const double w = WrapTime(t, 0.7, loop);
            CHECK(w >= 0 && w <= 0.7);
            if (loop == Loop::Loop)
                CHECK(w < 0.7);
        }
    CHECK(WrapTime(1, 0, Loop::Loop) == 0 && WrapTime(1, -1, Loop::Once) == 0);
    CHECK(WrapTime(std::nan(""), 2, Loop::Loop) == 0);

    CHECK(CountWraps(0.5, 1.5, 2, Loop::Loop) == 0);
    CHECK(CountWraps(1.5, 2.5, 2, Loop::Loop) == 1);
    CHECK(CountWraps(1.5, 6.5, 2, Loop::Loop) == 3);
    CHECK(CountWraps(2.5, 1.5, 2, Loop::Loop) == -1);
    CHECK(CountWraps(0.5, -0.5, 2, Loop::Loop) == -1);
    CHECK(CountWraps(1.5, 2.5, 2, Loop::Once) == 0);
    CHECK(CountWraps(1.5, 2.5, 2, Loop::PingPong) == 0);
    CHECK(CountWraps(1.5, 2.5, 0, Loop::Loop) == 0);
}

void
TestBlendWeights1D()
{
    const double points[] = {0, 1, 3};
    double w[3];
    const auto is = [&w](double a, double b, double c) {
        return w[0] == a && w[1] == b && w[2] == c;
    };
    BlendWeights1D(points, 3, -1, w);
    CHECK(is(1, 0, 0));
    BlendWeights1D(points, 3, 0, w);
    CHECK(is(1, 0, 0));
    BlendWeights1D(points, 3, 0.25, w);
    CHECK(is(0.75, 0.25, 0));
    BlendWeights1D(points, 3, 1, w);
    CHECK(is(0, 1, 0));
    BlendWeights1D(points, 3, 2.5, w);
    CHECK(is(0, 0.25, 0.75));
    BlendWeights1D(points, 3, 3, w);
    CHECK(is(0, 0, 1));
    BlendWeights1D(points, 3, 100, w);
    CHECK(is(0, 0, 1));
    // One sample takes everything; none writes nothing.
    double one = 5;
    BlendWeights1D(points, 1, 0.5, &one);
    CHECK(one == 1);
    one = 5;
    BlendWeights1D(points, 0, 0.5, &one);
    CHECK(one == 5);
    // The weights reproduce the parameter and sum to 1 across the range.
    for (double p = 0; p <= 3; p += 0.125) {
        BlendWeights1D(points, 3, p, w);
        CHECK_NEAR(w[0] + w[1] + w[2], 1, 1e-15);
        CHECK_NEAR(w[0] * 0 + w[1] * 1 + w[2] * 3, p, 1e-15);
        CHECK(w[0] >= 0 && w[1] >= 0 && w[2] >= 0);
    }
}

void
TestBlendWeights2D()
{
    // A unit square as two triangles over corners 0 (0,0), 1 (1,0),
    // 2 (1,1), 3 (0,1), and a fifth sample nothing uses.
    const double points[] = {0, 0, 1, 0, 1, 1, 0, 1, 5, 5};
    const uint32_t triangles[] = {0, 1, 2, 0, 2, 3};
    double w[5];
    const auto at = [&](double x, double y) {
        BlendWeights2D(points, 5, triangles, 2, x, y, w);
    };
    // Corners.
    at(0, 0);
    CHECK(w[0] == 1 && w[1] == 0 && w[2] == 0 && w[3] == 0 && w[4] == 0);
    at(1, 1);
    CHECK(w[2] == 1 && w[0] == 0);
    // Inside the first triangle: (0.5, 0.25) = 0.5 A + 0.25 B + 0.25 C.
    at(0.5, 0.25);
    CHECK_NEAR(w[0], 0.5, 1e-15);
    CHECK_NEAR(w[1], 0.25, 1e-15);
    CHECK_NEAR(w[2], 0.25, 1e-15);
    CHECK(w[3] == 0 && w[4] == 0);
    // Inside the second: (0.25, 0.75) = 0.25 A + 0.25 C + 0.5 D.
    at(0.25, 0.75);
    CHECK_NEAR(w[0], 0.25, 1e-15);
    CHECK_NEAR(w[2], 0.25, 1e-15);
    CHECK_NEAR(w[3], 0.5, 1e-15);
    CHECK(w[1] == 0);
    // On the shared diagonal both triangles agree; the first is taken.
    at(0.5, 0.5);
    CHECK_NEAR(w[0], 0.5, 1e-15);
    CHECK_NEAR(w[2], 0.5, 1e-15);
    CHECK(w[1] == 0 && w[3] == 0);
    // Outside: the nearest point of the hull. Below the bottom edge.
    at(0.25, -3);
    CHECK_NEAR(w[0], 0.75, 1e-15);
    CHECK_NEAR(w[1], 0.25, 1e-15);
    CHECK(w[2] == 0 && w[3] == 0);
    // Right of the right edge.
    at(9, 0.75);
    CHECK_NEAR(w[1], 0.25, 1e-15);
    CHECK_NEAR(w[2], 0.75, 1e-15);
    // Past a corner: that corner alone.
    at(-2, -2);
    CHECK(w[0] == 1 && w[1] == 0 && w[3] == 0);
    at(3, 4);
    CHECK(w[2] == 1);
    // Everywhere: weights sum to 1, none negative, and inside the square
    // they reproduce the parameter (a check against the definition, not
    // the kernel).
    for (double x = -1; x <= 2; x += 0.171)
        for (double y = -1; y <= 2; y += 0.193) {
            at(x, y);
            double sum = 0, px = 0, py = 0;
            for (int i = 0; i < 5; ++i) {
                CHECK(w[i] >= 0);
                sum += w[i];
                px += w[i] * points[2 * i];
                py += w[i] * points[2 * i + 1];
            }
            CHECK_NEAR(sum, 1, 1e-12);
            CHECK(w[4] == 0);
            const double cx = x < 0 ? 0 : x > 1 ? 1 : x;
            const double cy = y < 0 ? 0 : y > 1 ? 1 : y;
            // The blended point is the parameter clamped to the square.
            CHECK_NEAR(px, cx, 1e-12);
            CHECK_NEAR(py, cy, 1e-12);
        }
    // A flat triangle is skipped, and with no triangle left the nearest
    // sample takes everything.
    const uint32_t flat[] = {0, 1, 1};
    BlendWeights2D(points, 5, flat, 1, 0.9, 0.2, w);
    CHECK(w[1] == 1 && w[0] == 0);
    BlendWeights2D(points, 5, nullptr, 0, 4, 4.5, w);
    CHECK(w[4] == 1);
    // A triangle that indexes past the samples is skipped too.
    const uint32_t wild[] = {0, 1, 99};
    BlendWeights2D(points, 5, wild, 1, 0.1, 0.9, w);
    CHECK(w[3] == 1);
}

void
TestAvarMask()
{
    const double base[] = {1, 2, 3, 4};
    const double layer[] = {5, 2, -1, 10};
    const double mask[] = {1, 0.5, 0.25, 0};
    double out[4];
    ApplyAvarMask(base, layer, mask, 1, 4, out);
    CHECK(out[0] == 5 && out[1] == 2 && out[2] == 2 && out[3] == 4);
    ApplyAvarMask(base, layer, mask, 0.5, 4, out);
    CHECK(out[0] == 3 && out[2] == 2.5 && out[3] == 4);
    ApplyAvarMask(base, layer, nullptr, 1, 4, out);
    CHECK(out[0] == 5 && out[1] == 2 && out[2] == -1 && out[3] == 10);
    ApplyAvarMask(base, layer, nullptr, 0, 4, out);
    CHECK(out[0] == 1 && out[3] == 4);
    // In place over the base.
    double inPlace[] = {1, 2, 3, 4};
    ApplyAvarMask(inPlace, layer, mask, 1, 4, inPlace);
    CHECK(inPlace[0] == 5 && inPlace[2] == 2 && inPlace[3] == 4);
}

/// The quintic and its derivatives straight from the six coefficients.
struct Quintic {
    double x0, v0, a0, c, b, a;
    double X(double t) const
    {
        return x0 + v0 * t + a0 / 2 * t * t + c * t * t * t + b * t * t * t * t +
               a * t * t * t * t * t;
    }
    double V(double t) const
    {
        return v0 + a0 * t + 3 * c * t * t + 4 * b * t * t * t + 5 * a * t * t * t * t;
    }
    double A(double t) const
    {
        return a0 + 6 * c * t + 12 * b * t * t + 20 * a * t * t * t;
    }
};

void
TestInertialize()
{
    // The textbook case: an offset of 1 at rest, over 1 s, is
    // 1 - 10 t^3 + 15 t^4 - 6 t^5.
    {
        InertialState s;
        CHECK(InertialStep(s, 3.0, 0.1) == 3.0); // no blend: the input
        InertialStart(s, 2.0, 1.0, 0.1);         // the input drops by 1
        CHECK(s.x0 == 1 && s.v0 == 0 && s.a0 == 0 && s.duration == 1);
        CHECK_NEAR(s.c, -10, 1e-12);
        CHECK_NEAR(s.b, 15, 1e-12);
        CHECK_NEAR(s.a, -6, 1e-12);
        // The step of the switch gives the output before the switch.
        CHECK(InertialStep(s, 2.0, 0.5) == 3.0);
        // Halfway: offset 1 - 10/8 + 15/16 - 6/32 = 0.5.
        CHECK_NEAR(InertialStep(s, 2.0, 0.5), 2.5, 1e-12);
        // At the duration: the input itself, exactly, and the state is
        // clear.
        CHECK(InertialStep(s, 2.0, 0.5) == 2.0);
        CHECK(s.duration == 0 && s.x0 == 0 && InertialOffset(s) == 0);
        CHECK(InertialStep(s, 2.25, 0.5) == 2.25);
    }
    // The curve meets its conditions for offsets and velocities of every
    // sign: x(0) = x0 exactly, v(0) = v0, and x, v and a are 0 at the end;
    // it never crosses zero and never moves away from it.
    const double dt = 1.0 / 60;
    for (double before : {-2.0, -0.3, 0.4, 5.0})
        for (double velocity : {-9.0, -1.0, 0.0, 0.7, 6.0})
            for (double duration : {0.05, 0.2, 1.0}) {
                InertialState s;
                // Two outputs give the velocity: `before` after moving at
                // `velocity`.
                InertialStep(s, before - velocity * dt, dt);
                InertialStep(s, before, dt);
                const double input = 1.0;
                InertialStart(s, input, duration, dt);
                const double x0 = before - input;
                CHECK(s.x0 == x0);
                // A velocity away from zero offset is dropped.
                const bool away = (x0 > 0) == (velocity > 0) && velocity != 0;
                CHECK_NEAR(s.v0, away ? 0 : velocity, 1e-9);
                CHECK(s.duration > 0 && s.duration <= duration);
                const Quintic q = {s.x0, s.v0, s.a0, s.c, s.b, s.a};
                const double T = s.duration;
                const double scale = std::fabs(x0) + std::fabs(velocity) * T;
                CHECK(q.X(0) == x0);
                CHECK_NEAR(q.X(T), 0, 1e-9 * scale);
                CHECK_NEAR(q.V(T) * T, 0, 1e-8 * scale);
                CHECK_NEAR(q.A(T) * T * T, 0, 1e-7 * scale);
                double last = std::fabs(x0);
                for (int k = 1; k <= 200; ++k) {
                    const double x = q.X(T * k / 200);
                    // Same side of zero as the start, and closing in.
                    CHECK(x * x0 >= -1e-9 * scale);
                    CHECK(std::fabs(x) <= last + 1e-9 * scale);
                    last = std::fabs(x);
                }
                // Stepping follows the same curve and ends on the input.
                CHECK(InertialStep(s, input, dt) == before);
                double t = dt;
                while (s.duration > 0) {
                    const double want = input + q.X(t);
                    CHECK_NEAR(InertialStep(s, input, dt), t < T ? want : input,
                               1e-9 * scale);
                    t += dt;
                }
                CHECK(InertialStep(s, input, dt) == input);
            }
    // The input may keep moving under the blend: the offset rides on it.
    {
        InertialState s;
        InertialStep(s, 0, dt);
        InertialStep(s, 0, dt);
        InertialStart(s, 10, 0.5, dt);
        const Quintic q = {s.x0, s.v0, s.a0, s.c, s.b, s.a};
        CHECK(InertialStep(s, 10, dt) == 0);
        CHECK_NEAR(InertialStep(s, 11, dt), 11 + q.X(dt), 1e-12);
        CHECK_NEAR(InertialStep(s, 12.5, dt), 12.5 + q.X(2 * dt), 1e-12);
    }
    // Nothing to blend: no output yet, no offset, no duration.
    {
        InertialState s;
        InertialStart(s, 4, 1, dt);
        CHECK(s.duration == 0 && InertialStep(s, 4, dt) == 4);
        InertialStart(s, 4, 1, dt); // the same value: no offset
        CHECK(s.duration == 0);
        InertialStart(s, 9, 0, dt);
        CHECK(s.duration == 0 && InertialStep(s, 9, dt) == 9);
        InertialStart(s, 2, -1, dt);
        CHECK(s.duration == 0);
        // A second switch during a blend starts over from the current
        // output, with no jump.
        InertialStart(s, 5, 1, dt);
        const double a = InertialStep(s, 5, dt);
        const double b = InertialStep(s, 5, dt);
        InertialStart(s, -3, 1, dt);
        CHECK(InertialStep(s, -3, dt) == b);
        CHECK(a != b);
        // A dt of zero moves nothing.
        const double held = InertialOffset(s);
        InertialStep(s, -3, 0);
        CHECK(InertialOffset(s) == held);
    }
}

} // namespace

/// Edges found in review: an infinite time wraps to 0 rather than NaN,
/// and a blend too short for its coefficients makes no blend rather
/// than a NaN output.
void
TestKernelEdges()
{
    const double inf = std::numeric_limits<double>::infinity();
    CHECK(WrapTime(inf, 2, Loop::Loop) == 0);
    CHECK(WrapTime(-inf, 2, Loop::PingPong) == 0);
    CHECK(WrapTime(inf, 2, Loop::Once) == 0);
    CHECK(WrapTime(1, inf, Loop::Loop) == 0);
    {
        InertialState s;
        InertialStep(s, 0, 0.01);
        InertialStep(s, 0, 0.01);
        InertialStart(s, 1e-80, 1e-70, 0.01);
        const double out = InertialStep(s, 2e-80, 0.01);
        CHECK(std::isfinite(out));
    }
    {
        // A tiny offset moving fast: the duration shrinks to -5 x0 / v0.
        InertialState s;
        InertialStep(s, 1e-300, 0.01);
        InertialStep(s, 0, 0.01);
        InertialStart(s, -1e-300, 0.5, 0.01);
        for (int k = 0; k < 5; ++k)
            CHECK(std::isfinite(InertialStep(s, double(k) * 1e-301, 0.01)));
    }
}

int
main()
{
    TestSampleCurve();
    TestWrapTime();
    TestBlendWeights1D();
    TestBlendWeights2D();
    TestAvarMask();
    TestInertialize();
    TestKernelEdges();
    return rigOpsTest::Finish("brainRigOpsKernels");
}
