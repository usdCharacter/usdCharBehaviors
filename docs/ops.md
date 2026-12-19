# Brain ops

Every logic node of a brain runs one **op**: a registered `OpInfo`
(`libs/brainOps/ops.h`) with typed inputs, typed outputs, optional state and
a kernel function. An authored node names its op by string (`brain:op`); that
name is the only thing resolved through the registry, at compile time by
`brain::Compile` and again at `Brain::Create`. Registration is the only
extension mechanism, and the built-in ops register the same way an external
op does.

## Built-in ops

The table below is generated from the registry by `tools/brainOpsDoc.cpp`.
Do not edit it by hand: after adding, removing or changing a built-in op,
run

```sh
cmake --build <build dir> --target updateOpsDoc
```

and commit the result. The ctest `docsOpsTableCurrent` regenerates the table
and fails when this page differs from it.

Reading the table:

- **Inputs** are listed in input order as `name: type = default`. An input
  the brain leaves unconnected takes the default.
- **State words** is the number of `uint32_t` words of per-instance state
  the op keeps between ticks; they are zero at start and part of a snapshot.
- **Breaks cycles** marks an op whose outputs this tick depend only on its
  state: the compiler lets a connection cycle pass through it, and the
  runtime publishes its outputs before any op runs.
- Value types are those of `brain::ValueType`: bool, int, float, float2,
  float3, quatf, event.

<!-- BEGIN GENERATED OP TABLE: brainOpsDoc writes this, do not edit -->

52 ops. Limits: at most 4 inputs and 3 outputs per op.

