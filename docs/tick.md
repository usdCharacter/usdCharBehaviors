# The tick

One `Brain` ticks one character's compiled `Program` on a fixed step. This
page is the order of one tick and every convention the runtime follows,
taken from `libs/brainRuntime/runtime.h` and checked against the
implementation (`tick.cpp`, `rig.cpp`, `runtime.cpp`, `snapshot.cpp`). Where
a rule is exact to the tick, the tick numbers are spelled out.

## Time

- A tick is `1 / tickRate` seconds (`Brain::GetDt`, a float). `tickRate` is
  in (0, 1000] Hz. There is no variable step and no wall clock.
- `GetTick()` is the number of ticks run: 0 after `Create`, and the first
  `Tick()` is **tick 1**. The tick counter increments before anything else
  in a tick, so "on tick T" below means during the T-th call.
- Every authored time is stored in ticks. The compiler converts seconds with
  round-to-nearest of `seconds * tickRate`, minimum 0. A sensor's rate
  becomes `periodTicks = round(tickRate / rate)`, minimum 1.

## Between ticks: what the caller pushes

These calls only queue; nothing is evaluated until the next `Tick()`.

| Call | Queues | Refused (returns false) when |
|---|---|---|
| `PushInput(channel, source, value)` | one value per (channel, source); a later push from the same source to the same channel replaces the earlier one | bad index, an Out channel, a disabled source, a value whose type is not the channel's, a non-finite value |
| `PushDrag(rigInput, value, held)` | one pending drag sample per rig input; the last one before the tick wins | held: an unknown value type, a non-finite value, a type that cannot be written to the input's host kind, or (for an input no output targets) a type with no host kind. Release: the input has no drag behind it and no output targets it |
| `FeedTap(tap, value)` | reduced on arrival into the tap's accumulator | bad index, a value whose type is not the tap slot's, a non-finite value |

A refused call changes nothing: what was queued before it stays queued.

**Non-finite values.** A value is non-finite when one of the float
components its type uses is a NaN or an infinity. `PushInput`, `PushDrag`
(held) and `FeedTap` refuse such a value, and a sensor answer with one, or
with a non-finite confidence, is dropped as if the host had not answered
(step 6). Components the type does not use are not looked at, and Bool, Int
and Event values carry no float. The check is at the boundary only: a value
the brain computes itself (an op dividing by a tiny number, a `Sum` slot
overflowing) is not filtered.

Values that come from outside are canonicalised: components a type does not
use are zeroed and a bool or event becomes 0 or 1, so equal values are
bitwise equal.

## One tick, in order

```
1  sample inputs      channels arbitrated, drags sampled
2  read taps          tap accumulators and last tick's sensor answers land in slots
3  run ops            the op list in order; slot writes go to a pending buffer
4  goals, machines    the winning goal, then state machines, parents first
5  commit             pending slot writes land; the manip held slot is set
6  write the rig      locomotion, rig inputs, a commit if any was touched, events, sensor queries
```

The host then evaluates the rig and feeds taps for the next tick.

Which slot values each step sees:

- Ops, goal scores and transition guards (steps 3 and 4) read slots as they
  stand after steps 1 and 2: this tick's channel, tap and sensor values, and
  **last tick's** slot writes.
- Rig bindings, layer drives, locomotion, event triggers and event payloads
  (step 6) read slots after step 5: they see **this tick's** slot writes.
- Wires (op outputs) hold this tick's values from step 3 on.

### 1. Sample inputs

**Upstream.** For every enabled source linked with `SetUpstream`, each
matched In channel takes the mind's Out channel slot as a push from that
source (replacing a `PushInput` from the same source to the same channel).
An Event In channel takes the mind's value as "is it true". The caller must
have ticked the mind first.

**Arbitration.** For each In channel, among the sources that pushed since
the last tick:

1. The *top* source is the one with the highest `priority`; among equal
   priorities, the lowest source index.
2. The top source's `arbitration` rule decides the value:

