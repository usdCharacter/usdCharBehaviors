# Debugger recordings: `.braintrace`

The spec's rewind-style debugger "records, per tick, slot values, active
states, fired transitions and taps. It scrubs the same recording in the DCC
or from an engine session." `libs/brainTrace` is that recording: a neutral,
USD-free file that an engine session writes and the DCC (or the
`braintrace` command line) reads, scrubs, resumes and re-simulates. The
determinism rules say "the per-tick input history is recorded. Replay,
rollback networking and golden tests all feed it back": a trace holds that
history, so a trace recorded in one build can be replayed in another and
checked bit for bit.

- [What is recorded](#what-is-recorded)
- [Recording: `TraceHost`, `TraceRecorder`, the ring](#recording)
- [Reading: seek, queries, resume](#reading)
- [The determinism check](#the-determinism-check)
- [The command line](#the-command-line)
- [The file format](#the-file-format)
- [Limits](#limits)
- [What a C API needs](#what-a-c-api-needs)

## What is recorded

One **frame** per tick the recorder captured (`brainTrace/format.h`,
`TraceFrame`):

| Part | Delta frame | Keyframe |
|---|---|---|
| slots: value and meta (write tick, confidence, source) | those whose value or meta changed since the previous frame | every slot |
| machines: active state and blend flag | those that changed | every machine |
| out channels (`Brain::GetOutChannel`) | those whose value changed | every Out channel |
| transitions fired this tick (`GetFiredTransitions`) | all | all |
| inputs the tick consumed | all | all |
| host calls of the tick | all | all |
| `Brain::Snapshot` | | the whole mutable state |

**Inputs** are the events the Brain's own recording holds
([tick.md](tick.md#recording-and-replay)): tap feeds and source switches in
arrival order, then channel pushes (with their source; pushes from an
upstream mind included) and drag samples as step 1 took them, then sensor
answers. They are what a replay needs; the taps fed this tick are the
`tap` inputs, and the sensor answers are both an input and part of the
`QuerySensor` host call that produced them.

**Host calls** are every call the tick made through `Host`, in call order,
with every byte they carried: `SetRigInput` (input, host kind and the
element's bytes), `ResetRigInput`, `CommitRigInputs`, `QuerySensor` (and the
answer: none, a value with its confidence, or a value of no known type),
`EmitEvent` (phase and payload), `MoveCapsuleOutput` (the Locomotion output,
velocity and dt) and `OnDragReleased` (value and commit). The rig writes of a
tick are its `set` and `reset` calls.

**Keyframes** fall on every tick that is a multiple of the keyframe interval,
on the first frame, and on every **seam**: a frame that does not continue
the one before it (after a gap in the captured ticks, a rollback, or a
dropped frame). A seam frame holds no host calls (the log may span several
ticks).

**Carried inputs.** Inputs fed between a `Tick` and its capture belong to
the next tick. Each frame records how many of the next frame's first inputs
arrived that way (`carried`); a keyframe's snapshot already holds them, and
replay and resume account for them.

## Recording

```cpp
#include "brainTrace/recorder.h"

brain::TraceHost traceHost(&engineHost);   // forwards every call unchanged
auto brain = brain::Brain::Create(program, &traceHost, &error);
brain::TraceRecorder recorder;
brain::TraceOptions options;
options.keyframeInterval = 60;             // one keyframe a second at 60 Hz
options.ringSeconds = 30;                  // the rewind buffer: the last 30 s
recorder.Attach(brain.get(), &traceHost, options, &error);

// Per tick, instead of brain->Tick():
recorder.Tick();                           // or Brain::Tick + CaptureFrame

// Off the tick path, when the user asks for it:
brain::TraceFileOutput out;
out.Open("bug.braintrace", &error);
recorder.SaveRing(&out, &error);
```

- **`TraceHost`** wraps the real host. `Brain` cannot change its host after
  `Create`, so a brain that may be recorded is created with a `TraceHost`;
  without a recorder it only forwards (one virtual call per host call).
- **`TraceRecorder::Attach`** checks the seed (a probe brain of the given
  seed must accept the brain's snapshot; `TraceOptions::useSeed` names a
  seed other than the program's), allocates the ring, switches the Brain's
  recording on and captures the current state as the first keyframe. While
  attached the Brain's recording belongs to the recorder: it is emptied
  after every capture, so it never grows.
- **The ring** is the rewind buffer: `ringBytes` (default 8 MiB) of encoded
  frames, allocated once. Whole keyframe groups are dropped, oldest first,
  to make room, and with `ringSeconds` also once the newer groups still
  cover that many seconds. A ring too small to keep the group a frame
  continues starts a new group with that frame as a keyframe; a keyframe
  larger than the whole ring is dropped and counted (`GetDroppedFrames`).
- **Streaming.** `StartStream(out)` writes the header; `Drain()` writes every
  completed keyframe group the ring holds that the stream has not;
  `FinishStream()` writes the rest and the index. Each chunk is flushed, so
  a crash loses at most the group being recorded and what was not drained.
  Groups the ring dropped before a drain are skipped and counted
  (`GetStreamSkippedFrames`); the next group written is a seam. The bytes do
  not depend on when `Drain` is called.
- **Rollback.** A capture whose tick is not the last tick + 1 starts a seam.
  When the tick went back (`Brain::Restore` to an earlier tick), the ring
  drops the frames of the abandoned ticks, so a saved ring holds the history
  the brain ended up with. A stream keeps the groups it already wrote and
  leaves out the re-simulated frames up to the next keyframe past them. A
  rollback of zero ticks (a Restore to the state of the last capture) cannot
  be seen from the tick number: call `NoteRestore()` right after it.
- **Non-perturbation.** The recorder reads the brain through const getters
  and `Snapshot`; the `TraceHost` passes every call and answer through
  unchanged. `brainTraceGolden` runs the end-to-end golden scripts of both
  example brains with and without a recorder, at keyframe intervals 1, 7 and
  60, and requires the same snapshot and host-call digest.
- **No allocation per tick.** Once warm, `CaptureFrame` allocates nothing:
  the frame scratch, the host call log, the snapshot buffer, the input lists
  and the Brain's recording reuse their storage (they grow only when a tick
  needs more than any before it), and the ring was allocated by `Attach`.
  `brainTraceNoAlloc` counts `operator new` over 2600 ticks with the ring
  wrapping and dropping groups. `SaveRing`, `StartStream`, `Drain` and
  `FinishStream` allocate and do I/O; call them between ticks.
- **Threads.** A `TraceHost`, its recorder and the brain are used from one
  thread at a time, the brain's; brainTrace takes no lock. A finished file
  (or bytes from `SaveRing` or a `TraceMemoryOutput`) may be read by a
  `TraceReader` on any thread, and after `Open` every const method of a
  reader may be called from several threads at once. Reading while
  recording is not supported: hand a reader the bytes of `SaveRing`.

Size: the worked example of `tests/exampleBrain.h` under the golden script
takes about 350 bytes a frame with a keyframe every 60 ticks (207 KB for 600
ticks), 470 bytes with one every 7 ticks, and 1.4 KB with every frame a
keyframe. Channel slots are written every tick, so their meta is in every
delta.

## Reading

```cpp
#include "brainTrace/reader.h"

brain::TraceReader reader;
reader.OpenFile("bug.braintrace", program, &error);  // or nullptr: embedded
brain::TraceState state;
reader.Seek(1234, &state);          // the full state at tick 1234
while (reader.Step(&state)) { ... } // forward, frame by frame
```

- `Open` takes the program the trace was recorded with (labels, `Resume`),
  or uses the embedded one, or none. A program whose content hash is not the
  header's is refused unless asked for (`allowProgramMismatch`).
- `Seek(tick)` rebuilds the state from the nearest keyframe at or before it
  and the deltas after: O(log n) to find the frame, then at most one
  keyframe interval of deltas. `seek == iterate` is checked at every tick of
  2000-tick runs with keyframe intervals of 1, 2, 7, 60, 97, 250, 5000 and a
  random one.
- Queries: `LastSlotChange(slot, tick)` (the last tick at or before `tick`
  on which the slot's value changed), `FindStateEntries(machine, state)`
  (every entry, with the transition that took it, or none for an entry by
  a parent's entry or a goal), `ListEvents(from, to)`.
- `Resume(tick, brain, host)` restores the nearest keyframe into a live
  brain of the same program and seed, replays the recorded inputs up to
  `tick` (the `TraceHost`, if given, answers no sensor meanwhile: the
  recorded answers are injected), and feeds the carried inputs of that tick.
  The brain is then as it was when that tick was captured, and the debugger
  can continue, or branch with other inputs. `brainTraceGolden` and
  `brainTraceResume` resume at keyframes, just after them and between them,
  continue with the recorded run's script, and require the same snapshots
  and host calls as the run.

## The determinism check

`VerifyTrace(reader, program)` re-simulates the whole trace from its
recorded inputs: it restores the first keyframe (and the keyframe after each
seam) into a fresh brain, then per frame replays the inputs, ticks, and
compares, in this order: the inputs the replay consumed, every slot and its
meta, the active states and blend flags, the fired transitions, the out
channels, the host calls, and at every keyframe the snapshot bytes (which
also cover what a frame does not show: op state, smoothing springs, fades,
clip positions). A sensor query whose answer the recording holds is replayed
without asking a host, so it is not compared; a query that got no answer is.
The report names the first tick that differs and what differed, with labels:

```
diverged at tick 137 (slot): tick 137: slot 1 "slot1" is float 5 in the trace, float 6 when re-simulated
```

The workflow for a desync between an engine and the DCC:

1. Record in the engine (an engine plugin through the C API below; in C++
   with `TraceHost` and `TraceRecorder`), and save the ring or the stream.
2. In the DCC, or on a build machine: `braintrace verify bug.braintrace
   --program hero.brainexec`. Exit 0 means this build reproduces the
   engine's run bit for bit. Exit 1 names the tick and the first difference:
   a determinism bug in one of the builds (or a kernel that is not a pure
   function of its inputs and state), or two builds that are not the same
   brain. Snapshots carry their layout version and the program's content
   hash, so both builds must share the snapshot layout (4) to verify.
3. To compare two recordings of one session (two platforms, two peers of a
   rollback session): `braintrace diff a.braintrace b.braintrace`.

What it has shown so far (`brainTraceVerify`, `brainTraceGolden`): the
golden runs of both example brains and the kitchen-sink program of the
runtime tests (sensors answered and not, goals, nested machines, random
ops, drags, source switches, carried taps, rollbacks) re-verify bit for bit
in this build; no determinism issue was found in the runtime. It pins the
tick of a recorded push, tap or sensor answer altered in the file (a
sensor answer one tick later, when it lands), of a recorded slot value or
host call changed, of a damaged keyframe snapshot, of a program with a
different transition blend, and of a kernel that misbehaves on one tick.
With a program whose content differs but whose behaviour does not (a
label), the trace verifies and the report says the program differs.

Verify with another program: a trace that starts at tick 0 is re-simulated
from a fresh brain, so the first observable difference is reported; a trace
that starts later cannot be (nothing can be restored across programs) and
the report is a `program` divergence. Programs with other table sizes are
refused outright.

## The command line

`braintrace` is USD-free (`tools/braintrace`). Exit status 0 ok, 1 failure
(a divergence, a difference, an unreadable file, an input the brain
refused), 2 usage; diagnostics go to stderr as `braintrace: ...`.

```sh
braintrace record hero.brainexec --script hero.script -o hero.braintrace --keyframe 30 --embed
braintrace info hero.braintrace
braintrace dump hero.braintrace --from 10 --to 20 --slots verticalSpeed,move
braintrace dump hero.braintrace --json
braintrace verify hero.braintrace --program hero.brainexec
braintrace diff engine.braintrace dcc.braintrace
braintrace export hero.braintrace --csv -o hero.csv
```

`dump` prints, per frame, the slots that changed (with meta), machine state
changes, out channels, fired transitions, inputs, host calls and keyframe
snapshot sizes, labelled from the program (`--program` or embedded).
`export` prints one row per tick with every float component of the chosen
slots (`move.x`, `move.y`) and every machine's active state, as CSV or JSON,
for plotting. `tools/braintrace/tests/golden/` holds the expected output.

### The input script

`record` drives a brain headless from a line-based script (`script.h`), for
tests and bug reports. `#` starts a comment.

```
tick <N> push <channel> <value...> [<source>]
tick <N> tap <tap> <value...>
tick <N> drag <rigInput> <type> <value...>
tick <N> release <rigInput>
tick <N> sensor <sensor> <value...> [<confidence>]
tick <N> sensor <sensor> none
tick <N> enable <source> on|off
end <N>
```

Commands of `tick N` are applied, in file order, just before tick N runs;
N is at least 1 and never decreases. Channels, sources, taps and sensors are
named by label or index. A value has as many components as its type (the
channel's, the tap slot's, the sensor result slot's, or the type named for a
drag: `bool int float float2 float3 quatf`); a bool or event is `true`,
`false`, `1` or `0`. A push without a source comes from source 0. A sensor
command answers that sensor's query of tick N, when it queries then. `end
N` runs through tick N; without it the script ends at the last tick it
names. A malformed line or an input the brain refuses fails with its line
number. An example is `tools/braintrace/tests/hero.script`.

## The file format

Little-endian throughout; floats are IEEE 754 bits. FNV-1a 64 is the hash of
`Brain::Snapshot` and of the `.brainexec` content hash (offset basis
`0xcbf29ce484222325`, prime `0x100000001b3`). The same run gives the same
bytes: nothing depends on addresses, time, or when the stream was drained.

```
header
chunk*        one per keyframe group: a keyframe and the delta frames after it
index
trailer
```

### Header

| Offset | Size | Field |
|---|---|---|
| 0 | 8 | magic `BRAINTRC` |
| 8 | 4 | format version (1) |
| 12 | 4 | header size H = 96 + E |
| 16 | 4 | flags: bit 0 the program is embedded; other bits 0 |
| 20 | 4 | keyframe interval, at least 1 |
| 24 | 8 | program content hash: FNV-1a 64 of the `.brainexec` bytes `WriteProgram` gives |
| 32 | 8 | tick rate (f64), in (0, 1000] |
| 40 | 8 | instance seed |
| 48 | 36 | table sizes, u32 each: slots, machines, states, transitions, channels, sources, taps, sensors, outputs |
| 84 | 4 | E: embedded program size (0 when not embedded) |
| 88 | E | the `.brainexec` bytes |
| 88 + E | 8 | FNV-1a 64 of bytes [0, 88 + E) |

A trace names its program by hash and does not repeat its labels: it is
opened together with its program, or carries it.

### Chunk

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | `FRMS` |
| 4 | 4 | P: payload size |
| 8 | 8 | the first frame's tick |
| 16 | 4 | frame count, at least 1 |
| 20 | 4 | flags: 1 (the first frame is a keyframe) |
| 24 | P | frames |
| 24 + P | 8 | FNV-1a 64 of the chunk before it |

The first frame of a chunk is a keyframe and no other is. Ticks increase
strictly through the file; a frame whose tick is not the previous tick + 1
must be a keyframe.

### Frame

```
u8   flags            bit 0 keyframe, bit 1 seam (always with bit 0)
u64  tick
u32  n, n x slot      u32 slot, value, u64 write tick, f32 confidence, u32 source
u32  n, n x machine   u32 machine, u32 active state (0xffffffff none), u8 blending 0|1
u32  n, n x out       u32 channel, value
u32  n, n x u32       fired transitions
u32  n, n x input     u8 kind, u32 index, u32 source, f32 confidence, value
u32  n, n x call      see below
u32  carried          inputs of the next frame that arrived before this capture
keyframe only:
u32  S, S bytes       Brain::Snapshot
```

Slots, machines and out channels are in ascending index order; a keyframe
lists every slot and machine, index k at position k. Input kinds are those
of `InputEvent::Kind`: 0 push (index channel, source the source), 1 drag
(index rig input, source 1 held / 0 released), 2 tap, 3 sensor answer, 4
source switch (source 1 on / 0 off). A frame that follows its predecessor
without a seam starts its input list with that frame's `carried` inputs,
which are tap feeds or source switches.

A **value** is a u8 `ValueType` (0 bool, 1 int, 2 float, 3 float2, 4 float3,
5 quatf, 6 event), then an i32 for bool, int and event, or the type's float
components (1 to 4 f32); unused components are not stored.

A **host call** is a u8 kind and:

| Kind | Call | Fields |
|---|---|---|
| 0 | `SetRigInput` | u32 input, u8 host kind, u8 n, n bytes (the element as the host received it: 8 double, 4 float, 1 bool, 4 int, 128 matrix4d, 24 vec3d, 12 vec3f; 0 for a kind the brain never writes) |
| 1 | `ResetRigInput` | u32 input |
| 2 | `CommitRigInputs` | |
| 3 | `QuerySensor` | u32 sensor, u8 answer (0 none, 1 a value, 2 a value of no `ValueType`); for 1: value, f32 confidence |
| 4 | `EmitEvent` | u32 output, u8 phase (0 fire, 1 open, 2 close), u32 n, n values |
| 5 | `MoveCapsuleOutput` | u32 output (0xffffffff for a direct `MoveCapsule`), f32 x, y, z, f32 dt |
| 6 | `OnDragReleased` | u32 input, value, u8 commit (`ManipCommit`) |

The element bytes of `SetRigInput` are in the host's byte order, which is
little-endian on every platform usdBrain supports.

### Index and trailer

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | `INDX` |
| 4 | 4 | N: chunks |
| 8 | 24 N | per chunk: u64 first tick, u64 chunk offset from the file start, u32 frame count, u32 0 |
| 8 + 24 N | 8 | FNV-1a 64 of the index before it |

followed by the 24-byte trailer, the last bytes of the file:

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | `TEND` |
| 4 | 4 | N |
| 8 | 8 | the index's offset |
| 16 | 8 | FNV-1a 64 of the 16 bytes before it |

### Versions and the upgrader

The version is that of the whole file. A reader of version V opens a file of
version V, and an older one through its upgrader table (one step per
version, each rewriting the whole image to the next version, as
[brainexec-format.md](brainexec-format.md) does for programs); format 1 is
the first, so the table is empty. A newer version is refused with "update
usdBrain". A change of the layout bumps the version and adds a step.

### Hostile and damaged input

`TraceReader::Open` never reads outside the bytes it is given and checks
every count against the bytes left before it allocates for it (each record
has a known minimum size; an embedded program and a snapshot are capped at
1 GiB, table sizes at the program limits of `program.h`). It refuses a file
whose header is short, foreign, of an unknown version, fails its checksum,
or has unknown flags. After the header it reads chunk by chunk, checking
each chunk's checksum and decoding every frame (indices inside their
tables, ascending, keyframes complete, ticks increasing, carried inputs
present); it stops at the first chunk that is cut short or damaged and keeps
the chunks before it, with `IsTruncated` and the reason in `GetWarning`. A
file cut by a crash therefore opens up to its last complete chunk. A missing
or damaged index, or one that disagrees with the chunks, is a warning; the
chunks are what count. `brainTraceFuzz` cuts a trace at every length and
flips bits with a fixed seed, with the checksums as they are and re-sealed
over the damage, and runs every reader call, `VerifyTrace` and `Resume` on
what opens, under AddressSanitizer and UndefinedBehaviorSanitizer.

Open validates every chunk once, which is linear in the file; seeks after it
use the frame table it built.

## Limits

What a trace does not hold:

- **The rig's own evaluation.** A trace holds what the brain wrote to the
  rig (the host calls) and what came back (tap feeds, sensor answers), not
  the poses, joint matrices or op outputs the rig computed from them. Clip
  drives appear as the clip time, weight and parameter inputs the brain
  wrote; the clip's pose data is the rig's.
- **What happens outside the brain.** A learned gait or any other policy the
  engine runs is recorded only as the inputs it pushes and the host calls it
  receives. In the runtime itself `RootMotion` and `Learned` locomotion
  compute a velocity that goes nowhere and `deterministic` is stored, not
  applied ([tick.md](tick.md#locomotion)); every value a trace replays is the
  deterministic brain's.
- **Upstream minds.** A body's pushes from an upstream mind are recorded as
  pushes from the upstream source, so the body replays without the mind;
  the mind is recorded by a recorder of its own.
- **Op state and other internals** are in keyframe snapshots only; a delta
  frame shows slots, states, out channels, fired transitions, inputs and
  host calls.
- **The robot joint loop** (`brainRobot`) runs between ticks at its own rate
  and is not recorded.
- **Snapshots are not a save format** ([tick.md](tick.md#snapshot-and-restore)):
  resuming and verifying need a build with the same snapshot layout. A
  trace that starts at tick 0 can still be compared from a fresh brain by
  `DiffTraces`.
- Rollbacks of zero ticks need `NoteRestore`; streams keep groups already
  written when a rollback goes back over them.

## What a C API needs

`brain_c` does not expose recording yet. An engine plugin that records in
the engine and verifies in the DCC needs, in the style of
[c-api.md](c-api.md):

```c
typedef struct brain_trace brain_trace;          /* a TraceRecorder */
typedef struct brain_trace_reader brain_trace_reader;

typedef struct brain_trace_options {
    uint32_t size;               /* sizeof(brain_trace_options) */
    uint32_t keyframe_interval;  /* ticks */
    uint64_t ring_bytes;
    double ring_seconds;         /* 0: as many as ring_bytes holds */
    int embed_program;
} brain_trace_options;

/* Creation: the instance's host must be wrapped in a TraceHost at
   brain_create, since a Brain cannot change its host afterwards. Either a
   flag in brain_create's options, or: */
brain_instance *brain_create_traced(const brain_program *program,
                                    const brain_host *host, uint64_t seed,
                                    int use_seed, char **error);

brain_trace *brain_trace_attach(brain_instance *brain,
                                const brain_trace_options *options, char **error);
void brain_trace_detach(brain_trace *trace);     /* frees it */
void brain_trace_capture(brain_trace *trace);    /* after each brain_tick */
void brain_trace_note_restore(brain_trace *trace);
void brain_trace_request_keyframe(brain_trace *trace);
uint64_t brain_trace_ring_first_tick(const brain_trace *trace);
uint64_t brain_trace_ring_last_tick(const brain_trace *trace);

/* Off the tick path. */
int brain_trace_save_ring(const brain_trace *trace, const char *path, char **error);
size_t brain_trace_save_ring_bytes(const brain_trace *trace, uint8_t *out, size_t cap);
int brain_trace_stream_start(brain_trace *trace, const char *path, char **error);
int brain_trace_stream_drain(brain_trace *trace, char **error);
int brain_trace_stream_finish(brain_trace *trace, char **error);

/* Reading and checking, for a plugin's own debugger UI or a CI job. */
brain_trace_reader *brain_trace_open(const uint8_t *bytes, size_t size,
                                     const brain_program *program, char **error);
void brain_trace_close(brain_trace_reader *reader);
uint64_t brain_trace_first_tick(const brain_trace_reader *reader);
uint64_t brain_trace_last_tick(const brain_trace_reader *reader);
int brain_trace_resume(const brain_trace_reader *reader, uint64_t tick,
                       brain_instance *brain, char **error);
/* 1 when the trace re-simulates bit for bit; 0 with the first divergence's
   tick and one-line message (free with brain_free_string). */
int brain_trace_verify(const brain_trace_reader *reader, const brain_program *program,
                       uint64_t *tick, char **message);
int brain_trace_diff(const brain_trace_reader *a, const brain_trace_reader *b,
                     uint64_t *tick, char **message);
```

`brain_trace_capture` must not allocate once warm, as `brain_tick` does not;
the rest may. A `brain_instance` created with `brain_create_traced` behaves
exactly as one created with `brain_create` while no recorder is attached.
