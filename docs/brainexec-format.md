# The .brainexec format

A `.brainexec` file is one compiled `Program` (`libs/brainBinary/program.h`).
This page is the byte layout of format version **1**, as
`libs/brainBinary/binary.cpp` writes and reads it, the versioning rules, and
the rig pin.

The writer and the reader share one field list per structure (`Io` in
`binary.cpp`), so they cannot drift apart; if this page and that list
disagree, the list is right.

## Framing

The same for every format version. All integers are little-endian.

| Offset | Size | Field |
|---|---|---|
| 0 | 8 | magic, the ASCII bytes `BRAINEXE` |
| 8 | 4 | `uint32` format version |
| 12 | 4 | `uint32` total file size in bytes, framing included |
| 16 | size − 24 | payload; its layout depends on the format version |
| size − 8 | 8 | `uint64` FNV-1a 64 of bytes [0, size − 8) |

The smallest well-framed file is 24 bytes (no payload). A file cannot exceed
4 GiB, the range of the size field.

FNV-1a 64 here and below: start at `0xcbf29ce484222325`; for each byte,
xor it in, then multiply by `0x100000001b3`.

## Encoding of the payload

| Type | Bytes | Encoding |
|---|---|---|
| `u8`, `u16`, `u32`, `u64` | 1, 2, 4, 8 | little-endian unsigned |
| `i32` | 4 | two's complement, little-endian |
| `f32`, `f64` | 4, 8 | IEEE 754 binary32 / binary64 bits, little-endian |
| bool | 1 | 0 or 1; any other byte is refused |
| enum | 1 | the enumerator's number; a number past the enum's last value is refused |
| string | 4 + n | `u32` byte count, then the bytes; no terminator, no encoding imposed |
| vector of T | 4 + … | `u32` element count, then the elements in order |
| index list | 4 + 4n | a vector of `u32` |

There is no padding and no alignment anywhere in the payload.

Two structures recur:

**Value** (21 bytes): `u8` type (`ValueType`: 0 bool, 1 int, 2 float,
3 float2, 4 float3, 5 quatf, 6 event), `i32` i, `f32` f[0], f[1], f[2], f[3].
Quatf is (x, y, z, w).

**Ref** (26 bytes): `u8` kind (`RefKind`: 0 none, 1 const, 2 slot, 3 wire),
`u32` index, then a Value (the constant; present whatever the kind).

`0xffffffff` (`kNone`) in an index field means "none".

## Version 1 payload

### Fixed part

Offsets are from the start of the file.

| Offset | Type | Field |
|---|---|---|
| 16 | `f64` | `tickRate` |
| 24 | `u64` | `seed` |
| 32 | `u32` | `rig.rigexecFormatVersion` |
| 36 | `u32` | `rig.registryAbiVersion` |
| 40 | `u64` | `rig.tableHash` |
| 48 | `u32` | `entryMachine` |
| 52 | `u32` | `manipReleaseBlendTicks` |
| 56 | `u32` | `manipHeldSlot` |
| 60 | `u32` | `opStateWords` |
| 64 | `u32` | slot count; the first slot follows |

`Program::formatVersion` is not in the payload: the header holds it.

### Tables

Fourteen tables follow the fixed part, each a vector, in this order. Field
order within an element is as listed.

| # | Table | Element |
|---|---|---|
| 1 | slots | `SlotDef`: enum type (`ValueType`), Value initial, enum merge (`MergeRule`: none, max, or, sum), string label |
| 2 | sources | `SourceDef`: enum kind (`SourceKind`: player, ai, timeline, network, script), `i32` priority, enum arbitration (`Arbitration`: override, blend, max), bool enabled, bool upstream, string label |
| 3 | channels | `ChannelDef`: enum type, enum direction (in, out), enum semantic (custom, move, look, action), `u32` slot, Value defaultValue, bool hasRange, `f32` rangeMin, `f32` rangeMax, string label |
| 4 | op names | string |
| 5 | ops | `OpDef`: `u32` opName (index into table 4), `u16` opVersion, vector of Ref inputs, `u32` firstWire, `u32` firstState, string label |
| 6 | wires | enum `ValueType`, one byte per wire |
| 7 | slot writes | `SlotWriteDef`: Ref source, `u32` slot |
| 8 | machines | `MachineDef`: `u32` initialState, `u32` parentState, `u32` maxTransitionsPerTick, index list states, string label |
| 9 | states | `StateDef`: `u32` machine, `u32` childMachine, `u32` minTicks, bool resetOnEnter, index lists onEnter, onUpdate, onExit, transitions, string label |
| 10 | transitions | `TransitionDef`: `u32` to, Ref guard, `i32` priority, `u32` blendTicks, enum curve (linear, smoothstep, easeIn, easeOut), enum mode (crossfade, inertialize), bool interruptible, string label |
| 11 | outputs | `OutputDef`, below |
| 12 | taps | `TapDef`: `u32` rigOpOutput, `u32` slot, enum reduce (latest, any, all, min, max), `f32` confidence, string label |
| 13 | sensors | `SensorDef`: enum kind (sight, hearing, navQuery, raycast, proximity), `f32` range, `f32` fov, `u32` periodTicks, `u32` originInput, vector of string filterTags, `u32` resultSlot, string label |
| 14 | goals | `GoalDef`: Ref score, `f32` weight, `u32` commitTicks, `u32` enterState, string label |

