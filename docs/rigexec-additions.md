# Proposed rigExec additions: four blend ops

Blended animation happens inside rigExec; the brain only decides weights
and timing and writes them as host inputs. For that the rig needs four ops
it does not have. This page specifies them for the usdRig stack. They are
additions: no existing rigExec schema, op or file field changes meaning.

What exists in this repository, and how far it is verified:

| Piece | Where | State |
|---|---|---|
| The math, free of rigExec | `libs/brainRigOps/kernels.{h,cpp}` | built; `brainRigOpsKernels` checks it against values worked by hand and independent code |
| The four ops as a rigExec op library (name space `brain`) | `libs/brainRigOps/ops.{h,cpp}` | built against the SDK; `brainRigOpsOps`: accepted by the registry, payloads saved and read back, run in a compiled rigExec program, driven by a brain |
| The ops in a baked `.rigexec` | `brainRigOpsRigexec` | **not possible today**: opened and published, never run; see [what blocks it](#what-usdrig-has-to-add) |
| A codeless schema for authoring them | `libs/brainRigOps/schema.usda` | a **proposal**: not registered, not installed, never loaded by OpenUSD |
| Scene translation, native and frozen evaluation, bake | usdRig | **not written** |

The library uses the name space `brain` because it lives here. Moved into
usdRig the ops would be `rig:ClipPlayer` and so on; nothing else changes.

## Conventions shared by the four

- An **avar list** is a `std:DoubleArray`: one double per avar, in an
  order fixed when the rig is compiled. The ops never see avar names.
- Scalars the brain drives are plain `std:Double` and `std:Int` inputs, so
  each maps to one host input a `.brainexec` can name by index.
- Results are a pure function of inputs, settings and (for two ops) the
  state of earlier evaluations: double arithmetic in a fixed order, with
  `floor` and `sqrt` the only library calls. No clock, no randomness.
- An input that is not finite fails the evaluation with the op's name.

## RigExecClipPlayer (`brain:ClipPlayer`)

Plays a clip's avar curves at a time the host sets, instead of at stage
time.

| Port | Type | Dir | |
|---|---|---|---|
| `time` | `std:Double` | in | seconds; any value, wrapped by the loop mode |
| `weight` | `std:Double` | in, optional | passed through to `weightOut`; 1 when unfed |
| `values` | `std:DoubleArray` | out | one value per avar of the clip |
| `weightOut` | `std:Double` | out | the weight, for the layer that mixes the values in |
| `rootDelta` | `std:DoubleArray` (3) | out | how far the root moved since the last evaluation |

**Settings** (payload `ClipPlayerPayload`, saved with a version):

- the clip (`ClipData`): its length in seconds, and per avar a curve of
  keys `(time, value, interpolation)` with times strictly ascending. A
  key's interpolation says how it reaches the next key: `held`, `linear`,
  or `cubic` (a Hermite segment with Catmull-Rom tangents from the
  neighbouring keys, one-sided at the ends);
- the loop mode: `loop` (time wraps into [0, length)), `once` (clamped to
  [0, length]) or `pingPong` (reflected, period 2 × length);
- which three avars are the root's translation, for `rootDelta`; any may
  be absent.

**Sampling.** Before a curve's first key its first value; after its last
key its last; exactly a key's value at a key's time.

**Root delta.** `sample(now) − sample(last) + wraps × (sample(length) −
sample(0))` per root avar, where `wraps` is the number of whole passes
through the clip's end between the last time and this one (negative
backwards; `loop` only). Zero on the first evaluation.

**State**: the time of the last evaluation. Because of it the op is
`OwnerThread`: it runs on the evaluating thread and on every evaluation.
A host that rolls back restores it with the rest of the rig's op state.

**Where the curves come from** is the bake's business: an anim layer's
children, or a `UsdSkelAnimation` mapped to avars, sampled into keys. The
op consumes arrays.

## RigExecBlendSpace (`brain:BlendSpace`)

Clips of one avar list placed at points of a one- or two-dimensional
parameter space, blended by where the parameter is.

