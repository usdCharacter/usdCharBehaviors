#include "brainOps/ops.h"

#include <cmath>
#include <cstring>
#include <deque>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>

namespace brain {
namespace {

struct Registry;
void AddBuiltins(Registry &r);

/// The process-wide table. Registration takes the mutex exclusively and
/// lookups take it shared; an OpInfo never moves once added, so a pointer
/// a lookup returned stays good without the lock.
struct Registry {
    std::shared_mutex mutex;
    std::deque<OpInfo> ops; // stable addresses
    std::deque<std::string> names;
    std::unordered_map<std::string, size_t> byName;

    Registry() { AddBuiltins(*this); }

    /// The caller holds the mutex exclusively, or is the constructor.
    bool Add(const OpInfo &info)
    {
        if (!info.name || !*info.name || !info.kernel ||
            info.inputCount > kOpMaxInputs || info.outputCount > kOpMaxOutputs ||
            info.outputCount == 0 || (info.breaksCycle && !info.emit) ||
            (info.breaksCycle && info.stateWords == 0))
            return false;
        if (byName.count(info.name))
            return false;
        names.emplace_back(info.name);
        OpInfo copy = info;
        copy.name = names.back().c_str();
        ops.push_back(copy);
        byName.emplace(names.back(), ops.size() - 1);
        return true;
    }
};

/// Built once, with the built-in ops in it, by whichever thread gets
/// here first; the language makes the others wait.
Registry &
Reg()
{
    static Registry r;
    return r;
}

using VT = ValueType;

OpInfo
Make(const char *name, std::initializer_list<VT> in,
     std::initializer_list<VT> out, OpKernel kernel, uint8_t stateWords = 0)
{
    static const char *const inNames[kOpMaxInputs] = {"a", "b", "c", "d"};
    OpInfo o;
    o.name = name;
    o.inputCount = uint8_t(in.size());
    int i = 0;
    for (VT t : in) {
        o.inputTypes[i] = t;
        o.inputDefaults[i] = Value::Zero(t);
        o.inputNames[i] = inNames[i];
        ++i;
    }
    o.outputCount = uint8_t(out.size());
    i = 0;
    for (VT t : out) {
        o.outputTypes[i] = t;
        o.outputNames[i] = i == 0 ? "result" : "result2";
        ++i;
    }
    o.stateWords = stateWords;
    o.kernel = kernel;
    return o;
}

Value F(float v) { return Value::Float(v); }
Value B(bool v) { return Value::Bool(v); }

uint32_t FloatBits(float v) { uint32_t u; std::memcpy(&u, &v, 4); return u; }
float BitsFloat(uint32_t u) { float v; std::memcpy(&v, &u, 4); return v; }

// --- math (float) ---
void Add(const OpContext &, const Value *in, Value *out) { out[0] = F(in[0].f[0] + in[1].f[0]); }
void Sub(const OpContext &, const Value *in, Value *out) { out[0] = F(in[0].f[0] - in[1].f[0]); }
void Mul(const OpContext &, const Value *in, Value *out) { out[0] = F(in[0].f[0] * in[1].f[0]); }
void Div(const OpContext &, const Value *in, Value *out) { out[0] = F(in[1].f[0] != 0 ? in[0].f[0] / in[1].f[0] : 0.0f); }
void Min(const OpContext &, const Value *in, Value *out) { out[0] = F(in[0].f[0] < in[1].f[0] ? in[0].f[0] : in[1].f[0]); }
void Max(const OpContext &, const Value *in, Value *out) { out[0] = F(in[0].f[0] > in[1].f[0] ? in[0].f[0] : in[1].f[0]); }
void Abs(const OpContext &, const Value *in, Value *out) { out[0] = F(in[0].f[0] < 0 ? -in[0].f[0] : in[0].f[0]); }
void Neg(const OpContext &, const Value *in, Value *out) { out[0] = F(-in[0].f[0]); }
void Clamp(const OpContext &, const Value *in, Value *out)
{
    float v = in[0].f[0];
    if (v < in[1].f[0]) v = in[1].f[0];
    if (v > in[2].f[0]) v = in[2].f[0];
    out[0] = F(v);
}
void Lerp(const OpContext &, const Value *in, Value *out) { out[0] = F(in[0].f[0] + (in[1].f[0] - in[0].f[0]) * in[2].f[0]); }
void Select(const OpContext &, const Value *in, Value *out) { out[0] = F(in[0].i ? in[1].f[0] : in[2].f[0]); }

// --- trigonometry ---
// Radians. Computed in double with + - * / and floor only, then rounded
// once to float: IEEE 754 rounds each of those exactly, so with FMA
// contraction off (brain_apply_flags) every platform gives the same bits,
// which std::sin and std::atan2 do not promise.
constexpr double kPi = 3.14159265358979311600e+00;
constexpr double kHalfPi = 1.57079632679489655800e+00;
// pi / 2 in two parts (Cody-Waite, fdlibm's pio2_1 and pio2_1t):
// kHalfPi1 has 33 significant bits, so k * kHalfPi1 is exact for
// |k| < 2^20 (|x| up to about 1.6e6); past that the result stays
// deterministic but loses accuracy.
constexpr double kHalfPi1 = 1.57079632673412561417e+00;
constexpr double kHalfPi2 = 6.07710050650619224932e-11;

// sin and cos of r in [-pi/4, pi/4]: Taylor series to the r^17 and r^18
// terms, whose remainders are below double's precision there.
double SinPoly(double r)
{
    const double r2 = r * r;
    double p = 1.0 / 355687428096000.0;   // 1/17!
    p = p * r2 - 1.0 / 1307674368000.0;   // 1/15!
    p = p * r2 + 1.0 / 6227020800.0;      // 1/13!
    p = p * r2 - 1.0 / 39916800.0;        // 1/11!
    p = p * r2 + 1.0 / 362880.0;          // 1/9!
    p = p * r2 - 1.0 / 5040.0;            // 1/7!
    p = p * r2 + 1.0 / 120.0;             // 1/5!
    p = p * r2 - 1.0 / 6.0;               // 1/3!
    return r + r * r2 * p;
}
double CosPoly(double r)
{
    const double r2 = r * r;
    double p = -1.0 / 6402373705728000.0; // 1/18!
    p = p * r2 + 1.0 / 20922789888000.0;  // 1/16!
    p = p * r2 - 1.0 / 87178291200.0;     // 1/14!
    p = p * r2 + 1.0 / 479001600.0;       // 1/12!
    p = p * r2 - 1.0 / 3628800.0;         // 1/10!
    p = p * r2 + 1.0 / 40320.0;           // 1/8!
    p = p * r2 - 1.0 / 720.0;             // 1/6!
    p = p * r2 + 1.0 / 24.0;              // 1/4!
    return 1.0 - 0.5 * r2 + r2 * r2 * p;
}
// x = r + q * pi / 2 with r in about [-pi/4, pi/4]; q in 0..3.
double ReduceQuadrant(double x, int *q)
{
    const double k = std::floor(x / kHalfPi + 0.5);
    const double r = (x - k * kHalfPi1) - k * kHalfPi2;
    const double m = k - 4.0 * std::floor(k / 4.0); // 0, 1, 2 or 3
    *q = int(m);
    return r;
}
double DetSin(double x)
{
    int q = 0;
    const double r = ReduceQuadrant(x, &q);
    switch (q) {
    case 0: return SinPoly(r);
    case 1: return CosPoly(r);
    case 2: return -SinPoly(r);
    default: return -CosPoly(r);
    }
}
double DetCos(double x)
{
    int q = 0;
    const double r = ReduceQuadrant(x, &q);
    switch (q) {
    case 0: return CosPoly(r);
    case 1: return -SinPoly(r);
    case 2: return -CosPoly(r);
    default: return SinPoly(r);
    }
}
// atan of t in [0, 1]: t above tan(pi/8) moves to (t - 1) / (t + 1) about
// pi/4, then one half-angle step, atan(u) = 2 atan(u / (1 + sqrt(1 + u^2)))
// (sqrt is correctly rounded), leaves |v| <= 0.2 for a series to v^25.
double AtanUnit(double t)
{
    double base = 0;
    if (t > 0.41421356237309503) {
        base = kPi / 4;
        t = (t - 1.0) / (t + 1.0);
    }
    const double v = t / (1.0 + std::sqrt(1.0 + t * t));
    const double v2 = v * v;
    double p = 1.0 / 25.0;
    for (int n = 23; n >= 1; n -= 2)
        p = (n % 4 == 1 ? 1.0 / n : -1.0 / n) + v2 * p;
    return base + 2.0 * v * p;
}
double DetAtan2(double y, double x)
{
    if (y != y || x != x)
        return y + x; // NaN
    const double ay = y < 0 ? -y : y;
    const double ax = x < 0 ? -x : x;
    if (ay == 0 && ax == 0)
        return 0; // atan2(+-0, +-0) is taken as 0 here, signs ignored
    double a;
    if (ay <= ax) {
        a = ax == ay ? kPi / 4 : AtanUnit(ay / ax); // inf / inf
        if (ax == INFINITY && ay != INFINITY) a = 0;
    } else {
        a = kHalfPi - (ay == INFINITY && ax != INFINITY ? 0 : AtanUnit(ax / ay));
    }
    if (x < 0) a = kPi - a;
    return y < 0 ? -a : a;
}
void Sin(const OpContext &, const Value *in, Value *out) { out[0] = F(float(DetSin(double(in[0].f[0])))); }
void Cos(const OpContext &, const Value *in, Value *out) { out[0] = F(float(DetCos(double(in[0].f[0])))); }
void Atan2(const OpContext &, const Value *in, Value *out) { out[0] = F(float(DetAtan2(double(in[0].f[0]), double(in[1].f[0])))); }
// a moved into [min, max) by whole periods of (max - min); a when the
// range is empty or not finite.
void Wrap(const OpContext &, const Value *in, Value *out)
{
    const double a = in[0].f[0], lo = in[1].f[0], hi = in[2].f[0];
    const double span = hi - lo;
    if (!(span > 0) || span == INFINITY || a - a != 0) {
        out[0] = F(in[0].f[0]);
        return;
    }
    double w = a - std::floor((a - lo) / span) * span;
    float r = float(w);
    // Rounding to float can land on max itself; that is min's turn.
    if (r >= in[2].f[0]) r = in[1].f[0];
    if (r < in[1].f[0]) r = in[1].f[0];
    out[0] = F(r);
}

// --- rotation ---
// The orientation an angular velocity turns something to: input a is the
// velocity in radians per second about the parent's x, y and z axes, and
// each tick turns the orientation by a * dt about those fixed axes. The
// orientation lives in the state as a unit quaternion (x, y, z, w; all
// zero at reset reads as no rotation). The output is that orientation as
// rigExec control Euler degrees (rx, ry, rz) in the controls' default XYZ
// order, so R = Rz(rz) Ry(ry) Rx(rx) for column vectors. Near ry = +-90
// the split is ambiguous, and rz is taken as 0. Uses the same + - * /,
// floor and sqrt arithmetic as math.sin, so it stays deterministic.
void RotationIntegrate(const OpContext &ctx, const Value *in, Value *out)
{
    double qx = BitsFloat(ctx.state[0]), qy = BitsFloat(ctx.state[1]);
    double qz = BitsFloat(ctx.state[2]), qw = BitsFloat(ctx.state[3]);
    if (qx == 0 && qy == 0 && qz == 0 && qw == 0)
        qw = 1;
    const double dt = ctx.dt;
    const double wx = double(in[0].f[0]) * dt, wy = double(in[0].f[1]) * dt;
    const double wz = double(in[0].f[2]) * dt;
    const double angle = std::sqrt(wx * wx + wy * wy + wz * wz);
    if (angle > 0 && angle - angle == 0) {
        // dq = (axis sin(angle / 2), cos(angle / 2)); q = dq q turns the
        // current orientation about the parent's axes.
        const double s = DetSin(angle * 0.5) / angle;
        const double dx = wx * s, dy = wy * s, dz = wz * s;
        const double dw = DetCos(angle * 0.5);
        const double nx = dw * qx + dx * qw + dy * qz - dz * qy;
        const double ny = dw * qy - dx * qz + dy * qw + dz * qx;
        const double nz = dw * qz + dx * qy - dy * qx + dz * qw;
        const double nw = dw * qw - dx * qx - dy * qy - dz * qz;
        qx = nx; qy = ny; qz = nz; qw = nw;
    }
    const double len = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
    if (len > 0) {
        qx /= len; qy /= len; qz /= len; qw /= len;
    } else {
        qx = qy = qz = 0; qw = 1;
    }
    ctx.state[0] = FloatBits(float(qx));
    ctx.state[1] = FloatBits(float(qy));
    ctx.state[2] = FloatBits(float(qz));
    ctx.state[3] = FloatBits(float(qw));

    // The rotation matrix entries the split needs.
    const double r00 = 1 - 2 * (qy * qy + qz * qz);
    const double r10 = 2 * (qx * qy + qw * qz);
    const double r20 = 2 * (qx * qz - qw * qy);
    const double r21 = 2 * (qy * qz + qw * qx);
    const double r22 = 1 - 2 * (qx * qx + qy * qy);
    const double r11 = 1 - 2 * (qx * qx + qz * qz);
    const double r12 = 2 * (qy * qz - qw * qx);
    double sb = -r20;
    if (sb > 1) sb = 1;
    if (sb < -1) sb = -1;
    const double cb = std::sqrt(1 - sb * sb);
    const double ry = DetAtan2(sb, cb);
    double rx, rz;
    if (cb < 1e-6) {
        // Gimbal lock: only rx -+ rz is defined; put it all in rx.
        rx = DetAtan2(-r12, r11);
        rz = 0;
    } else {
        rx = DetAtan2(r21, r22);
        rz = DetAtan2(r10, r00);
    }
    const double deg = 180.0 / kPi;
    out[0] = Value::Float3(float(rx * deg), float(ry * deg), float(rz * deg));
}

// --- vectors ---
// sqrt is correctly rounded under IEEE 754, so these stay bit-exact.
void Length2(const OpContext &, const Value *in, Value *out) { out[0] = F(std::sqrt(in[0].f[0] * in[0].f[0] + in[0].f[1] * in[0].f[1])); }
void Length3(const OpContext &, const Value *in, Value *out) { out[0] = F(std::sqrt(in[0].f[0] * in[0].f[0] + in[0].f[1] * in[0].f[1] + in[0].f[2] * in[0].f[2])); }
void Make2(const OpContext &, const Value *in, Value *out) { out[0] = Value::Float2(in[0].f[0], in[1].f[0]); }
void Make3(const OpContext &, const Value *in, Value *out) { out[0] = Value::Float3(in[0].f[0], in[1].f[0], in[2].f[0]); }
void Break2(const OpContext &, const Value *in, Value *out) { out[0] = F(in[0].f[0]); out[1] = F(in[0].f[1]); }
void Break3(const OpContext &, const Value *in, Value *out) { out[0] = F(in[0].f[0]); out[1] = F(in[0].f[1]); out[2] = F(in[0].f[2]); }
void Scale2(const OpContext &, const Value *in, Value *out) { out[0] = Value::Float2(in[0].f[0] * in[1].f[0], in[0].f[1] * in[1].f[0]); }
void Scale3(const OpContext &, const Value *in, Value *out) { out[0] = Value::Float3(in[0].f[0] * in[1].f[0], in[0].f[1] * in[1].f[0], in[0].f[2] * in[1].f[0]); }
void Add3(const OpContext &, const Value *in, Value *out) { out[0] = Value::Float3(in[0].f[0] + in[1].f[0], in[0].f[1] + in[1].f[1], in[0].f[2] + in[1].f[2]); }

// --- compare (float) ---
void Less(const OpContext &, const Value *in, Value *out) { out[0] = B(in[0].f[0] < in[1].f[0]); }
void LessEq(const OpContext &, const Value *in, Value *out) { out[0] = B(in[0].f[0] <= in[1].f[0]); }
void Greater(const OpContext &, const Value *in, Value *out) { out[0] = B(in[0].f[0] > in[1].f[0]); }
void GreaterEq(const OpContext &, const Value *in, Value *out) { out[0] = B(in[0].f[0] >= in[1].f[0]); }
void Equal(const OpContext &, const Value *in, Value *out) { out[0] = B(in[0].f[0] == in[1].f[0]); }
void NotEqual(const OpContext &, const Value *in, Value *out) { out[0] = B(in[0].f[0] != in[1].f[0]); }

// --- bool ---
void And(const OpContext &, const Value *in, Value *out) { out[0] = B(in[0].i && in[1].i); }
void Or(const OpContext &, const Value *in, Value *out) { out[0] = B(in[0].i || in[1].i); }
void Xor(const OpContext &, const Value *in, Value *out) { out[0] = B((in[0].i != 0) != (in[1].i != 0)); }
void Not(const OpContext &, const Value *in, Value *out) { out[0] = B(!in[0].i); }
void FromEvent(const OpContext &, const Value *in, Value *out) { out[0] = B(in[0].i != 0); }

// --- stateful ---
// Seconds input a has been true, counted in ticks; 0 while false. The
// count stops at UINT32_MAX instead of wrapping to 0.
void Timer(const OpContext &ctx, const Value *in, Value *out)
{
    if (!in[0].i)
        ctx.state[0] = 0;
    else if (ctx.state[0] != 0xffffffffu)
        ++ctx.state[0];
    out[0] = F(float(ctx.state[0]) * ctx.dt);
}
// True for one tick when a goes false to true.
void Rising(const OpContext &ctx, const Value *in, Value *out)
{
    out[0] = B(in[0].i && !ctx.state[0]);
    ctx.state[0] = in[0].i != 0;
}
void Falling(const OpContext &ctx, const Value *in, Value *out)
{
    out[0] = B(!in[0].i && ctx.state[0]);
    ctx.state[0] = in[0].i != 0;
}
// a sets, b resets; reset wins.
void Latch(const OpContext &ctx, const Value *in, Value *out)
{
    if (in[1].i) ctx.state[0] = 0;
    else if (in[0].i) ctx.state[0] = 1;
    out[0] = B(ctx.state[0]);
}
// One-tick delays: emit publishes last tick's input, kernel stores this one.
void DelayBoolEmit(const OpContext &ctx, const Value *, Value *out) { out[0] = B(ctx.state[0]); }
void DelayBoolStore(const OpContext &ctx, const Value *in, Value *) { ctx.state[0] = in[0].i != 0; }
void DelayFloatEmit(const OpContext &ctx, const Value *, Value *out) { out[0] = F(BitsFloat(ctx.state[0])); }
void DelayFloatStore(const OpContext &ctx, const Value *in, Value *) { ctx.state[0] = FloatBits(in[0].f[0]); }

// --- seeded random ---
void RandomUniform(const OpContext &ctx, const Value *in, Value *out)
{
    const float u = RandomUnit(ctx.seed, ctx.tick, ctx.node, 0);
    out[0] = F(in[0].f[0] + (in[1].f[0] - in[0].f[0]) * u);
}
void RandomChance(const OpContext &ctx, const Value *in, Value *out)
{
    out[0] = B(RandomUnit(ctx.seed, ctx.tick, ctx.node, 0) < in[0].f[0]);
}

// --- slot metadata ---
// True when input a was written at most b seconds ago. A slot never
// written (age UINT64_MAX) is not fresh, whatever b is.
template <VT T> void Fresh(const OpContext &ctx, const Value *in, Value *out)
{
    const uint64_t age = ctx.inputAge[0];
    out[0] = B(age != UINT64_MAX && float(age) * ctx.dt <= in[1].f[0]);
}
// True when input a's confidence is at least b.
template <VT T> void Confident(const OpContext &ctx, const Value *in, Value *out)
{
    out[0] = B(ctx.inputConfidence[0] >= in[1].f[0]);
}

} // namespace

float
RandomUnit(uint64_t seed, uint64_t tick, uint32_t node, uint32_t stream)
{
    // splitmix64 over a mixed counter; the top 24 bits make the float.
    uint64_t z = seed ^ (tick * 0x9e3779b97f4a7c15ull) ^
                 (uint64_t(node) << 32 | stream) * 0xbf58476d1ce4e5b9ull;
    z += 0x9e3779b97f4a7c15ull;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    z ^= z >> 31;
    return float(z >> 40) * (1.0f / 16777216.0f);
}

bool
RegisterOp(const OpInfo &info)
{
    Registry &r = Reg();
    std::unique_lock<std::shared_mutex> lock(r.mutex);
    return r.Add(info);
}

void
RegisterBuiltinOps()
{
    Reg();
}

namespace {

void
AddBuiltins(Registry &r)
{
    const VT f = VT::Float, b = VT::Bool, f2 = VT::Float2, f3 = VT::Float3;

    r.Add(Make("math.add", {f, f}, {f}, Add));
    r.Add(Make("math.sub", {f, f}, {f}, Sub));
    r.Add(Make("math.mul", {f, f}, {f}, Mul));
    r.Add(Make("math.div", {f, f}, {f}, Div));
    r.Add(Make("math.min", {f, f}, {f}, Min));
    r.Add(Make("math.max", {f, f}, {f}, Max));
    r.Add(Make("math.abs", {f}, {f}, Abs));
    r.Add(Make("math.neg", {f}, {f}, Neg));
    {
        OpInfo o = Make("math.clamp", {f, f, f}, {f}, Clamp);
        o.inputNames[1] = "min"; o.inputNames[2] = "max";
        o.inputDefaults[2] = F(1);
        r.Add(o);
    }
    {
        OpInfo o = Make("math.lerp", {f, f, f}, {f}, Lerp);
        o.inputNames[2] = "t";
        r.Add(o);
    }
    {
        OpInfo o = Make("math.select", {b, f, f}, {f}, Select);
        o.inputNames[0] = "condition"; o.inputNames[1] = "a"; o.inputNames[2] = "b";
        r.Add(o);
    }
    r.Add(Make("vec.length2", {f2}, {f}, Length2));
    r.Add(Make("vec.length3", {f3}, {f}, Length3));
    {
        OpInfo o = Make("vec.make2", {f, f}, {f2}, Make2);
        o.inputNames[0] = "x"; o.inputNames[1] = "y";
        r.Add(o);
    }
    {
        OpInfo o = Make("vec.make3", {f, f, f}, {f3}, Make3);
        o.inputNames[0] = "x"; o.inputNames[1] = "y"; o.inputNames[2] = "z";
        r.Add(o);
    }
    {
        OpInfo o = Make("vec.break2", {f2}, {f, f}, Break2);
        o.outputNames[0] = "x"; o.outputNames[1] = "y";
        r.Add(o);
    }
    {
        OpInfo o = Make("vec.break3", {f3}, {f, f, f}, Break3);
        o.outputNames[0] = "x"; o.outputNames[1] = "y"; o.outputNames[2] = "z";
        r.Add(o);
    }
    r.Add(Make("vec.scale2", {f2, f}, {f2}, Scale2));
    r.Add(Make("vec.scale3", {f3, f}, {f3}, Scale3));
    r.Add(Make("vec.add3", {f3, f3}, {f3}, Add3));

    r.Add(Make("compare.less", {f, f}, {b}, Less));
    r.Add(Make("compare.lessEqual", {f, f}, {b}, LessEq));
    r.Add(Make("compare.greater", {f, f}, {b}, Greater));
    r.Add(Make("compare.greaterEqual", {f, f}, {b}, GreaterEq));
    r.Add(Make("compare.equal", {f, f}, {b}, Equal));
    r.Add(Make("compare.notEqual", {f, f}, {b}, NotEqual));

    r.Add(Make("bool.and", {b, b}, {b}, And));
    r.Add(Make("bool.or", {b, b}, {b}, Or));
    r.Add(Make("bool.xor", {b, b}, {b}, Xor));
    r.Add(Make("bool.not", {b}, {b}, Not));
    r.Add(Make("bool.fromEvent", {VT::Event}, {b}, FromEvent));

    r.Add(Make("timer.elapsed", {b}, {f}, Timer, 1));
    r.Add(Make("edge.rising", {b}, {b}, Rising, 1));
    r.Add(Make("edge.falling", {b}, {b}, Falling, 1));
    {
        OpInfo o = Make("bool.latch", {b, b}, {b}, Latch, 1);
        o.inputNames[0] = "set"; o.inputNames[1] = "reset";
        r.Add(o);
    }
    {
        OpInfo o = Make("delay.bool", {b}, {b}, DelayBoolStore, 1);
        o.breaksCycle = true; o.emit = DelayBoolEmit;
        r.Add(o);
    }
    {
        OpInfo o = Make("delay.float", {f}, {f}, DelayFloatStore, 1);
        o.breaksCycle = true; o.emit = DelayFloatEmit;
        r.Add(o);
    }
    {
        OpInfo o = Make("random.uniform", {f, f}, {f}, RandomUniform);
        o.inputNames[0] = "min"; o.inputNames[1] = "max";
        o.inputDefaults[1] = F(1);
        r.Add(o);
    }
    {
        OpInfo o = Make("random.chance", {f}, {b}, RandomChance);
        o.inputNames[0] = "probability";
        r.Add(o);
    }
    struct { const char *suffix; VT t; } metaTypes[] = {
        {"bool", b}, {"float", f}, {"float2", f2}, {"float3", f3}};
    for (const auto &m : metaTypes) {
        // Add copies the name.
        const std::string fresh = std::string("fresh.") + m.suffix;
        OpInfo o = Make(fresh.c_str(), {m.t, f}, {b}, Fresh<VT::Bool>);
        o.inputNames[0] = "value"; o.inputNames[1] = "maxAge";
        r.Add(o);
        const std::string confident = std::string("confident.") + m.suffix;
        OpInfo c = Make(confident.c_str(), {m.t, f}, {b}, Confident<VT::Bool>);
        c.inputNames[0] = "value"; c.inputNames[1] = "min";
        r.Add(c);
    }
    // Added after the first 47: appended, so the ops before keep their
    // registration order.
    r.Add(Make("math.sin", {f}, {f}, Sin));
    r.Add(Make("math.cos", {f}, {f}, Cos));
    {
        OpInfo o = Make("math.atan2", {f, f}, {f}, Atan2);
        o.inputNames[0] = "y"; o.inputNames[1] = "x";
        r.Add(o);
    }
    {
        OpInfo o = Make("math.wrap", {f, f, f}, {f}, Wrap);
        o.inputNames[1] = "min"; o.inputNames[2] = "max";
        o.inputDefaults[2] = F(1);
        r.Add(o);
    }
    {
        OpInfo o = Make("rotation.integrate", {f3}, {f3}, RotationIntegrate, 4);
        o.inputNames[0] = "angularVelocity";
        r.Add(o);
    }
}

} // namespace

const OpInfo *
FindOp(std::string_view name)
{
    Registry &r = Reg();
    std::shared_lock<std::shared_mutex> lock(r.mutex);
    auto it = r.byName.find(std::string(name));
    return it == r.byName.end() ? nullptr : &r.ops[it->second];
}

size_t
GetOpCount()
{
    Registry &r = Reg();
    std::shared_lock<std::shared_mutex> lock(r.mutex);
    return r.ops.size();
}

const OpInfo *
GetOp(size_t index)
{
    Registry &r = Reg();
    std::shared_lock<std::shared_mutex> lock(r.mutex);
    return index < r.ops.size() ? &r.ops[index] : nullptr;
}

} // namespace brain