Enumerators are numbered from 0 in the order shown, as in `program.h`.

**`OutputDef`** stores the fields of every output kind, whatever its kind;
fields a kind does not use hold their defaults.

| Group | Fields, in order |
|---|---|
| all kinds | enum kind (`OutputKind`: rigBinding, layerDrive, event, locomotion), bool always, string label |
| binding and layer | Ref source, `u32` rigInput, `u8` hostKind |
| binding | enum targetKind (control, ikGoal, moverInput, hostInput), enum space (world, character, parent), Ref weight, `f32` smoothing (seconds), bool holdOnExit |
| layer | `f32` value, `u32` fadeTicks, `f32` rangeMin, `f32` rangeMax |
| event | Ref trigger, enum edge (rising, falling, level), `u32` windowTicks, index list payloadSlots |
| locomotion | enum mode (rootMotion, capsule, procedural, learned), Ref move, `u32` rootInput, `u8` rootHostKind, `f32` maxSpeed, `f32` maxAccel, `f32` turnRate, bool deterministic |

`hostKind` and `rootHostKind` are plain bytes numbered as rigExec's
`RigExecHostValueKind` (`libs/brainBinary/hostKinds.h`). The reader does
not range-check the bytes of fields an output's kind does not use;
`ValidateProgram` checks the ones it does use (below).

Nothing may follow the last table: trailing payload bytes are refused.

## Writing

`WriteProgram` validates the program (`ValidateProgram`), refuses an enum
value out of range, and always writes `kBrainFormatVersion`. The bytes are a
pure function of the program: equal programs give equal files, so files can
be compared and cached by content.

## Reading and refusal

`ReadProgram` never reads outside the buffer it is given, allocates nothing
sized by an unchecked count, and leaves the caller's `Program` untouched on
a refusal. Checks, in order, each with its own message:

1. Null bytes or a null program.
2. Magic: a buffer of at least 8 bytes that does not start with `BRAINEXE`
   is "not a .brainexec file".
3. Shorter than 24 bytes: truncated.
4. Version newer than this build reads: refused, with both versions and
   "recompile with a newer usdBrain to read it".
5. The size field differs from the number of bytes given: truncated or
   padded.
6. The checksum does not match: corrupted.
7. Version older than this build writes: the payload is upgraded in memory
   (below); no upgrader for a version on the way is a refusal that says to
   recompile the brain from its source.
8. Decoding: every read is bounds-checked ("the file is truncated: … needs
   n bytes at payload byte p"); a count is refused unless that many
   elements of the smallest possible size fit in the bytes that remain; a
   bool that is not 0 or 1 and an enum out of range are refused with their
   payload offset.
9. Bytes left after the last table.
10. `ValidateProgram`: "the file holds an invalid program: …".

`PeekFormatVersion` reads the magic and the version field only.

### What ValidateProgram checks

Every cross-reference that the tables alone can settle: the format version
and tick rate (finite, in (0, 1000]); every slot, wire, state, machine,
transition, output and op name index inside its table; value types known,
a slot's initial value and a channel's default of the declared type (an
event channel may fill a bool slot); a slot write's source of its slot's
type; machine and state links that agree in both directions, an initial
state that is the machine's child, between 1 and 64 transitions per tick,
an entry machine that is top-level, no machine nested inside itself
(among all machines, whether or not the entry machine reaches them) and
none nested deeper than 64; a transition that stays in its machine; a
goal whose enter state belongs to the entry machine or a machine nested
in it; a guard and an event trigger that are
bool, a weight and a goal score that are float, a locomotion move that is
float2 or float3; an output named by a state not marked `always`; a tap
with a rig op output, a sensor with a non-zero period.

And what the rig writes need, so that the runtime never has to skip one:

- a RigBinding's source type can be written to its `hostKind` (Float to
  double or float, Bool to bool, Int to int, Float3 to vec3d, vec3f or
  matrix4d, Quatf to matrix4d);
- a LayerDrive's `hostKind` is double or float;
- a Locomotion's `rootHostKind` is vec3d, vec3f or matrix4d when it names a
  root input (`rootInput` is not none), in every mode;