| Port | Type | Dir | |
|---|---|---|---|
| `time` | `std:Double` | in | seconds of the blend space's own cycle |
| `weight` | `std:Double` | in, optional | passed through |
| `paramX` | `std:Double` | in | the parameter, or its first component |
| `paramY` | `std:Double` | in, optional | its second component; 0 when unfed |
| `values` | `std:DoubleArray` | out | the blended avars |
| `weightOut` | `std:Double` | out | |
| `sampleWeights` | `std:DoubleArray` | out | the weight each sample got, for taps and debugging |

The parameter is two scalar inputs, not one vector, because a host input
is a scalar: the brain writes a `float2` slot to two host inputs.

**Settings** (`BlendSpacePayload`): dimensions (1 or 2), the cycle
`length` in seconds and its loop mode, per sample a point and a clip, and
in two dimensions a triangulation of the points as index triples.

**Weights.** One dimension: the two samples around the parameter share
the weight linearly; at or beyond an end the end sample has it all. Two
dimensions: inside a triangle, the barycentric coordinates of its
corners; outside every triangle, the parameter is moved to the nearest
point on any triangle edge. Weights are never negative and sum to 1. The
triangulation is data: the bake computes it (Delaunay), or usdRig may
instead fill sample weights from its existing RBF
(`rigExecMath/rbf.h`); the op does not triangulate.

**One phase.** `phase = wrap(time) / length`, and sample *i* is read at
`phase × length_i`: a walk and a run of different lengths stay in step
inside the blend space, as clips of a brain's sync group do outside it.

No state; `Pure`.

## RigExecAvarMask (`brain:AvarMask`)

A layer over a base with a weight per avar, so an upper-body layer can
fade in down the spine. Optional: hard masks already work by omission.

| Port | Type | Dir | |
|---|---|---|---|
| `base` | `std:DoubleArray` | in | |
| `layer` | `std:DoubleArray` | in | the same size |
| `mask` | `std:DoubleArray` | in, optional | per-avar weights; 1 everywhere when unfed |
| `weight` | `std:Double` | in, optional | 1 when unfed |
| `out` | `std:DoubleArray` | out | `base + (layer − base) × mask × weight` |

This is `rigExec:blend = replace` with the influence multiplied per avar.
A `combine` (additive) variant is `base + layer × mask × weight`; it is
not in the library and would be a setting. No state; `Pure`.

## RigExecInertialize (`brain:Inertialize`)

Hides a pose jump: at a switch it takes each avar's offset and velocity
from the old pose and decays them to zero over the blend time.

| Port | Type | Dir | |
|---|---|---|---|
| `in` | `std:DoubleArray` | in | the pose, which may jump |
| `trigger` | `std:Int` | in | a pulse number |
| `duration` | `std:Double` | in | seconds of the blend the next pulse starts |
| `deltaTime` | `std:Double` | in | seconds since the last evaluation |
| `out` | `std:DoubleArray` | out | the pose plus the decaying offsets |

**The pulse.** A blend starts on an evaluation where `trigger` differs
from the value last seen and is not 0. The brain writes a new non-zero
number per switch and holds it for the blend; when it lets go the input
returns to its authored 0, which starts nothing. Evaluating twice on one
number blends once. Level-triggering on a bool would blend again on every
evaluation of the tick.

**At a pulse**, per avar: `x0 = lastOut − in` and `v0 = (lastOut −
prevOut) / deltaTime` (0 with fewer than two outputs so far). Then:

- a `v0` that carries the offset further from zero is dropped;
- the blend is shortened so the curve does not cross zero:
  `T = min(duration, −5 x0 / v0)`;
- `a0 = (−8 v0 T − 20 x0) / T²`, kept from pulling away from zero;
- the offset is the quintic
  `x(t) = x0 + v0 t + a0/2 t² + C t³ + B t⁴ + A t⁵` with
  `A = −(a0 T² + 6 v0 T + 12 x0) / 2T⁵`,
  `B = (3 a0 T² + 16 v0 T + 30 x0) / 2T⁴`,
  `C = −(3 a0 T² + 12 v0 T + 20 x0) / 2T³`,
  which reaches zero offset, velocity and acceleration at `T`.

