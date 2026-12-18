/// Every built-in op against an independent oracle: what each kernel
/// returns for chosen inputs is written here as a literal, or worked out
/// by plain code that shares nothing with ops.cpp. A built-in op with no
/// entry in the table below fails the test, so a new op cannot ship
/// without one. Then the registry's own rules.

#include "brainOps/ops.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <vector>

using namespace brain;

namespace {

int g_failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__,      \
                         __LINE__, #cond);                                   \
            ++g_failures;                                                    \
        }                                                                    \
    } while (0)

const ValueType kF = ValueType::Float, kB = ValueType::Bool;
const ValueType kF2 = ValueType::Float2, kF3 = ValueType::Float3;
const float kInf = std::numeric_limits<float>::infinity();
const float kNaN = std::numeric_limits<float>::quiet_NaN();

uint32_t
Bits(float v)
{
    uint32_t u;
    std::memcpy(&u, &v, sizeof(u));
    return u;
}

Value F(float v) { return Value::Float(v); }
Value B(bool v) { return Value::Bool(v); }

/// One op instance: its info, its state words and the context a tick
/// would hand it. Inputs not given take the op's defaults, as in a tick.
struct Node {
    const OpInfo *info;
    uint32_t state[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    uint64_t age[kOpMaxInputs] = {0, 0, 0, 0};
    float confidence[kOpMaxInputs] = {1, 1, 1, 1};
    OpContext ctx;

    explicit Node(const char *name) : info(FindOp(name))
    {
        if (!info) {
            std::fprintf(stderr, "no op '%s'\n", name);
            ++g_failures;
            static const OpInfo none;
            info = &none;
        }
        ctx.dt = 0.25f;
        ctx.state = state;
        ctx.inputAge = age;
        ctx.inputConfidence = confidence;
    }

    void Fill(const std::vector<Value> &given, Value *in) const
    {
        for (int k = 0; k < kOpMaxInputs; ++k)
            in[k] = k < info->inputCount ? info->inputDefaults[k] : Value();
        for (size_t k = 0; k < given.size() && k < size_t(kOpMaxInputs); ++k)
            in[k] = given[k];
    }

    /// The kernel's outputs. Outputs the op does not have keep a sentinel.
    std::vector<Value> Run(const std::vector<Value> &given)
    {
        Value in[kOpMaxInputs];
        Fill(given, in);
        Value out[kOpMaxOutputs] = {Value::Int(-77), Value::Int(-77), Value::Int(-77)};
        if (info->kernel)
            info->kernel(ctx, in, out);
        return {out[0], out[1], out[2]};
    }

    Value Out(const std::vector<Value> &given) { return Run(given)[0]; }

    Value Emit()
    {
        Value in[kOpMaxInputs];
        Fill({}, in);
        Value out[kOpMaxOutputs] = {Value::Int(-77), Value::Int(-77), Value::Int(-77)};
        if (info->emit)
            info->emit(ctx, in, out);
        return out[0];
    }
};

/// What the registry must say about an op's shape.
struct Shape {
    std::vector<ValueType> in;
    std::vector<ValueType> out;
    uint8_t stateWords;
    bool breaksCycle;
};

void
CheckShape(const char *name, const Shape &shape)
{
    const OpInfo *info = FindOp(name);
    CHECK(info != nullptr);
    if (!info)
        return;
    bool same = std::string(info->name) == name && info->version == 1 &&
                info->inputCount == shape.in.size() &&
                info->outputCount == shape.out.size() &&
                info->stateWords == shape.stateWords &&
                info->breaksCycle == shape.breaksCycle &&
                info->kernel != nullptr &&
                (info->emit != nullptr) == shape.breaksCycle;
    for (size_t k = 0; same && k < shape.in.size(); ++k)
        same = info->inputTypes[k] == shape.in[k] &&
               info->inputDefaults[k].type == shape.in[k] &&
               info->inputNames[k] != nullptr;
    for (size_t k = 0; same && k < shape.out.size(); ++k)
        same = info->outputTypes[k] == shape.out[k] &&
               info->outputNames[k] != nullptr;
    if (!same) {
        std::fprintf(stderr, "op '%s': its registered shape is not the expected one\n",
                     name);
        ++g_failures;
    }
}

// --- math ---

void
MathAdd()
{
    Node n("math.add");
    CHECK(n.Out({F(1.5f), F(2.25f)}) == F(3.75f));
    CHECK(n.Out({F(-4), F(4)}) == F(0));
    CHECK(n.Out({F(1e38f), F(3e38f)}) == F(kInf)); // overflows, unfiltered
    CHECK(n.Out({F(7)}) == F(7));                  // b defaults to 0
}

void
MathSub()
{
    Node n("math.sub");
    CHECK(n.Out({F(1.5f), F(2.25f)}) == F(-0.75f));
    CHECK(n.Out({F(10), F(-2.5f)}) == F(12.5f));
    CHECK(std::isnan(n.Out({F(kInf), F(kInf)}).f[0]));
}

void
MathMul()
{
    Node n("math.mul");
    CHECK(n.Out({F(1.5f), F(-4)}) == F(-6));
    CHECK(n.Out({F(0.5f), F(0.5f)}) == F(0.25f));
    CHECK(n.Out({F(3)}) == F(0)); // b defaults to 0
}

void
MathDiv()
{
    Node n("math.div");
    CHECK(n.Out({F(7), F(2)}) == F(3.5f));
    CHECK(n.Out({F(-3), F(4)}) == F(-0.75f));
    // Division by zero is 0, not an infinity or a NaN, whatever the sign
    // of the zero or the numerator.
    CHECK(n.Out({F(5), F(0)}) == F(0));
    CHECK(n.Out({F(-5), F(0)}) == F(0));
    CHECK(n.Out({F(0), F(0)}) == F(0));
    CHECK(n.Out({F(5), F(-0.0f)}) == F(0));
    CHECK(n.Out({F(kInf), F(0)}) == F(0));
    CHECK(n.Out({F(0), F(5)}) == F(0));
    // A tiny divisor is not zero.
    CHECK(n.Out({F(1), F(1e-30f)}) == F(1.0f / 1e-30f));
}

void
MathMin()
{
    Node n("math.min");
    CHECK(n.Out({F(2), F(3)}) == F(2));
    CHECK(n.Out({F(3), F(2)}) == F(2));
    CHECK(n.Out({F(-1), F(-kInf)}) == F(-kInf));
    CHECK(n.Out({F(4), F(4)}) == F(4));
}

void
MathMax()
{
    Node n("math.max");
    CHECK(n.Out({F(2), F(3)}) == F(3));
    CHECK(n.Out({F(3), F(2)}) == F(3));
    CHECK(n.Out({F(-1), F(-kInf)}) == F(-1));
    CHECK(n.Out({F(-2), F(-3)}) == F(-2));
}

void
MathAbs()
{
    Node n("math.abs");
    CHECK(n.Out({F(-2.5f)}) == F(2.5f));
    CHECK(n.Out({F(2.5f)}) == F(2.5f));
    CHECK(n.Out({F(0)}) == F(0));
    CHECK(n.Out({F(-kInf)}) == F(kInf));
}

void
MathNeg()
{
    Node n("math.neg");
    CHECK(n.Out({F(2.5f)}) == F(-2.5f));
    CHECK(n.Out({F(-2.5f)}) == F(2.5f));
    CHECK(Bits(n.Out({F(0)}).f[0]) == 0x80000000u); // -0
}

void
MathClamp()
{
    Node n("math.clamp");
    CHECK(n.Out({F(0.5f), F(0), F(1)}) == F(0.5f));
    CHECK(n.Out({F(-3), F(0), F(1)}) == F(0));
    CHECK(n.Out({F(3), F(0), F(1)}) == F(1));
    CHECK(n.Out({F(0), F(0), F(1)}) == F(0)); // the bounds themselves
    CHECK(n.Out({F(1), F(0), F(1)}) == F(1));
    CHECK(n.Out({F(-7), F(-5), F(-2)}) == F(-5));
    // The defaults are [0, 1].
    CHECK(n.Out({F(9)}) == F(1));
    CHECK(n.Out({F(-9)}) == F(0));
    // min above max: the upper bound is applied last and wins.
    CHECK(n.Out({F(5), F(10), F(0)}) == F(0));
    CHECK(n.Out({F(-5), F(10), F(0)}) == F(0));
    // A NaN compares false with both bounds and passes through.
    CHECK(std::isnan(n.Out({F(kNaN), F(0), F(1)}).f[0]));
    CHECK(n.Out({F(kInf), F(0), F(1)}) == F(1));
}

void
MathLerp()
{
    Node n("math.lerp");
    CHECK(n.Out({F(2), F(10), F(0)}) == F(2));
    CHECK(n.Out({F(2), F(10), F(1)}) == F(10));
    CHECK(n.Out({F(2), F(10), F(0.25f)}) == F(4));
    CHECK(n.Out({F(10), F(2), F(0.5f)}) == F(6));
    // t is not clamped.
    CHECK(n.Out({F(2), F(10), F(2)}) == F(18));
    CHECK(n.Out({F(2), F(10), F(-1)}) == F(-6));
    CHECK(n.Out({F(3), F(3), F(0.7f)}) == F(3));
    // a + (b - a) * t, in that order: at t = 1 it is a + (b - a), which
    // need not be b when the two differ greatly in magnitude.
    CHECK(n.Out({F(1e8f), F(1), F(1)}) == F(1e8f + (1.0f - 1e8f)));
    CHECK(n.Out({F(2), F(10)}) == F(2)); // t defaults to 0
}

void
MathSelect()
{
    Node n("math.select");
    CHECK(n.Out({B(true), F(3), F(8)}) == F(3));
    CHECK(n.Out({B(false), F(3), F(8)}) == F(8));
    CHECK(n.Out({}) == F(0));
}

// --- trigonometry ---
// The oracle is the C library in double, rounded once to float: the
// kernels must agree with it to the last bit on these arguments (they
// are correctly rounded there), and their own exact values are literals.

void
MathSin()
{
    Node n("math.sin");
    CHECK(Bits(n.Out({F(0)}).f[0]) == Bits(0.0f));
    CHECK(n.Out({}) == F(0));
    CHECK(n.Out({F(1.5707963705062866f)}) == F(1));
    for (int i = -4000; i <= 4000; ++i) {
        const float x = float(i) * 0.0123f;
        CHECK(n.Out({F(x)}) == F(float(std::sin(double(x)))));
    }
    CHECK(std::isnan(n.Out({F(kNaN)}).f[0]));
    // Odd: sin(-x) is -sin(x) to the bit.
    CHECK(n.Out({F(-2.5f)}) == F(-n.Out({F(2.5f)}).f[0]));
}

void
MathCos()
{
    Node n("math.cos");
    CHECK(n.Out({F(0)}) == F(1));
    CHECK(n.Out({}) == F(1));
    for (int i = -4000; i <= 4000; ++i) {
        const float x = float(i) * 0.0123f;
        CHECK(n.Out({F(x)}) == F(float(std::cos(double(x)))));
    }
    CHECK(n.Out({F(-2.5f)}) == n.Out({F(2.5f)}));
}

void
MathAtan2()
{
    Node n("math.atan2");
    const float pi = 3.14159265358979f, halfPi = 1.57079632679490f;
    CHECK(n.Out({F(0), F(1)}) == F(0));
    CHECK(n.Out({F(1), F(0)}) == F(halfPi));
    CHECK(n.Out({F(-1), F(0)}) == F(-halfPi));
    CHECK(n.Out({F(0), F(-1)}) == F(pi));
    CHECK(n.Out({F(1), F(1)}) == F(pi / 4));
    CHECK(n.Out({F(0), F(0)}) == F(0)); // and the default inputs
    CHECK(n.Out({}) == F(0));
    CHECK(n.Out({F(kInf), F(1)}) == F(halfPi));
    CHECK(n.Out({F(1), F(kInf)}) == F(0));
    for (int i = 0; i < 4000; ++i) {
        const float y = float(std::sin(i * 0.37)) * float(i % 7 + 1);
        const float x = float(std::cos(i * 0.53)) * float(i % 5 + 1);
        CHECK(n.Out({F(y), F(x)}) ==
              F(float(std::atan2(double(y), double(x)))));
    }
    CHECK(std::isnan(n.Out({F(kNaN), F(1)}).f[0]));
}

void
MathWrap()
{
    Node n("math.wrap");
    CHECK(n.Out({F(370), F(-180), F(180)}) == F(10));
    CHECK(n.Out({F(-190), F(-180), F(180)}) == F(170));
    CHECK(n.Out({F(180), F(-180), F(180)}) == F(-180)); // max is min's
    CHECK(n.Out({F(-180), F(-180), F(180)}) == F(-180));
    CHECK(n.Out({F(2.25f)}) == F(0.25f)); // defaults [0, 1)
    CHECK(n.Out({F(-0.25f)}) == F(0.75f));
    CHECK(n.Out({F(0.5f), F(0), F(1)}) == F(0.5f));
    // An empty or reversed range leaves a as it is.
    CHECK(n.Out({F(7), F(1), F(1)}) == F(7));
    CHECK(n.Out({F(7), F(2), F(1)}) == F(7));
    CHECK(n.Out({F(kInf), F(0), F(1)}) == F(kInf));
    // The result is always in [min, max).
    for (int i = -3000; i <= 3000; ++i) {
        const float r = n.Out({F(float(i) * 0.731f), F(-3.25f), F(4.5f)}).f[0];
        CHECK(r >= -3.25f && r < 4.5f);
    }
}

// --- vectors ---

void
VecLength2()
{
    Node n("vec.length2");
    CHECK(n.Out({Value::Float2(3, 4)}) == F(5));
    CHECK(n.Out({Value::Float2(0, 0)}) == F(0));
    CHECK(n.Out({Value::Float2(-5, 12)}) == F(13));
    CHECK(n.Out({Value::Float2(1, 1)}) == F(std::sqrt(2.0f)));
}

void
VecLength3()
{
    Node n("vec.length3");
    CHECK(n.Out({Value::Float3(2, 3, 6)}) == F(7));
    CHECK(n.Out({Value::Float3(0, 0, 0)}) == F(0));
    CHECK(n.Out({Value::Float3(-1, 4, -8)}) == F(9));
}

void
VecMake2()
{
    Node n("vec.make2");
    CHECK(n.Out({F(1.5f), F(-2)}) == Value::Float2(1.5f, -2));
    CHECK(n.Out({F(4)}) == Value::Float2(4, 0));
}

void
VecMake3()
{
    Node n("vec.make3");
    CHECK(n.Out({F(1), F(2), F(3)}) == Value::Float3(1, 2, 3));
    CHECK(n.Out({}) == Value::Float3(0, 0, 0));
}

void
VecBreak2()
{
    Node n("vec.break2");
    const std::vector<Value> out = n.Run({Value::Float2(1.5f, -2)});
    CHECK(out[0] == F(1.5f) && out[1] == F(-2));
}

void
VecBreak3()
{
    Node n("vec.break3");
    const std::vector<Value> out = n.Run({Value::Float3(1.5f, -2, 0.25f)});
    CHECK(out[0] == F(1.5f) && out[1] == F(-2) && out[2] == F(0.25f));
    // Unconnected: the default (0, 0, 0).
    const std::vector<Value> zero = n.Run({});
    CHECK(zero[0] == F(0) && zero[1] == F(0) && zero[2] == F(0));
}

void
VecScale2()
{
    Node n("vec.scale2");
    CHECK(n.Out({Value::Float2(1.5f, -2), F(2)}) == Value::Float2(3, -4));
    CHECK(n.Out({Value::Float2(1.5f, -2), F(0)}) == Value::Float2(0, -0.0f));
}

void
VecScale3()
{
    Node n("vec.scale3");
    CHECK(n.Out({Value::Float3(1, -2, 0.5f), F(-4)}) == Value::Float3(-4, 8, -2));
}

void
VecAdd3()
{
    Node n("vec.add3");
    CHECK(n.Out({Value::Float3(1, 2, 3), Value::Float3(0.5f, -2, 10)}) ==
          Value::Float3(1.5f, 0, 13));
}

// --- compare ---

/// The six comparisons over one table: {a, b} and what each must say.
void
Compare()
{
    const struct {
        float a, b;
        bool less, lessEqual, greater, greaterEqual, equal, notEqual;
    } rows[] = {
        {1, 2, true, true, false, false, false, true},
        {2, 1, false, false, true, true, false, true},
        {2, 2, false, true, false, true, true, false},
        {-0.0f, 0.0f, false, true, false, true, true, false},
        {-kInf, kInf, true, true, false, false, false, true},
        // A NaN is unordered: only notEqual holds.
        {kNaN, 1, false, false, false, false, false, true},
        {1, kNaN, false, false, false, false, false, true},
        {kNaN, kNaN, false, false, false, false, false, true},
    };
    Node less("compare.less"), lessEqual("compare.lessEqual");
    Node greater("compare.greater"), greaterEqual("compare.greaterEqual");
    Node equal("compare.equal"), notEqual("compare.notEqual");
    for (const auto &r : rows) {
        const std::vector<Value> in = {F(r.a), F(r.b)};
        CHECK(less.Out(in) == B(r.less));
        CHECK(lessEqual.Out(in) == B(r.lessEqual));
        CHECK(greater.Out(in) == B(r.greater));
        CHECK(greaterEqual.Out(in) == B(r.greaterEqual));
        CHECK(equal.Out(in) == B(r.equal));
        CHECK(notEqual.Out(in) == B(r.notEqual));
    }
}

// --- bool ---

void
Bool()
{
    Node andOp("bool.and"), orOp("bool.or"), xorOp("bool.xor"), notOp("bool.not");
    const bool truth[4][5] = {
        // a, b, and, or, xor
        {false, false, false, false, false},
        {false, true, false, true, true},
        {true, false, false, true, true},
        {true, true, true, true, false},
    };
    for (const auto &row : truth) {
        const std::vector<Value> in = {B(row[0]), B(row[1])};
        CHECK(andOp.Out(in) == B(row[2]));
        CHECK(orOp.Out(in) == B(row[3]));
        CHECK(xorOp.Out(in) == B(row[4]));
    }
    CHECK(notOp.Out({B(false)}) == B(true));
    CHECK(notOp.Out({B(true)}) == B(false));
    // Any nonzero integer is true, and the result is exactly 0 or 1.
    CHECK(andOp.Out({Value::Int(5), Value::Int(-1)}) == B(true));
    CHECK(xorOp.Out({Value::Int(5), Value::Int(-1)}) == B(false));
    CHECK(notOp.Out({Value::Int(5)}) == B(false));
}

void
BoolFromEvent()
{
    Node n("bool.fromEvent");
    CHECK(n.Out({Value::Event(true)}) == B(true));
    CHECK(n.Out({Value::Event(false)}) == B(false));
}

// --- stateful ---

void
TimerElapsed()
{
    Node n("timer.elapsed"); // dt is 0.25
    CHECK(n.Out({B(false)}) == F(0));
    CHECK(n.Out({B(true)}) == F(0.25f));
    CHECK(n.Out({B(true)}) == F(0.5f));
    CHECK(n.Out({B(true)}) == F(0.75f));
    CHECK(n.Out({B(false)}) == F(0)); // false restarts the count
    CHECK(n.Out({B(true)}) == F(0.25f));
    CHECK(n.state[0] == 1);

    // The count saturates: it does not wrap to 0 after 2^32 - 1 ticks.
    n.state[0] = 0xfffffffeu;
    CHECK(n.Out({B(true)}) == F(4294967295.0f * 0.25f));
    CHECK(n.state[0] == 0xffffffffu);
    CHECK(n.Out({B(true)}) == F(4294967295.0f * 0.25f));
    CHECK(n.state[0] == 0xffffffffu);
    CHECK(n.Out({B(true)}).f[0] > 1.0e9f);
    CHECK(n.Out({B(false)}) == F(0));
    CHECK(n.state[0] == 0);
}

void
EdgeRising()
{
    Node n("edge.rising");
    const bool in[] = {false, true, true, false, true, true, false, false, true};
    const bool want[] = {false, true, false, false, true, false, false, false, true};
    for (size_t k = 0; k < sizeof(in); ++k)
        CHECK(n.Out({B(in[k])}) == B(want[k]));
    // From reset, an input that starts true is an edge.
    Node fresh("edge.rising");
    CHECK(fresh.Out({B(true)}) == B(true));
}

void
EdgeFalling()
{
    Node n("edge.falling");
    const bool in[] = {false, true, true, false, true, true, false, false, true};
    const bool want[] = {false, false, false, true, false, false, true, false, false};
    for (size_t k = 0; k < sizeof(in); ++k)
        CHECK(n.Out({B(in[k])}) == B(want[k]));
}

void
BoolLatch()
{
    Node n("bool.latch"); // inputs: set, reset
    CHECK(n.Out({B(false), B(false)}) == B(false));
    CHECK(n.Out({B(true), B(false)}) == B(true));
    CHECK(n.Out({B(false), B(false)}) == B(true)); // holds
    CHECK(n.Out({B(false), B(true)}) == B(false));
    CHECK(n.Out({B(false), B(false)}) == B(false));
    // Both at once: reset wins, from either state.
    CHECK(n.Out({B(true), B(true)}) == B(false));
    CHECK(n.Out({B(true), B(false)}) == B(true));
    CHECK(n.Out({B(true), B(true)}) == B(false));
}

void
DelayBool()
{
    Node n("delay.bool");
    // A tick emits the previous tick's input, then stores this one.
    const bool in[] = {true, true, false, true, false};
    const bool want[] = {false, true, true, false, true};
    for (size_t k = 0; k < sizeof(in); ++k) {
        CHECK(n.Emit() == B(want[k]));
        // The kernel stores only: it leaves the outputs alone.
        CHECK(n.Out({B(in[k])}) == Value::Int(-77));
    }
    CHECK(n.Emit() == B(false));
    // Emit reads the state only, twice the same.
    CHECK(n.Emit() == B(false));
}

void
DelayFloat()
{
    Node n("delay.float");
    const float in[] = {1.5f, -0.0f, kInf, 3.25f};
    CHECK(n.Emit() == F(0)); // nothing stored yet
    for (size_t k = 0; k < 4; ++k) {
        CHECK(n.Out({F(in[k])}) == Value::Int(-77));
        // One tick later, the same bits.
        CHECK(Bits(n.Emit().f[0]) == Bits(in[k]));
    }
    CHECK(n.Emit().type == ValueType::Float);
}

// --- rotation ---

using Mat3 = std::array<std::array<double, 3>, 3>;

Mat3
MatMul(const Mat3 &a, const Mat3 &b)
{
    Mat3 m{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k)
                m[i][j] += a[i][k] * b[k][j];
    return m;
}

/// Rodrigues: a turn of |w| radians about w, for column vectors.
Mat3
AxisAngle(double wx, double wy, double wz)
{
    const double t = std::sqrt(wx * wx + wy * wy + wz * wz);
    Mat3 m{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    if (t == 0)
        return m;
    const double x = wx / t, y = wy / t, z = wz / t;
    const double c = std::cos(t), s = std::sin(t), v = 1 - c;
    m = {{{c + x * x * v, x * y * v - z * s, x * z * v + y * s},
          {y * x * v + z * s, c + y * y * v, y * z * v - x * s},
          {z * x * v - y * s, z * y * v + x * s, c + z * z * v}}};
    return m;
}

/// rigExec's XYZ control Euler: Rz(rz) Ry(ry) Rx(rx), degrees.
Mat3
FromEuler(const Value &e)
{
    const double d = 3.14159265358979323846 / 180.0;
    return MatMul(AxisAngle(0, 0, e.f[2] * d),
                  MatMul(AxisAngle(0, e.f[1] * d, 0), AxisAngle(e.f[0] * d, 0, 0)));
}

bool
Near(const Mat3 &a, const Mat3 &b, double tol)
{
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            if (!(std::fabs(a[i][j] - b[i][j]) <= tol))
                return false;
    return true;
}

bool
NearEuler(const Value &e, float rx, float ry, float rz)
{
    return e.type == kF3 && std::fabs(e.f[0] - rx) < 1e-3f &&
           std::fabs(e.f[1] - ry) < 1e-3f && std::fabs(e.f[2] - rz) < 1e-3f;
}

void
RotationIntegrate()
{
    const float pi = 3.14159265f;
    // From reset, standing still: no rotation, and the state reads so.
    Node n("rotation.integrate");
    CHECK(NearEuler(n.Out({Value::Float3(0, 0, 0)}), 0, 0, 0));
    // dt is 0.25: two ticks at pi rad/s turn a quarter.
    n.Out({Value::Float3(pi, 0, 0)});
    CHECK(NearEuler(n.Out({Value::Float3(pi, 0, 0)}), 90, 0, 0));
    // Then a quarter about the parent's z, applied after: Rz(90) Rx(90).
    n.Out({Value::Float3(0, 0, pi)});
    CHECK(NearEuler(n.Out({Value::Float3(0, 0, pi)}), 90, 0, 90));
    // A quarter about x, then about y: Ry(90) Rx(90), gimbal lock, all in rx.
    Node g("rotation.integrate");
    for (int k = 0; k < 2; ++k)
        g.Out({Value::Float3(pi, 0, 0)});
    g.Out({Value::Float3(0, pi, 0)});
    CHECK(NearEuler(g.Out({Value::Float3(0, pi, 0)}), 90, 90, 0));
    // A wandering velocity, as a rolling ball turns: the Euler out must
    // compose back to the product of every tick's turn.
    Node w("rotation.integrate");
    Mat3 want{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    bool all = true;
    for (int k = 0; k < 200; ++k) {
        const double a = 0.05 * k;
        const float vx = float(3 * std::cos(a)), vz = float(3 * std::sin(1.7 * a));
        const Value e = w.Out({Value::Float3(vz, 0.5f, -vx)});
        want = MatMul(AxisAngle(double(vz) * 0.25, 0.5 * 0.25, double(-vx) * 0.25), want);
        all = all && e.type == kF3 && Near(FromEuler(e), want, 2e-4);
    }
    CHECK(all);
    // A non-finite velocity leaves the orientation as it was.
    const Value before = w.Out({Value::Float3(0, 0, 0)});
    const Value after = w.Out({Value::Float3(kNaN, 0, 0)});
    CHECK(NearEuler(after, before.f[0], before.f[1], before.f[2]));
}

// --- random ---

/// 24-bit draws of the generator for a few (seed, tick, node, stream),
/// computed independently of ops.cpp (splitmix64 over the mixed counter).
/// A draw u is the float u / 2^24.
const struct Draw {
    uint64_t seed, tick;
    uint32_t node, stream, u;
} kDraws[] = {
    {0x0ull, 0x0ull, 0x0u, 0x0u, 14819496u},
    {0x0ull, 0x1ull, 0x0u, 0x0u, 7239838u},
    {0x7ull, 0x1ull, 0x2u, 0x0u, 15001264u},
    {0x7ull, 0x1ull, 0x2u, 0x1u, 9886839u},
    {0x7ull, 0x2ull, 0x2u, 0x0u, 3396983u},
    {0x2aull, 0x3e8ull, 0x9u, 0x0u, 11473345u},
    {0xffffffffffffffffull, 0xffffffffffffffffull, 0xffffffffu, 0xffffffffu,
     1917785u},
    {0x123456789abcdef0ull, 0x3cull, 0x3u, 0x0u, 10380899u},
    {0x1ull, 0x1ull, 0x1u, 0x1u, 13368147u},
};

float
Unit(uint32_t u)
{
    return float(u) / 16777216.0f;
}

void
RandomGenerator()
{
    for (const Draw &d : kDraws)
        CHECK(RandomUnit(d.seed, d.tick, d.node, d.stream) == Unit(d.u));
    // Always in [0, 1), the same for the same arguments, and each of the
    // four arguments matters.
    int differ = 0;
    double sum = 0;
    const int count = 4096;
    for (int k = 0; k < count; ++k) {
        const uint64_t seed = uint64_t(k) * 0x9e3779b97f4a7c15ull;
        const uint64_t tick = uint64_t(k) * 31 + 1;
        const uint32_t node = uint32_t(k % 97), stream = uint32_t(k % 3);
        const float u = RandomUnit(seed, tick, node, stream);
        CHECK(u >= 0.0f && u < 1.0f);
        CHECK(u == RandomUnit(seed, tick, node, stream));
        differ += u != RandomUnit(seed + 1, tick, node, stream);
        differ += u != RandomUnit(seed, tick + 1, node, stream);
        differ += u != RandomUnit(seed, tick, node + 1, stream);
        differ += u != RandomUnit(seed, tick, node, stream + 1);
        sum += double(u);
    }
    CHECK(differ > 4 * count - 8);
    CHECK(sum / count > 0.45 && sum / count < 0.55);
}

void
RandomUniform()
{
    Node n("random.uniform"); // inputs: min, max; stream 0
    for (const Draw &d : kDraws) {
        if (d.stream != 0)
            continue;
        n.ctx.seed = d.seed;
        n.ctx.tick = d.tick;
        n.ctx.node = d.node;
        // min + (max - min) * u, in float.
        CHECK(n.Out({F(2), F(5)}) == F(2.0f + (5.0f - 2.0f) * Unit(d.u)));
        CHECK(n.Out({}) == F(Unit(d.u))); // the defaults are [0, 1)
        CHECK(n.Out({F(4), F(4)}) == F(4));
        const float v = n.Out({F(-1), F(1)}).f[0];
        CHECK(v >= -1.0f && v < 1.0f);
        // Nothing but the context decides: asking again gives the same.
        CHECK(n.Out({F(2), F(5)}) == n.Out({F(2), F(5)}));
    }
    CHECK(n.info->stateWords == 0);
}

void
RandomChance()
{
    Node n("random.chance"); // input: probability; true when u < p
    for (const Draw &d : kDraws) {
        if (d.stream != 0)
            continue;
        n.ctx.seed = d.seed;
        n.ctx.tick = d.tick;
        n.ctx.node = d.node;
        const float u = Unit(d.u);
        CHECK(n.Out({F(0)}) == B(false));
        CHECK(n.Out({F(1)}) == B(true));
        CHECK(n.Out({F(u)}) == B(false)); // strictly below
        CHECK(n.Out({F(std::nextafter(u, 2.0f))}) == B(true));
        CHECK(n.Out({F(-1)}) == B(false));
        CHECK(n.Out({F(2)}) == B(true));
    }
}

// --- slot metadata ---

Value
ZeroOf(ValueType t)
{
    return Value::Zero(t);
}

/// fresh.<type>: true when input 0 was written at most maxAge seconds
/// ago; the age arrives in ticks and dt is 0.25.
void
Fresh(const char *name, ValueType type)
{
    Node n(name);
    const Value v = ZeroOf(type);
    n.age[0] = 0;
    CHECK(n.Out({v, F(0)}) == B(true));
    n.age[0] = 6; // 1.5 s
    CHECK(n.Out({v, F(1.5f)}) == B(true));
    CHECK(n.Out({v, F(1.49f)}) == B(false));
    CHECK(n.Out({v, F(2)}) == B(true));
    CHECK(n.Out({v, F(0)}) == B(false));
    CHECK(n.Out({v}) == B(false)); // maxAge defaults to 0
    CHECK(n.Out({v, F(kInf)}) == B(true));
    // A slot never written is infinitely old: never fresh, whatever the
    // limit, an infinite one included.
    n.age[0] = UINT64_MAX;
    CHECK(n.Out({v, F(1e30f)}) == B(false));
    CHECK(n.Out({v, F(kInf)}) == B(false));
    // The value itself is not looked at.
    n.age[0] = 1;
    Value other = v;
    if (ValueTypeFloatCount(type))
        other.f[0] = 123;
    else
        other.i = 1;
    CHECK(n.Out({other, F(0.25f)}) == B(true));
    CHECK(n.Out({other, F(0.2f)}) == B(false));
}

/// confident.<type>: true when input 0's confidence is at least min.
void
Confident(const char *name, ValueType type)
{
    Node n(name);
    const Value v = ZeroOf(type);
    n.confidence[0] = 0.5f;
    CHECK(n.Out({v, F(0.5f)}) == B(true));
    CHECK(n.Out({v, F(0.25f)}) == B(true));
    CHECK(n.Out({v, F(0.51f)}) == B(false));
    CHECK(n.Out({v}) == B(true)); // min defaults to 0
    n.confidence[0] = 1;
    CHECK(n.Out({v, F(1)}) == B(true));
    n.confidence[0] = 0;
    CHECK(n.Out({v, F(0)}) == B(true));
    CHECK(n.Out({v, F(0.001f)}) == B(false));
    // The age is not looked at.
    n.age[0] = UINT64_MAX;
    n.confidence[0] = 0.9f;
    CHECK(n.Out({v, F(0.8f)}) == B(true));
}

void FreshBool() { Fresh("fresh.bool", kB); }
void FreshFloat() { Fresh("fresh.float", kF); }
void FreshFloat2() { Fresh("fresh.float2", kF2); }
void FreshFloat3() { Fresh("fresh.float3", kF3); }
void ConfidentBool() { Confident("confident.bool", kB); }
void ConfidentFloat() { Confident("confident.float", kF); }
void ConfidentFloat2() { Confident("confident.float2", kF2); }
void ConfidentFloat3() { Confident("confident.float3", kF3); }

/// Every built-in op: its shape and the function above that checks its
/// kernel. The six comparisons share one table, and so do and/or/xor/not.
struct Entry {
    Shape shape;
    void (*check)();
};

const std::map<std::string, Entry> &
Table()
{
    static const std::map<std::string, Entry> table = {
        {"math.add", {{{kF, kF}, {kF}, 0, false}, MathAdd}},
        {"math.sub", {{{kF, kF}, {kF}, 0, false}, MathSub}},
        {"math.mul", {{{kF, kF}, {kF}, 0, false}, MathMul}},
        {"math.div", {{{kF, kF}, {kF}, 0, false}, MathDiv}},
        {"math.min", {{{kF, kF}, {kF}, 0, false}, MathMin}},
        {"math.max", {{{kF, kF}, {kF}, 0, false}, MathMax}},
        {"math.abs", {{{kF}, {kF}, 0, false}, MathAbs}},
        {"math.neg", {{{kF}, {kF}, 0, false}, MathNeg}},
        {"math.clamp", {{{kF, kF, kF}, {kF}, 0, false}, MathClamp}},
        {"math.lerp", {{{kF, kF, kF}, {kF}, 0, false}, MathLerp}},
        {"math.select", {{{kB, kF, kF}, {kF}, 0, false}, MathSelect}},
        {"vec.length2", {{{kF2}, {kF}, 0, false}, VecLength2}},
        {"vec.length3", {{{kF3}, {kF}, 0, false}, VecLength3}},
        {"vec.make2", {{{kF, kF}, {kF2}, 0, false}, VecMake2}},
        {"vec.make3", {{{kF, kF, kF}, {kF3}, 0, false}, VecMake3}},
        {"vec.break2", {{{kF2}, {kF, kF}, 0, false}, VecBreak2}},
        {"vec.break3", {{{kF3}, {kF, kF, kF}, 0, false}, VecBreak3}},
        {"vec.scale2", {{{kF2, kF}, {kF2}, 0, false}, VecScale2}},
        {"vec.scale3", {{{kF3, kF}, {kF3}, 0, false}, VecScale3}},
        {"vec.add3", {{{kF3, kF3}, {kF3}, 0, false}, VecAdd3}},
        {"compare.less", {{{kF, kF}, {kB}, 0, false}, Compare}},
        {"compare.lessEqual", {{{kF, kF}, {kB}, 0, false}, Compare}},
        {"compare.greater", {{{kF, kF}, {kB}, 0, false}, Compare}},
        {"compare.greaterEqual", {{{kF, kF}, {kB}, 0, false}, Compare}},
        {"compare.equal", {{{kF, kF}, {kB}, 0, false}, Compare}},
        {"compare.notEqual", {{{kF, kF}, {kB}, 0, false}, Compare}},
        {"bool.and", {{{kB, kB}, {kB}, 0, false}, Bool}},
        {"bool.or", {{{kB, kB}, {kB}, 0, false}, Bool}},
        {"bool.xor", {{{kB, kB}, {kB}, 0, false}, Bool}},
        {"bool.not", {{{kB}, {kB}, 0, false}, Bool}},
        {"bool.fromEvent", {{{ValueType::Event}, {kB}, 0, false}, BoolFromEvent}},
        {"timer.elapsed", {{{kB}, {kF}, 1, false}, TimerElapsed}},
        {"edge.rising", {{{kB}, {kB}, 1, false}, EdgeRising}},
        {"edge.falling", {{{kB}, {kB}, 1, false}, EdgeFalling}},
        {"bool.latch", {{{kB, kB}, {kB}, 1, false}, BoolLatch}},
        {"delay.bool", {{{kB}, {kB}, 1, true}, DelayBool}},
        {"delay.float", {{{kF}, {kF}, 1, true}, DelayFloat}},
        {"random.uniform", {{{kF, kF}, {kF}, 0, false}, RandomUniform}},
        {"random.chance", {{{kF}, {kB}, 0, false}, RandomChance}},
        {"fresh.bool", {{{kB, kF}, {kB}, 0, false}, FreshBool}},
        {"fresh.float", {{{kF, kF}, {kB}, 0, false}, FreshFloat}},
        {"fresh.float2", {{{kF2, kF}, {kB}, 0, false}, FreshFloat2}},
        {"fresh.float3", {{{kF3, kF}, {kB}, 0, false}, FreshFloat3}},
        {"confident.bool", {{{kB, kF}, {kB}, 0, false}, ConfidentBool}},
        {"confident.float", {{{kF, kF}, {kB}, 0, false}, ConfidentFloat}},
        {"confident.float2", {{{kF2, kF}, {kB}, 0, false}, ConfidentFloat2}},
        {"confident.float3", {{{kF3, kF}, {kB}, 0, false}, ConfidentFloat3}},
        {"math.sin", {{{kF}, {kF}, 0, false}, MathSin}},
        {"math.cos", {{{kF}, {kF}, 0, false}, MathCos}},
        {"math.atan2", {{{kF, kF}, {kF}, 0, false}, MathAtan2}},
        {"math.wrap", {{{kF, kF, kF}, {kF}, 0, false}, MathWrap}},
        {"rotation.integrate", {{{kF3}, {kF3}, 4, false}, RotationIntegrate}},
    };
    return table;
}

/// The meta-test: the registry's built-ins and the table are the same
/// set. \p builtins is the op count before this test registers anything.
void
TestEveryBuiltinHasAnEntry(size_t builtins)
{
    const std::map<std::string, Entry> &table = Table();
    CHECK(builtins == table.size());
    for (size_t i = 0; i < builtins; ++i) {
        const OpInfo *info = GetOp(i);
        CHECK(info != nullptr && info->name != nullptr);
        if (!info || !info->name)
            continue;
        if (!table.count(info->name)) {
            std::fprintf(stderr,
                         "built-in op '%s' has no entry in the table of "
                         "brainOpsKernelsTest.cpp: add its shape and a check "
                         "of its kernel\n",
                         info->name);
            ++g_failures;
        }
        CHECK(FindOp(info->name) == info);
    }
    for (const auto &entry : table) {
        if (!FindOp(entry.first)) {
            std::fprintf(stderr, "the table names '%s', which is not registered\n",
                         entry.first.c_str());
            ++g_failures;
            continue;
        }
        CheckShape(entry.first.c_str(), entry.second.shape);
        entry.second.check();
    }
    RandomGenerator();
}

void
Noop(const OpContext &, const Value *, Value *out)
{
    out[0] = Value::Float(1);
}

void
TestRegisterOp(size_t builtins)
{
    OpInfo good;
    good.name = "test.noop";
    good.inputCount = 1;
    good.inputTypes[0] = kF;
    good.outputCount = 1;
    good.outputTypes[0] = kF;
    good.kernel = Noop;

    // Malformed infos are refused and change nothing.
    OpInfo bad = good;
    bad.name = nullptr;
    CHECK(!RegisterOp(bad));
    bad = good;
    bad.name = "";
    CHECK(!RegisterOp(bad));
    bad = good;
    bad.kernel = nullptr;
    CHECK(!RegisterOp(bad));
    bad = good;
    bad.inputCount = kOpMaxInputs + 1;
    CHECK(!RegisterOp(bad));
    bad = good;
    bad.outputCount = 0;
    CHECK(!RegisterOp(bad));
    bad = good;
    bad.outputCount = kOpMaxOutputs + 1;
    CHECK(!RegisterOp(bad));
    bad = good;
    bad.breaksCycle = true; // needs an emit kernel and state
    bad.stateWords = 1;
    CHECK(!RegisterOp(bad));
    bad.emit = Noop;
    bad.stateWords = 0;
    CHECK(!RegisterOp(bad));
    // A built-in's name is taken, from the first call on.
    bad = good;
    bad.name = "math.add";
    CHECK(!RegisterOp(bad));
    CHECK(GetOpCount() == builtins);
    CHECK(FindOp("test.noop") == nullptr);
    CHECK(FindOp("") == nullptr);
    CHECK(GetOp(builtins) == nullptr);

    // A good one is added once, at the end, under a copy of its name.
    char name[] = "test.noop";
    good.name = name;
    CHECK(RegisterOp(good));
    name[0] = 'X';
    const OpInfo *found = FindOp("test.noop");
    CHECK(found != nullptr && found != &good);
    CHECK(found && std::string(found->name) == "test.noop");
    CHECK(GetOpCount() == builtins + 1 && GetOp(builtins) == found);
    good.name = "test.noop";
    CHECK(!RegisterOp(good)); // taken now
    CHECK(GetOpCount() == builtins + 1);

    // Later registrations do not move earlier infos.
    const OpInfo *add = FindOp("math.add");
    for (int k = 0; k < 200; ++k) {
        const std::string more = "test.more" + std::to_string(k);
        good.name = more.c_str();
        CHECK(RegisterOp(good));
    }
    CHECK(FindOp("math.add") == add && FindOp("test.noop") == found);
    CHECK(GetOp(0) != nullptr && std::string(GetOp(0)->name) == "math.add");
    CHECK(GetOpCount() == builtins + 201);
    RegisterBuiltinOps(); // changes nothing
    CHECK(GetOpCount() == builtins + 201);
}

} // namespace

int
main()
{
    const size_t builtins = GetOpCount();
    TestEveryBuiltinHasAnEntry(builtins);
    TestRegisterOp(builtins);
    if (g_failures) {
        std::fprintf(stderr, "brainOpsKernelsTest: %d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("brainOpsKernelsTest: ok\n");
    return 0;
}
