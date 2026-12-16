#include "brainOps/ops.h"

#include <cmath>
#include <cstring>
#include <deque>
#include <string>
#include <unordered_map>

namespace brain {
namespace {

struct Registry {
    std::deque<OpInfo> ops; // stable addresses
    std::deque<std::string> names;
    std::unordered_map<std::string, size_t> byName;
    bool builtins = false;
};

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

// --- vectors ---
// sqrt is correctly rounded under IEEE 754, so these stay bit-exact.
void Length2(const OpContext &, const Value *in, Value *out) { out[0] = F(std::sqrt(in[0].f[0] * in[0].f[0] + in[0].f[1] * in[0].f[1])); }
void Length3(const OpContext &, const Value *in, Value *out) { out[0] = F(std::sqrt(in[0].f[0] * in[0].f[0] + in[0].f[1] * in[0].f[1] + in[0].f[2] * in[0].f[2])); }
void Make2(const OpContext &, const Value *in, Value *out) { out[0] = Value::Float2(in[0].f[0], in[1].f[0]); }
void Make3(const OpContext &, const Value *in, Value *out) { out[0] = Value::Float3(in[0].f[0], in[1].f[0], in[2].f[0]); }
void Break2(const OpContext &, const Value *in, Value *out) { out[0] = F(in[0].f[0]); out[1] = F(in[0].f[1]); }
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
// Seconds input a has been true, counted in ticks; 0 while false.
void Timer(const OpContext &ctx, const Value *in, Value *out)
{
    ctx.state[0] = in[0].i ? ctx.state[0] + 1 : 0;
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
    if (!info.name || !*info.name || !info.kernel ||
        info.inputCount > kOpMaxInputs || info.outputCount > kOpMaxOutputs ||
        info.outputCount == 0 || (info.breaksCycle && !info.emit) ||
        (info.breaksCycle && info.stateWords == 0))
        return false;
    if (r.byName.count(info.name))
        return false;
    r.names.emplace_back(info.name);
    OpInfo copy = info;
    copy.name = r.names.back().c_str();
    r.ops.push_back(copy);
    r.byName.emplace(r.names.back(), r.ops.size() - 1);
    return true;
}

void
RegisterBuiltinOps()
{
    Registry &r = Reg();
    if (r.builtins)
        return;
    r.builtins = true;
    const VT f = VT::Float, b = VT::Bool, f2 = VT::Float2, f3 = VT::Float3;

    RegisterOp(Make("math.add", {f, f}, {f}, Add));
    RegisterOp(Make("math.sub", {f, f}, {f}, Sub));
    RegisterOp(Make("math.mul", {f, f}, {f}, Mul));
    RegisterOp(Make("math.div", {f, f}, {f}, Div));
    RegisterOp(Make("math.min", {f, f}, {f}, Min));
    RegisterOp(Make("math.max", {f, f}, {f}, Max));
    RegisterOp(Make("math.abs", {f}, {f}, Abs));
    RegisterOp(Make("math.neg", {f}, {f}, Neg));
    {
        OpInfo o = Make("math.clamp", {f, f, f}, {f}, Clamp);
        o.inputNames[1] = "min"; o.inputNames[2] = "max";
        o.inputDefaults[2] = F(1);
        RegisterOp(o);
    }
    {
        OpInfo o = Make("math.lerp", {f, f, f}, {f}, Lerp);
        o.inputNames[2] = "t";
        RegisterOp(o);
    }
    {
        OpInfo o = Make("math.select", {b, f, f}, {f}, Select);
        o.inputNames[0] = "condition"; o.inputNames[1] = "a"; o.inputNames[2] = "b";
        RegisterOp(o);
    }
    RegisterOp(Make("vec.length2", {f2}, {f}, Length2));
    RegisterOp(Make("vec.length3", {f3}, {f}, Length3));
    {
        OpInfo o = Make("vec.make2", {f, f}, {f2}, Make2);
        o.inputNames[0] = "x"; o.inputNames[1] = "y";
        RegisterOp(o);
    }
    {
        OpInfo o = Make("vec.make3", {f, f, f}, {f3}, Make3);
        o.inputNames[0] = "x"; o.inputNames[1] = "y"; o.inputNames[2] = "z";
        RegisterOp(o);
    }
    {
        OpInfo o = Make("vec.break2", {f2}, {f, f}, Break2);
        o.outputNames[0] = "x"; o.outputNames[1] = "y";
        RegisterOp(o);
    }
    RegisterOp(Make("vec.scale2", {f2, f}, {f2}, Scale2));
    RegisterOp(Make("vec.scale3", {f3, f}, {f3}, Scale3));
    RegisterOp(Make("vec.add3", {f3, f3}, {f3}, Add3));

    RegisterOp(Make("compare.less", {f, f}, {b}, Less));
    RegisterOp(Make("compare.lessEqual", {f, f}, {b}, LessEq));
    RegisterOp(Make("compare.greater", {f, f}, {b}, Greater));
    RegisterOp(Make("compare.greaterEqual", {f, f}, {b}, GreaterEq));
    RegisterOp(Make("compare.equal", {f, f}, {b}, Equal));
    RegisterOp(Make("compare.notEqual", {f, f}, {b}, NotEqual));

    RegisterOp(Make("bool.and", {b, b}, {b}, And));
    RegisterOp(Make("bool.or", {b, b}, {b}, Or));
    RegisterOp(Make("bool.xor", {b, b}, {b}, Xor));
    RegisterOp(Make("bool.not", {b}, {b}, Not));
    RegisterOp(Make("bool.fromEvent", {VT::Event}, {b}, FromEvent));

    RegisterOp(Make("timer.elapsed", {b}, {f}, Timer, 1));
    RegisterOp(Make("edge.rising", {b}, {b}, Rising, 1));
    RegisterOp(Make("edge.falling", {b}, {b}, Falling, 1));
    {
        OpInfo o = Make("bool.latch", {b, b}, {b}, Latch, 1);
        o.inputNames[0] = "set"; o.inputNames[1] = "reset";
        RegisterOp(o);
    }
    {
        OpInfo o = Make("delay.bool", {b}, {b}, DelayBoolStore, 1);
        o.breaksCycle = true; o.emit = DelayBoolEmit;
        RegisterOp(o);
    }
    {
        OpInfo o = Make("delay.float", {f}, {f}, DelayFloatStore, 1);
        o.breaksCycle = true; o.emit = DelayFloatEmit;
        RegisterOp(o);
    }
    {
        OpInfo o = Make("random.uniform", {f, f}, {f}, RandomUniform);
        o.inputNames[0] = "min"; o.inputNames[1] = "max";
        o.inputDefaults[1] = F(1);
        RegisterOp(o);
    }
    {
        OpInfo o = Make("random.chance", {f}, {b}, RandomChance);
        o.inputNames[0] = "probability";
        RegisterOp(o);
    }
    struct { const char *suffix; VT t; } metaTypes[] = {
        {"bool", b}, {"float", f}, {"float2", f2}, {"float3", f3}};
    static std::deque<std::string> metaNames;
    for (const auto &m : metaTypes) {
        metaNames.push_back(std::string("fresh.") + m.suffix);
        OpInfo o = Make(metaNames.back().c_str(), {m.t, f}, {b}, Fresh<VT::Bool>);
        o.inputNames[0] = "value"; o.inputNames[1] = "maxAge";
        RegisterOp(o);
        metaNames.push_back(std::string("confident.") + m.suffix);
        OpInfo c = Make(metaNames.back().c_str(), {m.t, f}, {b}, Confident<VT::Bool>);
        c.inputNames[0] = "value"; c.inputNames[1] = "min";
        RegisterOp(c);
    }
}

const OpInfo *
FindOp(std::string_view name)
{
    RegisterBuiltinOps();
    Registry &r = Reg();
    auto it = r.byName.find(std::string(name));
    return it == r.byName.end() ? nullptr : &r.ops[it->second];
}

size_t
GetOpCount()
{
    RegisterBuiltinOps();
    return Reg().ops.size();
}

const OpInfo *
GetOp(size_t index)
{
    RegisterBuiltinOps();
    Registry &r = Reg();
    return index < r.ops.size() ? &r.ops[index] : nullptr;
}

} // namespace brain