| Op | Version | Inputs (name: type = default) | Outputs | State words | Notes |
|---|---|---|---|---|---|
| `math.add` | 1 | `a`: float = 0<br>`b`: float = 0 | `result`: float | 0 | `a + b` |
| `math.sub` | 1 | `a`: float = 0<br>`b`: float = 0 | `result`: float | 0 | `a - b` |
| `math.mul` | 1 | `a`: float = 0<br>`b`: float = 0 | `result`: float | 0 | `a * b` |
| `math.div` | 1 | `a`: float = 0<br>`b`: float = 0 | `result`: float | 0 | `a / b`; 0 when `b` is 0 |
| `math.min` | 1 | `a`: float = 0<br>`b`: float = 0 | `result`: float | 0 | the smaller of `a` and `b` |
| `math.max` | 1 | `a`: float = 0<br>`b`: float = 0 | `result`: float | 0 | the larger of `a` and `b` |
| `math.abs` | 1 | `a`: float = 0 | `result`: float | 0 | magnitude of `a` |
| `math.neg` | 1 | `a`: float = 0 | `result`: float | 0 | `-a` |
| `math.clamp` | 1 | `a`: float = 0<br>`min`: float = 0<br>`max`: float = 1 | `result`: float | 0 | `a` limited to [`min`, `max`] |
| `math.lerp` | 1 | `a`: float = 0<br>`b`: float = 0<br>`t`: float = 0 | `result`: float | 0 | `a + (b - a) * t`; `t` is not clamped |
| `math.select` | 1 | `condition`: bool = false<br>`a`: float = 0<br>`b`: float = 0 | `result`: float | 0 | `a` when `condition`, else `b` |
| `vec.length2` | 1 | `a`: float2 = (0, 0) | `result`: float | 0 | Euclidean length |
| `vec.length3` | 1 | `a`: float3 = (0, 0, 0) | `result`: float | 0 | Euclidean length |
| `vec.make2` | 1 | `x`: float = 0<br>`y`: float = 0 | `result`: float2 | 0 | (`x`, `y`) |
| `vec.make3` | 1 | `x`: float = 0<br>`y`: float = 0<br>`z`: float = 0 | `result`: float3 | 0 | (`x`, `y`, `z`) |
| `vec.break2` | 1 | `a`: float2 = (0, 0) | `x`: float<br>`y`: float | 0 | the two components |
| `vec.break3` | 1 | `a`: float3 = (0, 0, 0) | `x`: float<br>`y`: float<br>`z`: float | 0 | the three components: a float3 split across three per-avar bindings |
| `vec.scale2` | 1 | `a`: float2 = (0, 0)<br>`b`: float = 0 | `result`: float2 | 0 | `a * b`, per component |
| `vec.scale3` | 1 | `a`: float3 = (0, 0, 0)<br>`b`: float = 0 | `result`: float3 | 0 | `a * b`, per component |
| `vec.add3` | 1 | `a`: float3 = (0, 0, 0)<br>`b`: float3 = (0, 0, 0) | `result`: float3 | 0 | `a + b`, per component |
| `compare.less` | 1 | `a`: float = 0<br>`b`: float = 0 | `result`: bool | 0 | `a < b` |
| `compare.lessEqual` | 1 | `a`: float = 0<br>`b`: float = 0 | `result`: bool | 0 | `a <= b` |
| `compare.greater` | 1 | `a`: float = 0<br>`b`: float = 0 | `result`: bool | 0 | `a > b` |
| `compare.greaterEqual` | 1 | `a`: float = 0<br>`b`: float = 0 | `result`: bool | 0 | `a >= b` |
| `compare.equal` | 1 | `a`: float = 0<br>`b`: float = 0 | `result`: bool | 0 | `a == b`, exact |
| `compare.notEqual` | 1 | `a`: float = 0<br>`b`: float = 0 | `result`: bool | 0 | `a != b`, exact |
| `bool.and` | 1 | `a`: bool = false<br>`b`: bool = false | `result`: bool | 0 | `a and b` |
| `bool.or` | 1 | `a`: bool = false<br>`b`: bool = false | `result`: bool | 0 | `a or b` |
| `bool.xor` | 1 | `a`: bool = false<br>`b`: bool = false | `result`: bool | 0 | exactly one of `a`, `b` |
| `bool.not` | 1 | `a`: bool = false | `result`: bool | 0 | `not a` |
| `bool.fromEvent` | 1 | `a`: event = not fired | `result`: bool | 0 | true on the tick the event fires |
| `timer.elapsed` | 1 | `a`: bool = false | `result`: float | 1 | seconds `a` has been true, counted in ticks (one tick's worth on the first true tick); 0 while false. The count saturates, it does not wrap |
| `edge.rising` | 1 | `a`: bool = false | `result`: bool | 1 | true for one tick when `a` goes false to true |
| `edge.falling` | 1 | `a`: bool = false | `result`: bool | 1 | true for one tick when `a` goes true to false |
| `bool.latch` | 1 | `set`: bool = false<br>`reset`: bool = false | `result`: bool | 1 | `set` turns it on, `reset` turns it off; `reset` wins |
| `delay.bool` | 1 | `a`: bool = false | `result`: bool | 1 | `a` of the previous tick; false on the first tick. Breaks cycles |
| `delay.float` | 1 | `a`: float = 0 | `result`: float | 1 | `a` of the previous tick; 0 on the first tick. Breaks cycles |
| `random.uniform` | 1 | `min`: float = 0<br>`max`: float = 1 | `result`: float | 0 | uniform between `min` and `max`, a new value every tick; a pure function of seed, tick and node |
| `random.chance` | 1 | `probability`: float = 0 | `result`: bool | 0 | true with the given probability, drawn anew every tick; a pure function of seed, tick and node |
| `fresh.bool` | 1 | `value`: bool = false<br>`maxAge`: float = 0 | `result`: bool | 0 | true when the slot feeding `value` was written at most `maxAge` seconds ago; false for a slot never written; a wire or constant is always fresh |
| `confident.bool` | 1 | `value`: bool = false<br>`min`: float = 0 | `result`: bool | 0 | true when the confidence of the slot feeding `value` is at least `min`; a wire or constant has confidence 1 |
| `fresh.float` | 1 | `value`: float = 0<br>`maxAge`: float = 0 | `result`: bool | 0 | true when the slot feeding `value` was written at most `maxAge` seconds ago; false for a slot never written; a wire or constant is always fresh |
| `confident.float` | 1 | `value`: float = 0<br>`min`: float = 0 | `result`: bool | 0 | true when the confidence of the slot feeding `value` is at least `min`; a wire or constant has confidence 1 |
| `fresh.float2` | 1 | `value`: float2 = (0, 0)<br>`maxAge`: float = 0 | `result`: bool | 0 | true when the slot feeding `value` was written at most `maxAge` seconds ago; false for a slot never written; a wire or constant is always fresh |
| `confident.float2` | 1 | `value`: float2 = (0, 0)<br>`min`: float = 0 | `result`: bool | 0 | true when the confidence of the slot feeding `value` is at least `min`; a wire or constant has confidence 1 |
| `fresh.float3` | 1 | `value`: float3 = (0, 0, 0)<br>`maxAge`: float = 0 | `result`: bool | 0 | true when the slot feeding `value` was written at most `maxAge` seconds ago; false for a slot never written; a wire or constant is always fresh |
| `confident.float3` | 1 | `value`: float3 = (0, 0, 0)<br>`min`: float = 0 | `result`: bool | 0 | true when the confidence of the slot feeding `value` is at least `min`; a wire or constant has confidence 1 |
| `math.sin` | 1 | `a`: float = 0 | `result`: float | 0 | sine of `a` radians; deterministic: computed in double with + - * / and floor only, rounded once to float |
| `math.cos` | 1 | `a`: float = 0 | `result`: float | 0 | cosine of `a` radians; deterministic, as `math.sin` |
| `math.atan2` | 1 | `y`: float = 0<br>`x`: float = 0 | `result`: float | 0 | angle of (`x`, `y`) in radians, in [-pi, pi]; 0 for (0, 0); deterministic, as `math.sin` |
| `math.wrap` | 1 | `a`: float = 0<br>`min`: float = 0<br>`max`: float = 1 | `result`: float | 0 | `a` moved by whole periods of `max - min` into [`min`, `max`), e.g. an angle into [-180, 180) or a phase into [0, 1); `a` unchanged when `max <= min` |
| `rotation.integrate` | 1 | `angularVelocity`: float3 = (0, 0, 0) | `result`: float3 | 4 | the orientation that `angularVelocity` (radians per second about the parent's x, y, z) turns to, tick by tick from no rotation, as rigExec XYZ Euler degrees (rx, ry, rz), R = Rz Ry Rx; rz is 0 at ry = +-90. Kept as a quaternion, so a ball rolls in any direction without its angles fighting; deterministic, as `math.sin` |

<!-- END GENERATED OP TABLE -->

Notes that apply to several ops:

- The float ops work on single floats; there are no implicit conversions.
  A node input fed by a value of another type is a compile error
  (`type-mismatch`).
- `fresh.*` and `confident.*` read the metadata of the **slot** feeding
  their `value` input (see "Run the op list" in [tick.md](tick.md)). The
  value itself is ignored. A slot that was never written is infinitely old:
  `fresh.*` is false for it whatever `maxAge` is, an infinite one included,
  and its confidence is the default 1. A channel slot is written on every
  tick (with the channel's default when nobody pushed), so it is always
  fresh; staleness is something tap and sensor slots show.
- `random.*` draw from `RandomUnit(seed, tick, node, stream)`, a
  counter-based generator: the result depends only on the instance seed, the
  tick number and the node's index in the program, so it is the same after a
  restore and in a replay, and two random nodes in one brain differ.
- `timer.elapsed` counts ticks and multiplies by the tick length, so it is
  exact in ticks and never drifts. The count stops at 2³² − 1 ticks
  instead of wrapping to 0 (over two years at 60 Hz). The output is a
  float of seconds, which holds every count up to 2²⁴ ticks (77 hours at
  60 Hz) and moves in larger steps beyond.
- A NaN an op returns is stored as the quiet NaN `0x7fc00000`, whatever
  pattern the CPU produced ([tick.md](tick.md#determinism)); an op that
  receives a NaN receives that pattern.

## What an op may do

A kernel has this signature:

```cpp
void Kernel(const brain::OpContext &ctx, const brain::Value *in, brain::Value *out);
```

`in` holds `inputCount` values of the declared types; `out` receives
`outputCount` values, which the kernel must fill with the declared types.
`ctx` carries the tick length `dt`, the instance `seed`, the `tick` number,
the op's `node` index, its `state` words, and per input the age (in ticks)
and confidence of the slot behind it. The age of a slot that was never
written is `UINT64_MAX`; a kernel that turns ages into seconds must treat
that value as "never", as `fresh.*` does.

The determinism contract binds every kernel:

- no clock, no global or static mutable state, no allocation;
- the only memory between ticks is `ctx.state`, `stateWords` words, zero at
  start; store a float through its bit pattern;
- the same inputs, state and context must give bit-identical outputs. Keep
  float math in single precision and in a fixed order; of the math library,
  only `sqrt` is safe to call, since other functions are not correctly
  rounded on every platform;
- randomness comes from `brain::RandomUnit(ctx.seed, ctx.tick, ctx.node,
  stream)` and nowhere else;
- leave unused components of an output zero (build values with the
  `Value::Float`, `Value::Bool`, … constructors), so equal values stay
  bitwise equal.

Limits: at most 4 inputs (`kOpMaxInputs`), at most 3 outputs
(`kOpMaxOutputs`), at least 1 output, at most 255 state words.

## Register an external op

Fill an `OpInfo` and pass it to `brain::RegisterOp` before any program is
compiled or loaded:

```cpp
#include "brainOps/ops.h"

namespace {

// result = a * a
void Square(const brain::OpContext &, const brain::Value *in, brain::Value *out)
{
    out[0] = brain::Value::Float(in[0].f[0] * in[0].f[0]);
}

} // namespace

bool RegisterMyOps()
{
    brain::OpInfo op;
    op.name = "my.square";             // namespace your names: "<vendor>.<op>"
    op.version = 1;
    op.inputCount = 1;
    op.inputTypes[0] = brain::ValueType::Float;
    op.inputDefaults[0] = brain::Value::Float(0);
    op.inputNames[0] = "a";
    op.outputCount = 1;
    op.outputTypes[0] = brain::ValueType::Float;
    op.outputNames[0] = "result";
    op.kernel = Square;
    return brain::RegisterOp(op);
}
```

Rules, as `RegisterOp` enforces them:

- It returns false, registering nothing, when the name is empty or already
  taken, the kernel is null, the op has no output, or the input or output
  count is over the limit. The built-in ops are registered before the
  first call of any registry function returns, so their names are always
  taken and an external op cannot replace a built-in.
- The registry copies the name; the other strings in `OpInfo` (input and
  output names) are kept as pointers and must outlive the registry, so use
  string literals.
- Set `inputDefaults[k]` to a value of `inputTypes[k]`. A default-constructed
  `Value` is a float 0, which is wrong for a bool or vector input.
- The registry locks itself: `RegisterOp`, `FindOp`, `GetOp` and
  `GetOpCount` may be called from any threads at once, and a returned
  `OpInfo` pointer stays valid for the life of the process. Lookups happen
  when a program is compiled or an instance is created, never in a tick.
  Still register before the first `Compile`, `brain_load` or
  `Brain::Create` of a program that uses the op: one compiled or created
  earlier does not know it.

**The registry must match on both sides.** A program stores op names and
versions, not kernels. The process that compiles a brain and the process
that runs it must both register the op, with the same name, version, input
and output types and state size; `Brain::Create` refuses a program whose op
the registry lacks, whose op version differs, that feeds an op more inputs
than it takes, whose input or output types differ, or whose total of op
state words is not the sum of what the registered ops declare (so a
changed state size is refused too; raise the version with it all the
same). An
engine plugin that ships external ops registers them before `brain_load`;
the C API has no registration call, so that code is C++ linked into the
plugin beside `usdBrain::brain_c_static`, or into the same binary as the
static libraries. (An op registered in the executable is not seen by a
separately loaded `brain_c` shared library, which carries its own registry.)

### A stateful op

Declare the words and use `ctx.state`:

```cpp
// Counts the ticks its input has been true; resets when it goes false.
void HeldTicks(const brain::OpContext &ctx, const brain::Value *in, brain::Value *out)
{
    ctx.state[0] = in[0].i ? ctx.state[0] + 1 : 0;
    out[0] = brain::Value::Float(float(ctx.state[0]));
}
// ... op.stateWords = 1;
```

### A cycle-breaking op

An op that may sit on a feedback loop sets `breaksCycle` and provides two
functions. `emit` writes the outputs from state alone, before the op list
runs (its `in` holds the op's defaults, not live inputs); `kernel` then runs
at the op's place in the list and stores the next state (what it writes to
`out` is discarded). Such an op needs at least one state word; `RegisterOp`
refuses it otherwise. `delay.bool` and `delay.float` in `ops.cpp` are the
model.

### Versions

`OpInfo::version` starts at 1. Raise it when an op's behaviour, inputs,
outputs or state layout change. There is no per-op upgrader yet, so only
the registered version is usable anywhere:

- the compiler refuses a node authored for any other version with
  `unknown-op`. For an older one the message says which version the node
  was authored for, which one the registry has, and that op upgrades are
  not supported yet; a newer one, or version 0, is reported as before;
- a program records the version of each op, and `Brain::Create` creates an
  instance only when it equals the registered version, so a `.brainexec`
  compiled before the change is refused until it is recompiled.
