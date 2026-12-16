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
| `SetSourceEnabled(source, enabled)` | the source's setting for the next tick on (IntentSource `brain:enabled`) | bad index |

A refused call changes nothing: what was queued before it stays queued.

**Sources on and off.** A source starts as authored (`SourceDef::enabled`)
and `SetSourceEnabled` switches it while the brain runs; `GetSourceEnabled`
reads the setting. The next tick samples with it: a disabled source takes
no part in arbitration and its upstream link is not read. `PushInput` from
a disabled source is refused, and switching a source off drops what it had
pushed since the last tick (switching it back on before the tick does not
bring those pushes back). The setting is instance state: it is in a
snapshot, and a recording holds every change.

**Non-finite values.** A value is non-finite when one of the float
components its type uses is a NaN or an infinity. `PushInput`, `PushDrag`
(held) and `FeedTap` refuse such a value, and a sensor answer with one, or
with a non-finite confidence, is dropped as if the host had not answered
(step 6). Components the type does not use are not looked at, and Bool, Int
and Event values carry no float. The check is at the boundary only: a value
the brain computes itself (an op dividing by a tiny number, a `Sum` slot
overflowing) is not filtered. An infinity or a NaN made that way flows on
through slots, wires and rig writes; a NaN is given one fixed bit pattern
on the way ([determinism](#determinism)), never turned into 0.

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
6  write the rig      locomotion, layer fades, clip time, rig inputs, a commit if any was touched,
                      drag releases, events, sensor queries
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

**Upstream.** For every source that is enabled and linked with `SetUpstream`, each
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
`manipReleaseBlendTicks` is 0, ends the override at once. Pending
`SetHeld` calls are taken here too: a host that applies the manipulation
itself marks the input held or not, with no override of the brain's write.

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

`maxTransitionsPerTick` is between 1 and **64**
(`kMaxTransitionsPerTick`); the compiler (`bad-value`) and
`ValidateProgram` refuse a larger value, so the transitions of one tick
are bounded by 64 per machine that runs, and the list `GetFiredTransitions`
returns is sized for that in `Create` and never grows inside a tick.
Machines nest at most **64** deep (`kMaxMachineDepth`, the entry machine
being depth 1).

Taking a transition: the old state exits (its `onExit` outputs pulse for
this tick, and its child machine, if any, is deactivated, exiting that
machine's active state the same way); the new state is entered with a tick
count of 0; a cross-fade starts if the transition's mode is `Crossfade` and
`blendTicks` > 0; a transition of mode `Inertialize` switches at once and
pulses its inertializers ([inertialize](#inertialize)); the transition is
appended to `GetFiredTransitions`.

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
drag or by `SetHeld` (as sampled in step 1). Both go through the merge rules below.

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
- `Capsule` mode calls `Host::MoveCapsuleOutput(output, velocity, dt)` on
  every tick it is active, including with a zero velocity. Its default
  forwards to `Host::MoveCapsule(velocity, dt)`, so a host that does not
  need the output index implements only that.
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

Every rig host input the program names is written at most once per tick:
the inputs RigBinding, LayerDrive and procedural Locomotion outputs target,
the clip inputs of layer drives ([clips](#clips)) and the inputs of
inertializers ([inertialize](#inertialize)). For the first kind, the outputs
of one input are all of **one kind** (see [sharing an input](#sharing-an-input)),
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

An input the brain holds is written again on **every** tick, changed or
not; the brain keeps no "unchanged, skip it" state. That is what lets a
tick after a `Restore` put the rig right
([the rig after a restore](#the-rig-after-a-restore)).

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

**LayerDrive.** A drive has a *level* and a *fade step*.

- While the drive is active, its level is its source (or its constant
  `value` when it has no source), clamped to `[rangeMin, rangeMax]`, times
  its activation. While it is inactive the level stays what the last
  active tick made it.
- The fade step is an integer between 0 and `fadeTicks`. It goes up by one
  on every active tick and down by one on every inactive tick.
- The influence written is `level × step / fadeTicks`, and the level
  itself once the step has reached `fadeTicks`. With `fadeTicks` 0 there
  is no fade: the influence is the level while the drive is active.
- An inactive drive keeps writing while its step is above 0. On the tick
  the step reaches 0 it stops, and that tick resets the input instead of
  writing 0.

So from rest a drive writes 1/N, 2/N … of its level and reaches the level
on exactly its `fadeTicks`-th active tick, and it takes `fadeTicks` ticks
to let go (the last of them the reset). The fade does not depend on the
range: a drive pinned to one value (`rangeMin == rangeMax`) fades like any
other. Because the step is an integer the fade is exact, with no
accumulated rounding.

Two consequences, both deliberate:

- **The fade and a transition cross-fade multiply.** The level already
  follows the activation, so a state entered through a cross-fade ramps
  its layer by both, and a state left through one hands the layer a small
  level, which the fade then takes to 0 over `fadeTicks − 1` further
  ticks.
- **A fading value may be below `rangeMin`.** The spec says of
  `brain:range` "Clamp before writing rigExec:influence". The range clamps
  the drive's *value*; the activation and the fade then scale it toward 0,
  because a layer must be able to fade out whatever its range. A drive
  with range (0.5, 2) therefore writes values under 0.5 while it fades in
  or out, and exactly its clamped value once it is fully in.

A drive is stepped once per tick, before any input is written, in output
order; a drive with a clip writes the same influence to its layer input
(when it has one) and to its clip's weight input.

##### Clips

A LayerDrive whose `clipTimeInput` is set plays a clip: a
`RigExecClipPlayer` or `RigExecBlendSpace` of the rig, which samples its
curves at the time the brain writes. **Clip time lives in the brain**, so
a snapshot holds it and a replay reproduces it.

*Representation.* A clip's position is an integer count of **clip
units**, 2³² to the tick (`kClipUnitsPerTick`). Its length in units is
`round(clipLength × tickRate × 2³²)`, computed once in `Create`. Each tick
adds `trunc(rate × 2³²)` units, where the rate is the drive's rate ref (or
`rateValue`) clamped to ±1024; a NaN rate adds nothing. The product is a
float times a power of two, so it is exact, and it has no fraction to
truncate for any rate of size 2⁻⁹ or more. Everything after that is
integer addition and remainder. So the position never accumulates a
rounding error, however long the run: after N ticks at a constant rate it
is exactly `N × advance mod cycle`, and its resolution is the same on tick
ten million as on tick one. A clip is at most 2²⁰ ticks long
(`kMaxClipTicks`, 4.8 hours at 60 Hz), which keeps every product inside 64
bits and every position exactly representable as a double.

*What is written.* The time in seconds is `units / (2³² × tickRate)`,
one correctly rounded double division. A `double` time input receives
that double; a `float` one the float nearest to it. `Brain::GetClipTime`
returns the double.

*When it plays.* A clip plays while its drive **writes**: while the drive
is active and while it fades out. On the first tick it plays, its
position is **0**, and that tick writes time 0; every later tick advances
first and then writes. A drive that stops writing (inactive, with its fade
at 0) forgets its position, and that tick resets the time, weight and
parameter inputs. Entered again later it starts at 0 again; entered again
*before its fade has run out* it never stopped, and its time runs on.

*Loop modes* (`brain:loop`):

| Mode | Position | Time written |
|---|---|---|
| `Loop` | wraps in [0, L) | the position |
| `Once` | clamped to [0, L]: it stops at the end (or, played backwards, at 0) and stays | the position |
| `PingPong` | wraps in [0, 2L) | the position up to L, then 2L − position: there and back |

*Parameter.* A drive with a `param` ref (a blend space's parameter)
writes its first component to `clipParamInput` and, for a Float2, its
second to `clipParamInputY`, on every tick it writes, with the slot's
value of that tick.

*Sync groups.* Clips that name one sync group share a **normalised
phase**: a 64-bit fraction of a cycle, where a member's cycle is its
length (twice it for `PingPong`; a member cannot be `Once`). Per tick:

1. The members that are playing are found. If none is, the phase is
   dropped. If the group was idle on the last tick, the phase starts at
   **0** on this one and does not advance.
2. Otherwise the **leader** advances the phase by its own advance over
   its own cycle, `floor(advance × 2⁶⁴ / cycle)`, exactly. The leader is
   the playing member with role `Leader` (lowest output index if there
   are several); with none, the playing `Auto` member with the largest
   influence this tick (ties: lowest output index). `Follower` members
   never lead: when only followers play, the phase stands still.
3. Every playing member's position is `floor(phase × its cycle / 2⁶⁴)`,
   so a walk and a run stay at one fraction of their cycles through a
   cross-fade. A member that starts joins at the group's phase, not at 0.

When the leader changes (the weights cross in a walk-to-run blend) the
phase itself does not change: only the amount it advances by per tick
does, from the old leader's rate over its length to the new one's. No
member's time jumps.

Each clip input (time, weight, the two parameters) is written by its one
drive and nothing else; `ValidateProgram` refuses a program that shares
one. A drag may hold one like any input (scrubbing a clip's time), and
the release blend applies to it.

##### Inertialize

A transition whose mode is `Inertialize` switches at once: the outputs of
the state entered are at full weight on the transition's own tick. What
hides the pose jump is in the rig: a `RigExecInertialize` op, which the
brain tells when to start. The program lists the rig's inertialize ops
(`Program::inertializers`), each as two host inputs, and each inertialize
transition the ones it pulses.

On the tick a transition with inertializers is taken, each of them gets:

- a new **pulse number** on its `triggerInput` (an int): 1, 2, 3, ...,
  back to 1 before it would reach 2³¹, never 0. The op starts a blend
  when the number it reads differs from the last one it saw and is not
  0, so a rig evaluated twice on one tick blends once, and a rig
  evaluated at another rate than the brain misses nothing;
- the blend time on its `durationInput`: `blendTicks / tickRate`
  seconds, as a double (or the nearest float).

Both inputs are **held**, unchanged, for `blendTicks` ticks (at least
one), and the next tick resets them. A second pulse while one is held
(or two transitions on one tick) replaces it: the number moves on and
the hold starts over with the later transition's time. A transition
with `blendTicks` 0 still pulses, for one tick, with duration 0, which
the op takes as "nothing to blend".

An inertialize transition with no inertializers (the compiler warns
`no-inertializer`) is the instant switch it was before format 2.

The op's own state, the offsets it is decaying, is the rig's and not in
a brain snapshot. A host that rolls the brain back must roll the rig's
op state back with it, as for cloth; otherwise the restored brain writes
a pulse number the op has not seen and it blends again from where it is.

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

**Holds from outside.** `Brain::SetHeld(rigInput, held)` (C
`brain_set_held`) is for a host that applies the manipulation itself, such
as a DCC that keys the dragged value: the input counts toward the manip held
slot and `GetHeldRigInputs` from the tick that samples the call, exactly as
a held drag does, and nothing else changes. The brain's own write still goes
out, `pauseWhileHeld` does not pause it, and no release is reported. A hold
and a drag on the same input are independent; an input that no output
writes is kept in the state while it is held, like a drag-only input. Holds
are recorded (`InputEvent::Kind::Held`) and are part of a snapshot.

**What a release keeps.** On the tick that samples a release the host is
told: `Host::OnDragReleased(rigInput, value, commit)`, once per released
input, with the last value the drag held and the program's `manipCommit`
(BrainRoot `brain:manip:commit`: `none`, `animation`, `default`,
`layer`). The call is made whatever the mode, `none` included, and for
drag-only inputs too. The three commits are authoring actions (the
viewport tools' Write: Animation and Write: Default, and keying the pose
into the layer whose influence is `manipLayerInput`): they need a stage
and belong to a DCC, so the runtime stores the mode, reports the release,
and keeps nothing itself. A sample that holds and one that releases the
same input between two ticks leave the release as the last sample: there
was no hold and nothing is reported.

**Whether a held drag pauses the brain** (the spec leaves it open). It is
an authored option, `Program::manipPauseWhileHeld`, and the default is
**no**, which is what the spec's text describes: the brain keeps
computing underneath a held drag (springs follow their sources, fades
count, states change), the dragged value simply replaces what it would
have written, and on release the blend runs from the dragged value to
wherever the brain's value has got to. With the option set, the outputs
that write a held input **stand still** while it is held: a RigBinding
on it is not updated (its smoothing spring neither moves nor snaps), and
a LayerDrive whose layer input is held keeps its fade step and level. On
release they resume from where they stood, so the blend runs from the
dragged value to the value the brain had when the drag began, and the
brain then catches up at its own pace. Only those two are paused: clip
time, locomotion, logic and state machines run on, and a held clip input
does not pause its drive. It is authored as `brain:manip:pauseWhileHeld`
(a uniform bool on the BrainRoot, false by default), which the scene walk
reads into the description.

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
- An event with `windowTicks` 0 **fires**: every tick its edge condition
  holds, `Host::EmitEvent(output, EventPhase::Fire, payload, count)`.
- An event with `windowTicks` W > 0 has a **window** (the spec's
  `brain:window`, "seconds the event stays open, for hit windows"). When
  its edge condition holds on tick T and its window is not open, it
  **opens**: `EmitEvent(output, EventPhase::Open, …)`. On tick T + W it
  **closes**: `EmitEvent(output, EventPhase::Close, …)`. The close happens
  on that tick whether or not the output is still active, so every open
  is followed by exactly one close, W ticks later.
- While the window is open (ticks T + 1 … T + W − 1) the event cannot
  open again: an edge there is **dropped**, not deferred. On tick T + W
  the close goes out first and the edge condition is looked at after it,
  so the event may open again on that same tick (a `Level` event whose
  trigger stays true closes and re-opens every W ticks).
- Every call carries the payload slots' values as of the commit of the
  tick it is made on: a close carries the values at the close, not those
  of the open.
- An open window is instance state: a snapshot holds it, and a restored
  instance closes it on the same tick.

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

1. `MoveCapsuleOutput` (by default `MoveCapsule`), once per active capsule
   Locomotion output, in output order.
2. `SetRigInput` or `ResetRigInput`, at most one per rig input, in ascending
   input index (clip and inertializer inputs, inputs only a drag targets,
   and the resets a `Restore` queued, are all merged into the same order).
3. `CommitRigInputs`, once, **only if** step 2 made at least one call: a
   tick that set and reset nothing does not commit.
4. `OnDragReleased`, once per input whose drag this tick saw released, in
   ascending input index.
5. `EmitEvent`, in output order; for one output, a `Close` before an
   `Open`.
6. `QuerySensor`, in sensor order.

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
- Clip time and sync phase are integers ([clips](#clips)): the one float
  operation in them is a rate times 2³², which is exact, and the seconds
  written are one correctly rounded division.
- All arithmetic on values is single-precision float in a fixed order. The
  build forbids contraction and fast-math (`-ffp-contract=off
  -fno-fast-math`, `/fp:precise`), and the only library math call is `sqrt`,
  which IEEE 754 rounds correctly.
- Randomness is counter-based: `RandomUnit(seed, tick, node, stream)` is a
  pure function, so a random op gives the same value after a restore or in a
  replay.
- Values from outside are canonicalised on the way in.
- **A NaN has one bit pattern.** Arithmetic that produces a NaN (∞ − ∞,
  0 × ∞) gives the CPU's default one, and CPUs disagree: x86 makes
  `0xffc00000`, ARM, RISC-V and WebAssembly make `0x7fc00000`. Left alone,
  that difference would reach slots, snapshots and the rig. So every float
  is passed through one test where it enters instance state or leaves the
  brain: an op's output on its way to a wire, a value written to a slot
  (merges included), a binding's smoothing state, a layer's level and
  influence, a locomotion velocity, and every value sent to the host. Any
  NaN there becomes the quiet NaN `0x7fc00000`; sent as a `double` it is
  `0x7ff8000000000000`. The bits are written explicitly, not taken from a
  library constant. A NaN stays a NaN (it is never replaced by 0, which
  would hide the authoring error that made it), and infinities, which are
  the same on every CPU, pass through untouched. The test is a few integer
  operations per float component in use: measured on the determinism
  tests' program (10 ops, 12 slots, 10 outputs; GCC 13 `-O2`, x86-64) it
  adds about 30 ns to a tick of about 600 ns.
- `Tick` allocates nothing, from the first tick on: everything a tick
  uses, the list of fired transitions included, is sized in `Create`
  (`brainRuntimeNoAlloc` replaces `operator new` to prove it, with a
  machine taking its 64 transitions per tick and on the ticks after a
  `Restore`). Outside `Create` and `Restore` two things allocate, neither
  in an unrecorded tick: `PushDrag` on the first drag of a rig input no
  output targets, and a recording, which grows as ticks append to it
  while `SetRecording(true)` is in effect (`brain_c` does not expose
  recording, so `brain_tick` never allocates).
- **Threads.** One `Brain` is used from one thread at a time; separate
  `Brain`s share nothing mutable, so any number may be created, ticked and
  destroyed on different threads at once. That includes the first `Create`
  or `Compile` of a process: the op registry registers its built-in ops
  once, under a lock, and `RegisterOp`, `FindOp`, `GetOp` and `GetOpCount`
  may be called from any threads at the same time. Lookups happen only
  when a program is compiled or an instance is created, never in a tick,
  so the lock costs a tick nothing. A `Program` is immutable and may be
  shared. A brain linked to an upstream mind reads the mind inside its own
  `Tick`: tick both on one thread, or keep the mind still meanwhile.
  `brainOpsThreadsTest` and `brainE2EThreads` run this under
  ThreadSanitizer in CI.

What it does not cover: bit-identical results across compilers or CPU
architectures are expected from the rules above, and the golden test
checks one x86-64 build against itself at several optimisation levels and
with FMA instructions enabled; no other architecture has been run.

## Limits

A program is bounded, so that a small file cannot ask for unbounded memory
or an unbounded tick. The limits are constants of
`libs/brainBinary/program.h`; `ValidateProgram` holds them, and so do
`ReadProgram`, `WriteProgram`, the compiler (`bad-value`, naming the
table) and `Brain::Create`. The table is in
[brainexec-format.md](brainexec-format.md#limits). `Create` also requires
`opStateWords` to be exactly the sum of the state words of the ops the
program names, computes every table size in `size_t` with an overflow
check, and returns null with a reason, instead of throwing, when memory
runs out.

## Snapshot and restore

`Snapshot` writes the whole mutable state as bytes that are a pure function
of that state; `Restore` puts it back. Contents, in order:

- a magic, a layout version (5) and a **program hash**: table sizes,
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
  influence, fade step and level, locomotion velocity, previous trigger,
  last fire tick, whether its event window is open, whether its clip is
  playing and the clip's position;
- per rig input: last written value, drag mode and value, release progress,
  pending drag, and the `SetHeld` hold and pending hold;
- drag- and hold-only rig inputs;
- which sources are enabled;
- pushes not yet sampled, tap accumulators, sensor answers in flight;
- per sync group: its phase and whether it was playing;
- per inertializer: its pulse number, the ticks its hold has left and its
  blend ticks;
- a trailing FNV-1a 64 of every byte before it.

Not in a snapshot: the recording buffer and flag, upstream links, the
host, and the rig resets a `Restore` leaves pending (below). `Restore`
refuses, changing nothing, bytes from another program, seed or layout
version, damaged or truncated bytes, and any index or value that does not
fit the program. "Another program" is any difference in content, down to
one constant or one debug label, even when every table has the same size;
two `Brain`s made from equal programs (the same file loaded twice, or a
program and its copy read back from its file) exchange snapshots. Layout
version 2 added the content hash, version 3 the layer fade, the event
window flag and the source enables, and version 4 the clip positions, the
sync phases and the inertializer pulses, and version 5 the `SetHeld`
holds; snapshots of an older layout are
refused. A snapshot is for rollback inside one run, not a save format. The
size varies with the state (drag-only inputs, fired transitions, pending
pushes): ask for it each time by calling `Snapshot(nullptr, 0)`.
`GetSnapshotMaxSize(dragOnlyInputs)` is an upper bound over every state
with at most that many drag- or hold-only inputs (the layout above with every
transition a tick can take fired and a push pending from every source on
every In channel), for a host that allocates a rollback buffer once.

`Restore` also refuses a state the program cannot be in, so that bytes
edited by hand (the trailing hash is no secret) cannot make a tick walk
somewhere it should not: the entry machine is active; a nested machine is
active exactly while its parent state is the active state of its machine;
a machine the entry machine does not reach is inactive and has no state to
resume; the fired transitions are no more than the machines allow in one
tick; a fade step is within its `fadeTicks`; an open event window belongs
to an event with a window and is not yet due; a disabled source has no
push pending; a clip position belongs to a clip whose drive is writing
and lies inside its cycle; an idle sync group has no phase; an
inertializer's hold is no longer than its blend and belongs to a pulse. `ValidateProgram` holds the other half: no machine is nested
inside itself, among all machines and not only those the entry machine
reaches, and a goal enters only a state of a machine the entry machine
reaches. The walks that enter and exit nested machines are loops, not
recursion, and stop after as many steps as there are machines.

### The rig after a restore

`Restore` puts the brain's state back and makes no `Host` call. The rig
still holds every input the abandoned ticks set. What happens to them:

- Each rig input (an output's, or one only a drag targets) that the state
  being left had set and the restored state has not is **queued for a
  reset**. `GetPendingRigResets()` is the queue, ascending. It is not part
  of a snapshot, a second `Restore` before a tick adds to it, and a
  `Restore` to the state the brain is already in queues nothing.
- The **next `Tick`** issues `Host::ResetRigInput` for each queued input,
  in its place in the ascending order of that tick's rig calls. An input
  the tick itself sets or resets is skipped: no input is touched twice in
  a tick. The tick then commits, and the queue is empty.
- Inputs that both states had set need no reset: the tick writes every
  input the restored state holds, as every tick does, whatever kind of
  output holds it (an active binding, bindings held on exit, a layer in
  the middle of a fade, a drag held or being released, a procedural
  root).

After the first tick following a `Restore`, the inputs the rig holds from
the brain, and their values, are therefore exactly those of a run in which
the abandoned ticks never happened. Between the `Restore` and that tick
the rig is stale; a host that evaluates it in between resets the queued
inputs itself.

## Recording and replay

With `SetRecording(true)`, every input a tick consumes is appended as an
`InputEvent` stamped with the tick that consumed it: channel pushes (those
from upstream links included) and drag samples when step 1 takes them, tap
feeds and source enable changes as they arrive (stamped with the next
tick), and sensor answers on the tick whose query took them. `ReplayNextTick(events)` re-applies the events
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
- **Inertialize needs its op in the rig.** The brain's half is complete
  (the instant switch and the pulse); the op that hides the jump is
  `RigExecInertialize`, which usdRig does not ship yet
  ([rigexec-additions.md](rigexec-additions.md)). `interruptible` has
  nothing to guard on such a transition.
- **A rate under 2⁻³² of a tick per tick plays as 0**, and rates are
  clamped to ±1024.
- **No marker sync.** A sync group's phase comes from its leader's clip
  time; phase from foot-contact taps is the spec's "can come later".
- **Root motion from clips is not read back.** `RigExecClipPlayer` has a
  root delta output; `LocomotionMode::RootMotion` does not consume it yet.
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
- **Held controls are indices, not a token array.** The spec's manip
  section has the host write the held flag "plus the held controls as a
  token array". Tokens are not a brain value type, so the brain's logic
  sees the held flag only (the manip held slot), and the held controls
  are available to the host by rig input index through
  `Brain::GetHeldRigInputs` / `brain_held_rig_inputs`, not as a
  blackboard token array.
- **`timer.elapsed` is a float of seconds.** Its tick count saturates at
  2³² − 1 instead of wrapping, but past 2²⁴ ticks (77 hours at 60 Hz) a
  float no longer holds every count, so the output moves in steps of more
  than one tick.
- **A layer left through a cross-fade lingers for its fade.** See
  LayerDrive above: the fade scales whatever level the cross-fade left.
- **The runtime does not interpret sensors.** A sensor's kind, range, field
  of view and tags mean whatever the host makes of them; the brain only
  schedules the query and stores the answer.