`out = in + x(t)`, and `t` advances by `deltaTime` after each
evaluation. On the evaluation of the pulse the output is the previous
output, bit for bit; from `T` on it is the input, bit for bit. A pulse
during a blend starts over from the current output. With no output yet,
no offset or a duration of 0 there is nothing to blend.

**State**: per avar the curve, its time and the last two outputs; and the
last trigger value. `OwnerThread`. As with cloth, a replay records it or
rolls it back with the rig.

`deltaTime` is an input and not derived from stage time because the op
runs at the brain's tick in a game and at the playback rate in a DCC. A
rig authors it to its brain's tick, or a host feeds it.

## How the brain drives them

A `.brainexec` names host inputs by index. For these ops the scene walk
resolves:

| Brain | Host input of | Written |
|---|---|---|
| LayerDrive `brain:clip` | the op's `inputs:time` | the clip's time in seconds, every tick the drive writes |
| | its `inputs:weight` | the drive's influence |
| LayerDrive `brain:param` | a blend space's `inputs:paramX`, `inputs:paramY` | the slot's components |
| Transition `brain:blendMode = inertialize` | an inertializer's `inputs:trigger`, `inputs:duration` | a pulse number and the blend time, held for the blend |

The clip's length is read at the scene walk and stored in the
`.brainexec`; the brain wraps time itself, so the op's own wrap is a
no-op for brain-driven clips and matters only for a host that feeds raw
time. [tick.md](tick.md#clips) has the brain's side exactly.

## What usdRig has to add

1. **The ops**, in rigExec or reachable from a plugin. The external op
   plugin path binds point movers only ([compat.md](compat.md#item-3-avar-ops-from-a-plugin)).
   Either the four ops move into `rigExecOps`, or usdRig gains a binder
   for property-domain external ops whose feeds include avar lists.
2. **Schemas**: `libs/brainRigOps/schema.usda` is a starting point
   (`RigExecClipPlayer`, `RigExecBlendSpace`, `RigExecAvarMask`,
   `RigExecInertialize`), with `inputs:time`, `inputs:weight`,
   `inputs:paramX`, `inputs:paramY`, `inputs:trigger`, `inputs:duration`
   as attributes a host can drive.
3. **Scene translation.** Collect an op's avar list from its relationships;
   sample a clip's source (an anim layer's children or a
   `UsdSkelAnimation`) into `ClipData`; triangulate a 2D blend space;
   connect the ops into the layer stack so their `values` reach avars with
   the layer's `rigExec:blend` and influence (the host input
   `<layer>.rigExec:influence`, a float, in today's bakes), before IK,
   constraints and springs as layers are today.
4. **In the `.rigexec`**, three things `brainRigOpsRigexec` pins as
   missing: a step per op node, so it runs; a place for an output bound
   that comes from the rig description (or declared payload fields and a
   `Field` bound, in the op); and op inputs fed by host inputs, so that
   `time`, `weight`, the parameters, `trigger` and `duration` appear in
   the file's host input table by attribute path.
5. **Clip data in the file.** The design's open check: either the
   `.rigexec` carries clip curves (the payloads here are saved through
   the op payload codec, so it can), or engines bind their own animation
   assets by index, for which `brain_get_clip_time` and the weight writes
   are enough.
6. **Op state in rollback.** The clip player's last time and the
   inertializer's blends are op state. A host that rolls a brain back
   needs to snapshot and restore the rig's op state with it.
7. **Published op outputs from the bake, and taps in the native
   evaluator.** A brain reads these ops' `weightOut`, `sampleWeights` and
   `rootDelta` as taps. A bake publishes op outputs only with the local
   patch `docs/usdrig-patches/0001-bake-authored-op-outputs.patch`
   (`rigExec:bake:opOutputs` on the `RigExecRoot`), which is not upstream;
   and the USD-bound `RigExecRigEvaluator` a DCC drives has no tap API
   (only the op-core `RigExecEvaluator` has `SetTaps`)
   ([compat.md](compat.md#still-needed-from-usdrig)).