| Rule | Value |
|---|---|
| `Override` | the top source's push |
| `Max` | the componentwise maximum over **every** pushing source, whatever its priority (Int: the largest; Bool and Event: logical or). A Quatf channel falls back to `Override` |
| `Blend` | the equal-weight average of the pushes from the sources that share the top priority (Quatf: normalised lerp, signs aligned to the first). Bool, Int and Event channels fall back to `Override` |

3. A channel nobody pushed takes its `defaultValue`.
4. A channel with a range clamps each component to `[rangeMin, rangeMax]`
   (float types except Quatf).
5. The value is written to the channel's slot. The slot's meta is stamped
   on **every** tick, pushed or not: tick = this tick, confidence 1, source
   = the top source, or `kNone` when the default was used.
6. The pushes are cleared.

A channel therefore writes its slot on every tick, with its default when
nobody pushed. Two consequences: a channel slot is always fresh to a
`fresh.*` op (its age is 0), and in a slot with a merge rule the channel is
always the tick's first writer, its default included
([slot writers](#slot-writers-and-merge-rules)). A brain with In channels
and no source at all is legal (the compiler warns `no-sources`): every
channel then takes its default on every tick.

Because pushes are cleared, an Event channel is 1 for exactly the one tick
after a push and falls back to its default on the next.

**Drags.** Pending `PushDrag` samples are taken here, so step 5's held flag
and step 6's override see the same sample. A held sample starts or updates
the override. A release moves a held input to *releasing*, or, when
`manipReleaseBlendTicks` is 0, ends the override at once.

### 2. Read taps and sensor answers

**Taps.** A tap fed since the last tick writes its accumulator to its slot,
taps in tap order: meta tick = this tick, confidence = the tap's
`confidence`. A tap nobody fed keeps its slot and meta, so its age grows and
a `fresh.*` op can see it go stale.

Several feeds of one tap between two ticks (an array output) are reduced as
they arrive:

| `reduce` | Result |
|---|---|
| `Latest` | the last value fed |
| `Any` | true if any value was true, in the slot's type (a float slot gets 1 or 0) |
| `All` | true if every value was true, in the slot's type |
| `Min`, `Max` | the smallest or largest value. Float types compare their **first component** and keep the whole value; Bool and Int compare the integer |

**Sensors.** An answer taken by the previous tick's query (step 6) lands in
the sensor's result slot with the confidence the host gave, sensors in
sensor order, after the taps.

### 3. Run the op list

- Ops whose `OpInfo::breaksCycle` is set (the delays) publish their outputs
  first, from state alone, so an op earlier in the list can read a delay
  that is stored later in the list.
- Then every op runs once in program order, which the compiler made a
  dependency order. An input left unconnected takes the op's default.
- For an input fed by a slot, the op also gets the slot's **age** (this tick
  minus the tick it was last written) and **confidence**. A wire or a
  constant has age 0 and confidence 1. A slot that was **never written**
  (meta tick 0) is infinitely old: its age is `UINT64_MAX`, and `fresh.*`
  is false for it whatever the limit, an infinite limit included. Its
  confidence is the default 1. A channel slot is written on every tick, so
  it is never in that state after tick 1 and always has age 0.
- An op's context is `dt`, the instance seed, the tick number, its own index
  and its state words. Nothing else: no clock, no global state.
- After the last op, every `SlotWrite` source is read into a pending buffer.
  Nothing is written to a slot yet.

### 4a. Goals

Skipped when the program has no goals. Otherwise:

- Each goal's score is its score ref times its `weight`. The best goal is
  the highest score **above zero**; ties go to the lowest index.
- If no goal scores above zero, or the best is already the current goal,
  nothing changes.
- A current goal is kept for `commitTicks` ticks after it was picked: picked
  on tick T, it can be replaced on tick T + commitTicks at the earliest.
- On a switch, the goal's `enterState` is forced: its machine exits its
  current state and enters that one **with no blend**, through the same
  exit and enter path as a transition. It is not a transition and
  `GetFiredTransitions` does not list it. If that machine's parent state is
  not active, the state is only remembered for the machine's next resume.

A goal does not hold its state: ordinary transitions may leave it on the
same or a later tick, and the goal is not re-forced until the winner changes.

### 4b. State machines

Machines reachable from the entry machine step parents before children.
A machine whose parent state is not active is skipped. For each:

1. An active cross-fade advances by one tick and ends when it has run its
   `blendTicks`.
2. Up to `maxTransitionsPerTick` times: stop if the state has been active
   for fewer than `minTicks`; stop if a non-interruptible cross-fade is
   running; otherwise take the first transition in the state's list whose
   guard is absent or true. The list is in check order: priority high to
   low, then authored order, with `fromAny` transitions already merged in.
3. The state's tick count goes up by one.

Taking a transition: the old state exits (its `onExit` outputs pulse for
this tick, and its child machine, if any, is deactivated, exiting that
machine's active state the same way); the new state is entered with a tick
count of 0; a cross-fade starts if the transition's mode is `Crossfade` and
`blendTicks` > 0; the transition is appended to `GetFiredTransitions`.

Entering a state with a child machine: the child restarts at its initial
state when the state has `resetOnEnter` or the child never ran; otherwise it
resumes the state it was last in, with that state's tick count, and so do
the machines below it (deep history).

**The `minTicks` boundary.** A state entered on tick E is checked with a
tick count of k on tick E + k. So it can be left on tick **E + minTicks** at
the earliest, and with `minTicks` 0 on the very tick it was entered, as part
of a chain when `maxTransitionsPerTick` allows more than one. Initial states
count as entered on tick 1.

**Blend timing.** A transition taken on tick T with `blendTicks` N has
progress k / N on tick T + k:

| Tick | Progress | `IsBlending` |
|---|---|---|
| T | 0 (the state left still has full weight) | true |
| T + k, 0 < k < N | k / N, shaped by the curve | true |
| T + N | done, the state entered has full weight | false |

A non-interruptible cross-fade allows the next transition on tick T + N.
There is **one cross-fade per machine**: a transition taken during a
cross-fade replaces it, and the state that was fading out drops to zero.

Curves, with t = progress: `Linear` t; `Smoothstep` t²(3 − 2t); `EaseIn`
t²; `EaseOut` 1 − (1 − t)².

### 5. Commit slot writes

Pending slot writes land in table order, then the manip held slot, if the
program names one, is written with whether any rig input is being held by a
drag (as sampled in step 1). Both go through the merge rules below.

#### Slot writers and merge rules

A slot has five kinds of writers, and within one tick they write in this
fixed order:

1. In channels, in channel order (step 1; every tick, pushed or not);
2. taps that were fed, in tap order (step 2);
3. sensor answers, in sensor order (step 2);
4. slot writes, in table order (step 5);
5. the manip held flag (step 5).

The **first writer of a tick assigns** the slot: its value replaces whatever
earlier ticks left, and the slot's meta becomes tick = this tick, the
writer's confidence (1 for a channel, a slot write and the held flag; the
tap's or the answer's otherwise) and the writer's source (the top source
for a channel, else `kNone`). **Every later writer of the same tick
combines** with what the slot holds by the slot's rule:

