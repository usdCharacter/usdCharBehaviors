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
| `PushInput(channel, source, value)` | one value per (channel, source); a later push from the same source to the same channel replaces the earlier one | bad index, an Out channel, a disabled source, a value whose type is not the channel's |
| `PushDrag(rigInput, value, held)` | one pending drag sample per rig input; the last one before the tick wins | held: an unknown value type, a type that cannot be written to the input's host kind, or (for an input no output targets) a type with no host kind. Release: the input has no drag behind it and no output targets it |
| `FeedTap(tap, value)` | reduced on arrival into the tap's accumulator | bad index, a value whose type is not the tap slot's |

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
6  write the rig      locomotion, rig inputs, one commit, events, sensor queries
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

Because pushes are cleared, an Event channel is 1 for exactly the one tick
after a push and falls back to its default on the next.

**Drags.** Pending `PushDrag` samples are taken here, so step 5's held flag
and step 6's override see the same sample. A held sample starts or updates
the override. A release moves a held input to *releasing*, or, when
`manipReleaseBlendTicks` is 0, ends the override at once.

### 2. Read taps and sensor answers

**Taps.** A tap fed since the last tick writes its accumulator to its slot:
meta tick = this tick, confidence = the tap's `confidence`. A tap nobody fed
keeps its slot and meta, so its age grows and a `fresh.*` op can see it go
stale.

Several feeds of one tap between two ticks (an array output) are reduced as
they arrive:

| `reduce` | Result |
|---|---|
| `Latest` | the last value fed |
| `Any` | true if any value was true, in the slot's type (a float slot gets 1 or 0) |
| `All` | true if every value was true, in the slot's type |
| `Min`, `Max` | the smallest or largest value. Float types compare their **first component** and keep the whole value; Bool and Int compare the integer |

**Sensors.** An answer taken by the previous tick's query (step 6) lands in
the sensor's result slot with the confidence the host gave.

### 3. Run the op list

- Ops whose `OpInfo::breaksCycle` is set (the delays) publish their outputs
  first, from state alone, so an op earlier in the list can read a delay
  that is stored later in the list.
- Then every op runs once in program order, which the compiler made a
  dependency order. An input left unconnected takes the op's default.
- For an input fed by a slot, the op also gets the slot's **age** (this tick
  minus the tick it was last written; a slot never written has age = the
  tick number) and **confidence**. A wire or a constant has age 0 and
  confidence 1.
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

Pending slot writes land in table order. The first writer of a slot in a
tick sets it; each later writer of the same slot merges by the slot's rule:

| `merge` | Combination |
|---|---|
| `Max` | componentwise maximum (Bool, Event: or) |
| `Or` | logical or of "is it true", in the slot's type |
| `Sum` | componentwise sum; Int wraps; Bool, Event: or |
| `None` | the compiler allows one writer; if a program has more, the last lands |

Each written slot's meta becomes tick = this tick, confidence 1.

Merge rules apply **among slot writes only**. A channel, a tap, a sensor
answer and the manip held flag each assign their slot outright, and the
first slot write of a tick replaces whatever steps 1 and 2 put in the slot
on that tick rather than merging with it.

Then the manip held slot, if the program names one, is set to whether any
rig input is being held by a drag (as sampled in step 1).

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
- `Procedural` mode with a root input of kind `vec3d` or `vec3f` writes the
  velocity vector to that rig input, through the rig-input path below.
- An inactive locomotion output forgets its velocity.

See [known limitations](#known-limitations) for the other modes.

#### Rig inputs

Every rig host input that some RigBinding, LayerDrive or procedural
Locomotion output targets is written at most once per tick. The value for an
input is the first of these that exists:

1. **Active RigBindings**: a weighted blend, see below.
2. **Held RigBindings**: if no active binding contributed, the equal-weight
   blend of the last values of inactive bindings with `holdOnExit`.
3. **LayerDrives**: the largest influence among the drives still writing.
4. **Procedural root velocity.**

If none exists and the last action on the input was a write, the input is
**reset once** (`Host::ResetRigInput`), which hands it back to what the rig
holds. An input with no value and no write behind it is left alone.

The host kind of an input is taken from the lowest-numbered output that
targets it. The compiler checks each output's type against its own
`hostKind`; it does not check that outputs sharing an input agree, and a
binding whose value cannot be written to the input's kind is skipped.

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

**Conversion to the host kind** (`CanWriteHostKind` in `hostKinds.h`):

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
**next** tick (step 2). A false return, or a result of another type, leaves
the slot as it is, so its age grows. The runtime passes only the sensor's
index; its kind, range, field of view, origin input and filter tags are in
the `Program` for the host to read when it binds.

#### Out channels

An Out channel has no step of its own: its published value is its slot.
Slots change only inside `Tick`, so `GetOutChannel` (and a downstream brain's
upstream sampling) reads the value as of the mind's last tick.

## Host call order

Calls reach `Host` only inside `Tick`, on the ticking thread, in this order:

1. `MoveCapsule`, once per active capsule Locomotion output, in output order.
2. `SetRigInput` or `ResetRigInput`, at most one per rig input, in ascending
   input index (inputs only a drag targets are merged into the same order).
3. `CommitRigInputs`, once, **only if** step 2 made at least one call.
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

- a magic, a layout version and a **shape hash** of the program (table
  sizes, `opStateWords`, tick rate, instance seed, slot types, output kinds,
  rig targets);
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
does not fit the program. The size varies with the state (drag-only inputs,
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
  `Learned` compute a velocity and send it nowhere. `Procedural` writes the
  raw velocity vector (not an integrated position) to a `vec3d`/`vec3f` root
  input, and does nothing for a root input of another kind. `turnRate` and
  `deterministic` are stored and not read.
- **`space` and `targetKind` are stored and not interpreted.** A binding's
  value is written to its host input as is.
- **`onEnter` and `onUpdate` are the same thing to the runtime**: both are
  held while the state is active. There is no one-shot enter pulse.
- **One cross-fade per machine.** A transition during a cross-fade drops
  the older one.
- **`Max` arbitration ignores priority, and `Blend` weights are equal.**
- **Tap `Min`/`Max` on vectors compares the first component only.**
- **Op versions must match exactly at `Create`.** The compiler accepts a
  node that asks for an older version of an op than the registry holds and
  stores that version; `Brain::Create` then refuses the program because the
  versions differ.
- **Merge rules do not cover channels, taps and sensors.** The compiler
  accepts several writers of one slot when the slot declares a merge rule,
  whatever the writers are, but the runtime merges only slot writes with
  each other. Two taps into one slot: the higher tap index lands. A channel
  and a slot write into one slot: the slot write replaces the channel's
  value.
- **An Event Out channel over a Bool slot publishes a Bool.**
  `GetOutChannel` returns the slot's value as stored. The upstream link
  converts it; a host reading the channel directly gets a value whose type
  is the slot's, not the channel's.
- **Outputs of different kinds may share a rig input.** Nothing refuses it;
  bindings win over layer drives, which win over a procedural root.
- **The runtime does not interpret sensors.** A sensor's kind, range, field
  of view and tags mean whatever the host makes of them; the brain only
  schedules the query and stores the answer.