- the outputs that write one rig host input (a RigBinding's or LayerDrive's
  `rigInput`, a Locomotion's `rootInput`) are of one output kind, name the
  same host kind for it, and, for RigBindings, have sources of one value
  type.

A file that breaks one of these is refused by `ReadProgram` like any other
invalid program, and `WriteProgram` does not write one. The format itself
did not change: these are rules about values the version 1 layout already
held, so the format version stays 1.

### Limits

`ValidateProgram` checks sizes before anything else, so a program over a
limit is refused without its tables being walked. The limits are named
constants of `libs/brainBinary/program.h`. They are **not part of the
encoding**: counts are still `u32` on disk, the bytes of every program
within the limits are what they were, and the format version stays 1. A
file over a limit is an invalid program (step 10 of the reading order),
for example "the source table has 6000 entries, the limit is 256".

| Limit | Value | Constant |
|---|---|---|
| slots, ops, op names, wires, slot writes, states, transitions, outputs | 1,048,576 each | `kMaxSlots`, `kMaxOps`, `kMaxWires`, `kMaxSlotWrites`, `kMaxStates`, `kMaxTransitions`, `kMaxOutputs` |
| channels | 4,096 | `kMaxChannels` |
| sources | 256 | `kMaxSources` |
| machines, taps, sensors, goals | 65,536 each | `kMaxMachines`, `kMaxTaps`, `kMaxSensors`, `kMaxGoals` |
| `maxTransitionsPerTick` of a machine | 64 | `kMaxTransitionsPerTick` |
| depth of nested machines (the entry machine is 1) | 64 | `kMaxMachineDepth` |
| `opStateWords` | 255 × the number of ops | `kMaxOpStateWords` |

Why these: an instance allocates in proportion to the tables, and to
channels × sources for the pending pushes (at most about a million
entries), so the limits bound what a file of a few bytes per entry can
make `Brain::Create` allocate; `maxTransitionsPerTick` and the machine
count bound the work of one tick; the nesting depth bounds the machine
walks. `opStateWords` cannot be checked exactly without the op registry
(an op has at most 255 state words); `Brain::Create`, which has the
registry, requires it to equal the sum of the state words of the ops the
program names, and refuses any other value.

It does not consult the op registry. Op arity, input and output types, op
versions and evaluation order are checked by `Brain::Create`, which is the
first point that has the registry.

## Versioning and the upgrader

- `kBrainFormatVersion` in `program.h` is the one version this code writes.
  It also reads every older version it has an upgrader for. Today that set
  is empty: version 1 is the first.
- A change to the payload layout raises `kBrainFormatVersion` and adds one
  step to `kUpgradeSteps` in `binary.cpp`. A step rewrites the **payload
  bytes** of version v into the layout of v + 1; the reader applies the
  steps in sequence and then decodes the result as the current version. The
  framing never changes, which is what lets any build identify any file.
- A newer file is never guessed at: it is refused.
- The enum numbers and `ValueType` numbers are part of the format. Add new
  enumerators at the end; never renumber.

The upgrade mechanism is exercised by `brainBinaryUpgradeTest` with test
steps (through `binaryInternal.h`), since no real step exists yet.

Checklist for a format change:

1. Raise `kBrainFormatVersion`; add the `UpgradeStep` from the old version.
2. Update the `Io` field lists and the minimum element sizes (`k…Min`) at
   the top of `binary.cpp`.
3. Update this page and [compat.md](compat.md); the root `CMakeLists.txt`
   picks the number up by itself.
4. Keep a file of the old version as a test fixture and read it in a test.

## The rig pin

A program's indices (rig inputs, op outputs) only mean something against the
rig they were resolved on. `Program::rig` (`RigPin`) records that rig:

| Field | Meaning |
|---|---|
| `rigexecFormatVersion` | rigExec's `.rigexec` format version at compile time |
| `registryAbiVersion` | rigExec's op registry ABI version at compile time |
| `tableHash` | `HashRigTable` of the rig's tables; **0 means compiled against no rig** |

`HashRigTable` is FNV-1a 64 over, in order: the host input count as a
`u64` (little-endian); for each host input in index order, the bytes of its
name, a zero byte, then its host kind byte; the published op output count
as a `u64`; for each op output in index order, the bytes of its name and a
zero byte. A result of 0 is replaced by 1, so a real table never hashes to
0. Op output **types** are not hashed; a tap whose output changed type is
caught when the taps are bound (`TapReader::Create`).

### Refusal rules

`brain::CheckRigPin(program, table, rigexecFormat, registryAbi, &error)`:

| Situation | Result |
|---|---|
| no rig bound (`table` null) and the pin's hash is 0 | accepted; the versions are not compared |
| no rig bound and the pin's hash is not 0 | refused: "the brain was compiled against a rig but none is bound" |
| the pin's `.rigexec` format differs from the rig's | refused, naming both versions |
| the pin's registry ABI differs from the host's | refused, naming both versions |
| the pin's hash differs from the table's hash | refused: "the rig's input and op output tables differ from the ones the brain was compiled against" |
| all three match | accepted |

Every refusal ends with "; recompile the brain against this rig (brainc)".
The checks run in the order shown, so a version mismatch is reported before
a table mismatch. A brain compiled against no rig (pin all zero) is refused
against any rig, on the format version.

Where the check runs:

- C++ with brainRig: `brain::CheckRigPin(program, reader, &error)` builds
  the table from an opened `.rigexec` and uses the versions of the rigExec
  this build was compiled against. `MakeRigPin(table)` produces the pin the
  scene walk stamps.
- C API: `brain_hash_rig_table` and `brain_program_check_rig`; an importer
  runs them at import time, see [c-api.md](c-api.md#1-importer).

The check is the caller's to run. `ReadProgram` and `Brain::Create` do not
know the rig and do not run it.