| `merge` | Combination |
|---|---|
| `Max` | componentwise maximum (Bool, Event: or) |
| `Or` | logical or of "is it true", in the slot's type |
| `Sum` | componentwise sum; Int wraps; Bool, Event: or |
| `None` | the later writer replaces the earlier. The compiler allows a slot without a merge rule one writer (`slot-writers`), so this happens only in a program from elsewhere |

A merged slot's confidence is the **smallest** of its writers', and its
source stays only when every writer named the same one, else it is `kNone`.

The rule is about writers, not kinds: two taps into one `Or` slot give
"either is true", a channel and a slot write into one `Sum` slot add up, and
a tap, a sensor answer and a slot write into one slot all combine. Things to
know:

- Merging is **within one tick**. Nothing accumulates across ticks: the
  next tick's first writer starts over.
- A channel is the first writer of its slot on every tick, **with its
  default when nobody pushed**. A `Sum` slot fed by a channel and a slot
  write is therefore `default + write` on a tick without a push, not the
  write alone.
- Slot writes land at the end of the tick. Ops, goal scores and guards
  (steps 3 and 4) see a merge slot with only what steps 1 and 2 wrote on
  this tick (or, when nothing did, last tick's final value); the rig
  writes, events and Out channels of step 6 see every writer.
- A tap that was not fed and a sensor that did not answer are not writers
  on that tick.

### 6. Write the rig

#### Output activation

Every output gets an activation weight in [0, 1] for the tick:

- An output no state names (`always`) is 1 on every tick.
- A state holds its `onEnter` **and** `onUpdate` outputs at 1 for as long as
  it is active. The runtime does not distinguish the two lists.
- A state's `onExit` outputs are 1 for the single tick on which it exits.
- During a cross-fade the state left fades 1 → 0 and the state entered
  0 → 1 along the curve. An output both states hold stays at 1.
- A nested machine's outputs are scaled by its parent state's weight. The
  machine under a state that is fading out fades with it, frozen at the
  state it was in.
- Several holders of one output take the maximum.

An output is *active* when its activation is above 0. Two consequences of
the blend timing: on the tick a cross-fade starts, the outputs of the state
entered are not yet active (progress 0), and those of the state left are
still fully active; with no cross-fade the switch is complete on the
transition's own tick.

#### Locomotion

For each active Locomotion output, in output order:

- The move ref (Float2 as x, z on the ground plane, or Float3) is scaled by
  `maxSpeed`, and its length is clamped to `maxSpeed`.
- The output's velocity moves toward that by at most `maxAccel * dt` per
  tick.
- `Capsule` mode calls `Host::MoveCapsule(velocity, dt)` on every tick it is
  active, including with a zero velocity.
- `Procedural` mode with a root input writes the velocity vector to that rig
  input, through the rig-input path below. The root input's kind is
  `vec3d`, `vec3f` or `matrix4d` (the compiler and `ValidateProgram` refuse
  any other); a matrix takes the velocity as its translation, by the same
  convention as a Float3 binding.
- `RootMotion` and `Learned` compute the velocity and send it nowhere (the
  compiler warns `not-implemented`).
- `turnRate` and `deterministic` are stored, not yet applied: nothing reads
  them.
- An inactive locomotion output forgets its velocity.

See [known limitations](#known-limitations) for the other modes.

#### Rig inputs

Every rig host input that some RigBinding, LayerDrive or procedural
Locomotion output targets is written at most once per tick. The outputs of
one input are all of **one kind** (see [sharing an input](#sharing-an-input)),
and the value is:

- for RigBindings, the weighted blend of the **active** ones, see below; if
  no active binding contributed, the equal-weight blend of the last values
  of inactive bindings with `holdOnExit`;
- for LayerDrives, the largest influence among the drives still writing;
- for procedural Locomotions, the velocity of the lowest-numbered active
  one.

If none exists and the last action on the input was a write, the input is
**reset once** (`Host::ResetRigInput`), which hands it back to what the rig
holds. An input with no value and no write behind it is left alone.

##### Sharing an input

Several outputs may write one rig host input only when the result is
defined. `ValidateProgram` holds the rules, so the compiler, `ReadProgram`,
`WriteProgram` and `Brain::Create` all refuse a program that breaks one, and
the runtime skips nothing silently:

| Outputs on one input | |
|---|---|
| several RigBindings whose sources have one value type, all naming one host kind | legal: they blend by weight |
| several LayerDrives naming one host kind | legal: the largest influence is written |
| several Locomotion roots naming one host kind | legal: the lowest-numbered active procedural one is written |
| outputs that name different host kinds for the input | refused: compiler `type-mismatch`, naming both outputs |
| RigBindings whose sources differ in type (a Float3 and a Quatf on one `matrix4d`) | refused: compiler `type-mismatch`; they could not blend |
| outputs of different kinds (a RigBinding and a LayerDrive, either and a Locomotion root) | refused: compiler `shared-rig-input`, naming both outputs |

Each output's own type is checked too: a RigBinding's source must be
writable to its host kind (the conversion table below), a LayerDrive's
input must be `double` or `float`, and a Locomotion's root input, when it
names one, `vec3d`, `vec3f` or `matrix4d`. A Locomotion's root input counts
as a use of that input in every mode, though only `Procedural` writes it.

`space` and `targetKind` of a RigBinding are stored, not yet applied:
**character-space conversion is not implemented**, and a binding's value is
written to its host input exactly as given, whatever `space` says. The
compiler warns `not-implemented` for `Space::Parent` only; `Character` is
the default and would otherwise warn on nearly every binding.

**RigBinding.** An active binding contributes its source value at weight
`activation × weight` (the weight ref defaults to 1; a weight of 0 or less
contributes nothing). Contributions to one input are blended as
`sum(w·v) / sum(w)`:

- One contributor passes through bit for bit, whatever its weight.
- Quatf is a normalised lerp with signs aligned to the first contributor.
- Bool and Int cannot blend: the heaviest contributor wins, ties to the
  lowest output index.

`smoothing` > 0 runs the source through a critically damped spring in tick
time before it contributes (float types only): the first active tick snaps
to the source, later ticks follow it with `omega = 2 / smoothing` and never
overshoot; a Quatf is smoothed per component with its sign aligned, then
normalised. Going inactive clears the spring.

`holdOnExit`: an inactive binding that has contributed keeps its last value
(case 2 above) until an active binding takes the input; then it lets go.
Without `holdOnExit` an inactive binding contributes nothing.

**LayerDrive.** The drive's target is its source (or its constant `value`
when it has no source), clamped to `[rangeMin, rangeMax]`, times its
activation; 0 when inactive. Its influence moves toward the target by
`(rangeMax − rangeMin) / fadeTicks` per tick; `fadeTicks` 0 snaps. An
inactive drive keeps writing while it fades and stops on the tick its
influence reaches 0; that tick resets the input instead of writing 0.

**Drags.** The drag state of an input then overrides the value above:

| State | Written |
|---|---|
| held | the dragged value replaces the brain's |
| released on tick R, `manipReleaseBlendTicks` N > 0 | ticks R … R + N − 2: `lerp(dragged, brain, k / N)` for k = 1 … N − 1; tick R + N − 1: the brain's value itself, and the override ends |
| released, N = 0 | the brain's value on tick R |

With no brain value for the input, the dragged value holds through the
release blend and its last tick resets the input. Bool and Int values, and a
dragged value whose type differs from the brain's, do not lerp: the dragged
value holds until the blend's last tick. A drag may target an input no
output writes; its host kind is then inferred from the value (Float →
double, Bool → bool, Int → int, Float3 → vec3d, Quatf → matrix4d), and the
input is forgotten once the drag is over. The brain never reads a dragged
value; its logic sees only the manip held slot.

**Conversion to the host kind** (`CanWriteHostKind` in
`libs/brainBinary/hostKinds.h`, the one table the validator, the compiler
and the runtime use):

| Brain value | Host kinds | Sent as |
|---|---|---|
| Float | `double`, `float` | the float, or its exact widening |
| Bool | `bool` | one `uint8_t`, 0 or 1 |
| Int | `int` | one `int32_t` |
| Float3 | `vec3d`, `vec3f` | three components |
| Float3 | `matrix4d` | identity rotation with the value as translation: 16 doubles, row-major, row-vector convention, translation in elements 12–14 |
| Quatf | `matrix4d` | the rotation of (x, y, z, w), zero translation, same layout |

Float2 and Event values, and token, `vec3i` and array inputs, cannot be
written.

`Brain::GetLastRigWrite` returns the value last written to an input as the
brain held it before conversion, and false when the input was never written
or its last action was a reset.

#### Events

An Event output is evaluated only while it is active:

- `Rising` fires when the trigger is true and was not on the previous active
  tick; `Falling` the reverse; `Level` fires on every active tick the
  trigger is true.
- An inactive event forgets its previous trigger, so becoming active with
  the trigger already true is a rising edge. An event listed in a state's
  `onExit` is active for one tick only, so it fires on exit whenever its
  trigger is true then.
- `windowTicks` W: an event that fired on tick T cannot fire again before
  tick T + W. An edge inside the window is **dropped**, not deferred.
- A firing event calls `Host::EmitEvent(output, payload, count)` with its
  payload slots' values as of this tick's commit.

#### Sensor queries

On every tick divisible by a sensor's `periodTicks`, the runtime calls
`Host::QuerySensor(sensor, &result, &confidence)`. A true return with a
result of the result slot's type is stored and lands in the slot on the
**next** tick (step 2). A false return, a result of another type, or a
result or confidence that is not finite, leaves the slot as it is, so its
age grows. The runtime passes only the sensor's
index; its kind, range, field of view, origin input and filter tags are in
the `Program` for the host to read when it binds.

#### Out channels

An Out channel has no step of its own: its published value is its slot.
Slots change only inside `Tick`, so `GetOutChannel` (and a downstream brain's
upstream sampling) reads the value as of the mind's last tick. The value is
given in the **channel's** type: an Event channel over a Bool slot, which
the compiler allows, publishes an Event (1 while the slot is true), through
`GetOutChannel`, `brain_get_out_channel` and the upstream link alike.

## Host call order

Calls reach `Host` only inside `Tick`, on the ticking thread, in this order:

1. `MoveCapsule`, once per active capsule Locomotion output, in output order.
2. `SetRigInput` or `ResetRigInput`, at most one per rig input, in ascending
   input index (inputs only a drag targets are merged into the same order).
3. `CommitRigInputs`, once, **only if** step 2 made at least one call: a
   tick that set and reset nothing does not commit.
4. `EmitEvent`, in output order.
5. `QuerySensor`, in sensor order.

The brain ignores the bool the rig calls return: a refused write is the
host's to report (`brain::RigHost` counts them and keeps the last reason).
With a null host every call is dropped, and the instance's state, including
`GetLastRigWrite`, evolves exactly as with a host that accepts everything,
except that no sensor is ever answered.

## Determinism

The contract: the same `Program`, seed and per-tick history of `PushInput`,
`PushDrag`, `FeedTap` and sensor answers give bit-identical slots, states,
rig writes and events.

What holds it:

- No wall clock, no global mutable state, no iteration over unordered
  containers; every table is walked in index order.
- All arithmetic on values is single-precision float in a fixed order. The
  build forbids contraction and fast-math (`-ffp-contract=off
  -fno-fast-math`, `/fp:precise`), and the only library math call is `sqrt`,
  which IEEE 754 rounds correctly.
- Randomness is counter-based: `RandomUnit(seed, tick, node, stream)` is a
  pure function, so a random op gives the same value after a restore or in a
  replay.
- Values from outside are canonicalised on the way in.
- Once the instance is warm, `Tick` allocates nothing
  (`brainRuntimeNoAlloc` replaces `operator new` to prove it).
- One `Brain` is used from one thread at a time; separate `Brain`s share
  nothing mutable. The op registry must be filled before the first program
  is compiled or loaded.

What it does not cover: bit-identical results across compilers or CPU
architectures are expected from the rules above but are not tested in this
pass; the determinism tests run one build against itself.

## Snapshot and restore

`Snapshot` writes the whole mutable state as bytes that are a pure function
of that state; `Restore` puts it back. Contents, in order:

- a magic, a layout version (2) and a **program hash**: table sizes,
  `opStateWords`, tick rate, instance seed, slot types, output kinds, rig
  targets, and a **content hash** of the program, the FNV-1a 64 of its
  `.brainexec` bytes as `WriteProgram` gives them, computed once in
  `Create`;
- the tick counter;
- every slot's value and meta (tick, confidence, source);
- the op state words;
- the current goal and the ticks since it was picked;
- per machine: active state, last state, tick count, cross-fade (from, elapsed, length, curve, interruptible);
- the transitions fired in the last tick;
- per output: smoothing spring, held flag and last contributed value, layer
  influence, locomotion velocity, previous trigger, last fire tick;
- per rig input: last written value, drag mode and value, release progress,
  pending drag;
- drag-only rig inputs;
- pushes not yet sampled, tap accumulators, sensor answers in flight;
- a trailing FNV-1a 64 of every byte before it.

Not in a snapshot: the recording buffer and flag, upstream links, and the
host. `Restore` refuses, changing nothing, bytes from another program, seed
or layout version, damaged or truncated bytes, and any index or value that
does not fit the program. "Another program" is any difference in content,
down to one constant or one debug label, even when every table has the same
size; two `Brain`s made from equal programs (the same file loaded twice, or
a program and its copy read back from its file) exchange snapshots. Layout
version 2 added the content hash; snapshots of layout 1 are refused. A
snapshot is for rollback inside one run, not a save format. The size varies with the state (drag-only inputs,
fired transitions, pending pushes): ask for it each time by calling
`Snapshot(nullptr, 0)`.

## Recording and replay

With `SetRecording(true)`, every input a tick consumes is appended as an
`InputEvent` stamped with the tick that consumed it: channel pushes (those
from upstream links included) and drag samples when step 1 takes them, tap
feeds as they arrive (stamped with the next tick), and sensor answers on the
tick whose query took them. `ReplayNextTick(events)` re-applies the events
of tick `GetTick() + 1`; call it before each `Tick` to reproduce a run. A
replayed sensor answer is taken in place of asking the host.

A recording holds sensor answers but not "asked and got none", so replay
with a null host or one that answers the same way. `Restore` leaves the
recording alone: clear it, or filter it by tick, after a rollback.

## Known limitations

- **A binding fading out alone does not fade toward the rig's value.** The
  brain cannot read a rig input's authored value through `Host`, so a single
  binding is written unscaled while its activation is above 0 and the input
  is reset on the tick it reaches 0. Cross-fades between two bindings of one
  input do blend. The same holds for a release blend with no brain value.
- **Inertialize is an instant switch.** A transition with mode `Inertialize`
  runs as `blendTicks` 0 until the inertialize op exists; `interruptible`
  then has nothing to guard.
- **Non-capsule locomotion moves nothing useful yet.** `RootMotion` and
  `Learned` compute a velocity and send it nowhere; the compiler warns
  `not-implemented` for both. `Procedural` writes the raw velocity vector
  (not an integrated position) to its root input.
- **Four authored fields are stored, not yet applied**: a Locomotion's
  `turnRate` and `deterministic`, and a RigBinding's `space` and
  `targetKind`. They round-trip through the compiler and the file and
  nothing in the runtime reads them. In particular character-space
  conversion is not implemented: a binding's value is written to its host
  input as given. The compiler warns `not-implemented` for
  `deterministic = false` and for `Space::Parent`.
- **`onEnter` and `onUpdate` are the same thing to the runtime**: both are
  held while the state is active. There is no one-shot enter pulse.
- **One cross-fade per machine.** A transition during a cross-fade drops
  the older one.
- **`Max` arbitration ignores priority, and `Blend` weights are equal.**
- **Tap `Min`/`Max` on vectors compares the first component only.**
- **There is no op upgrader.** A node must ask for exactly the version of
  its op that the registry holds: the compiler refuses an older version as
  it does a newer one (`unknown-op`), and `Brain::Create` refuses a program
  stamped with any other version.
- **A top-level machine that is not the entry machine never runs.** The
  compiler warns `unused-machine`; `GetActiveState` gives `kNone` for it
  and the outputs its states name stay off.
- **Non-finite values are refused only at the boundary.** See
  [non-finite values](#between-ticks-what-the-caller-pushes).
- **The runtime does not interpret sensors.** A sensor's kind, range, field
  of view and tags mean whatever the host makes of them; the brain only
  schedules the query and stores the answer.
