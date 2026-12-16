# Integrating an engine through brain_c

`brain_c` is the C API over brainRuntime (`capi/brain_c.h`): what an Unreal,
Unity, Godot or ros2_control plugin calls to load a `.brainexec` and tick it.
No C++ type and no USD type crosses it. This page walks the seven pieces a
plugin needs, then gives a complete fixed-step loop and the rollback calls.

The header is the reference for each function, and every function it
declares is listed in the [function index](#function-index) at the end of
this page. What one tick does, in order, is in [tick.md](tick.md).

## Linking

```cmake
find_package(usdBrain CONFIG REQUIRED)
target_link_libraries(myPlugin PRIVATE usdBrain::brain_c)          # shared
# or: target_link_libraries(myPlugin PRIVATE usdBrain::brain_c_static)
```

The shared library exports only the `brain_*` functions and depends on the
C++ runtime and nothing else: no OpenUSD, no TBB, no rigExec. The static
variant defines `BRAIN_C_STATIC` for its consumers and must be linked by a
C++ linker. A project that links the static library without CMake defines
`BRAIN_C_STATIC` itself before including `brain_c.h`; on Windows the
header would otherwise declare every function `dllimport`.

Check at start-up that the library is the one the plugin was compiled for:

```c
if (brain_api_version() != BRAIN_C_API_VERSION) { /* refuse to load */ }
```

## Conventions

- **Handles.** `brain_program` is a loaded, immutable program; any number of
  `brain_instance`s can be created from one. An instance keeps the program
  alive by itself: `brain_program_free` may be called before
  `brain_destroy`, and the instance stays fully usable. Only the strings a
  `brain_program_*` lookup returned die with the handle they came from.
- **Threads.** One `brain_instance` is used from one thread at a time.
  Separate instances share nothing mutable: they may be created, ticked
  and destroyed on different threads at the same time, from one shared
  `brain_program`, and the first `brain_create` of a process is as safe
  as any other (the op registry it binds against locks itself). A
  `brain_program` is immutable once loaded; any number of threads may read
  it and create from it, and `brain_load` and `brain_program_free` of
  *different* handles may run concurrently. What is not safe: two threads
  in one instance, freeing a handle another thread is using, and ticking
  a body on one thread while its upstream mind ticks on another (the body
  reads the mind inside its own `brain_tick`).
- **Calling convention.** Every function, and every callback of
  `brain_host`, is `BRAIN_C_CALL`: cdecl, the C default of every platform
  `brain_c` builds on. The macro spells `__cdecl` out on 32-bit x86
  Windows, the one target where a compiler switch (`/Gz`, `/Gr`, `/Gv`)
  could change the default, and is empty elsewhere. A binding declares
  the functions and its callbacks cdecl.
- **Errors.** Functions that take `char **error` set it to a message on
  failure (NULL on success); free it with `brain_free_string`. Passing NULL
  for `error` is allowed. `int` results are 1 for success and 0 for failure.
- **Robustness.** Every entry point tolerates NULL handles, NULL pointers
  and out-of-range indices, and no C++ exception leaves the library. A
  tick allocates nothing and throws nothing of its own; an exception that
  escapes a host callback is caught by `brain_tick` and marks the instance
  failed ([below](#a-tick-that-fails)).
- **Limits.** A program has upper limits (table sizes, 64 transitions per
  machine per tick, 64 levels of nested machines;
  [brainexec-format.md](brainexec-format.md#limits)). `brain_load` refuses
  a file over any of them, so a small file cannot make `brain_create`
  allocate without bound or `brain_tick` run without bound.
- **Failure returns of the lookups.** For a NULL program or an index out of
  range, a count is 0, an index (`brain_program_find_*`,
  `brain_program_tap_rig_output`, `brain_program_tap_slot`,
  `brain_program_sensor_origin_input`) is `BRAIN_NONE`, a type or kind
  returned as `uint8_t` (`brain_program_channel_type`,
  `brain_program_slot_type`, `brain_program_tap_type`,
  `brain_program_output_kind`, `brain_program_sensor_kind`,
  `brain_program_sensor_result_type`) is `0xff`, a string is NULL and a
  float is 0. `brain_get_slot` and `brain_get_out_channel` return 0 and
  leave `*value` alone; `brain_get_active_state` returns `BRAIN_NONE`, also
  for a machine that is not running.
- **Finite values only.** `brain_push_input`, `brain_push_input_from`,
  `brain_push_drag` and `brain_feed_tap` return 0 and change nothing for a
  value with a NaN or infinite float component; a `query_sensor` answer
  with one, or with such a confidence, is dropped.
- **Indices, not names.** Channels, sources, slots, taps, outputs, sensors
  and rig inputs are addressed by index. Look labels up once, when binding
  (`brain_program_find_*`), never per tick. `BRAIN_NONE` means "not found".
- **Values.** `brain_value` is a type tag, an `int32_t` (bool, int, event)
  and four floats (float, float2, float3, quatf as x, y, z, w). Values read
  back from the library have every byte written, unused components zero, so
  they can be compared with `memcmp`. A NaN the brain computed reads back
  as the one quiet NaN `0x7fc00000` on every CPU
  ([tick.md](tick.md#determinism)).

### brain_value in other languages

`brain_value` is 24 bytes with natural alignment 4:

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | `type`, a `brain_value_type` |
| 1 | 3 | padding (the library writes zeros) |
| 4 | 4 | `i`, `int32_t` |
| 8 | 16 | `f`, four `float` |

The header checks this at compile time in C11 (`_Static_assert`) and C++
(`static_assert`); a C99 compiler has no such check, and the C99 driver
checks it when it runs. In C#, lay the struct out sequentially, which
gives the same offsets, and declare the functions cdecl:

```csharp
[StructLayout(LayoutKind.Sequential)]
public unsafe struct BrainValue          // 24 bytes
{
    public byte type;                    // offset 0; 3 bytes of padding follow
    public int i;                        // offset 4
    public fixed float f[4];             // offset 8
}

[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
public unsafe delegate void EmitEvent(IntPtr ctx, uint evt, byte phase,
                                      BrainValue* payload, UIntPtr payloadCount);

[DllImport("brain_c", CallingConvention = CallingConvention.Cdecl)]
public static extern int brain_push_input(IntPtr brain, uint channel, in BrainValue value);
```

`size_t` is `UIntPtr`, handles are `IntPtr`, and `brain_host` is a
sequential struct too: a `uint struct_size` first (set it to
`Marshal.SizeOf<BrainHost>()`), then `IntPtr ctx`, then one function
pointer per callback in header order. Keep the delegates alive for as long
as the instance. A GDExtension or any other C or C++ binding includes
`brain_c.h` directly, and nothing needs declaring twice; from GDScript,
values cross through the extension's own wrapper types, and a
`PackedByteArray` holding a `brain_value` uses the offsets above.

## The seven pieces

### 1. Importer

Runs when the asset is imported or cooked, and again when it is loaded.

1. Read the file into memory and call `brain_load`. A refused file returns
   NULL with the reason (wrong magic, truncated, corrupted, a newer format,
   an invalid program); show the message to the user as is.
2. **Check the rig at import time.** A brain's indices are only valid
   against the rig it was compiled for:

   ```c
   uint64_t hash = brain_hash_rig_table(input_names, input_kinds, input_count,
                                        op_output_names, op_output_count);
   if (!brain_program_check_rig(program, hash, rigexec_format, registry_abi, &error)) {
       /* refuse the asset; error says what differs and to recompile */
   }
   ```

   The tables are the rig's host inputs (name and `RigExecHostValueKind`
   number, in index order) and its published op output names (in index
   order), as the engine's `.rigexec` import sees them. `rigexec_format` and
   `registry_abi` are the `.rigexec` format version and op registry ABI of
   the rigExec runtime the engine embeds. For a brain bound to no rig, pass
   a hash of 0: the program must then be pinned to none.
   `brain_program_rig_hash`, `brain_program_rigexec_format` and
   `brain_program_registry_abi` return the pin for display or for a cheaper
   pre-check. The rules are in
   [brainexec-format.md](brainexec-format.md#the-rig-pin).
3. Resolve what the other pieces need to indices and store them with the
   asset: channels (`brain_program_channel_count`,
   `brain_program_find_channel`, `brain_program_channel_label`,
   `brain_program_channel_type`, `brain_program_channel_is_out`), sources
   (`brain_program_source_count`, `brain_program_find_source`,
   `brain_program_source_label`), taps (`brain_program_tap_count`,
   `brain_program_tap_rig_output`, `brain_program_tap_type`,
   `brain_program_tap_slot`, `brain_program_tap_label`), outputs
   (`brain_program_output_count`, `brain_program_output_label`,
   `brain_program_output_kind`), sensors (`brain_program_sensor_count` and
   the `brain_program_sensor_*` getters), and for a debugger slots
   (`brain_program_slot_count`, `brain_program_find_slot`,
   `brain_program_slot_label`, `brain_program_slot_type`), machines
   (`brain_program_machine_count`, `brain_program_machine_label`) and
   states (`brain_program_state_count`, `brain_program_state_label`).

`brain_format_version()` is the `.brainexec` version the library reads and
writes; `brain_load` itself refuses a file it cannot read.

### 2. Channel adapter

Maps the engine's input system (actions, axes, AI commands, network input)
onto the brain's In channels, and reads its Out channels.

- At bind time, pair each engine input with a channel index and check
  `brain_program_channel_type` against what the engine will send.
- Before each tick, push the current value:
  `brain_push_input(brain, channel, &value)` writes from source 0;
  `brain_push_input_from(brain, channel, source, &value)` names the source.
  A push returns 0, and changes nothing, for an unknown index, an Out
  channel, a disabled source, a value of the wrong type or a value with a
  NaN or infinite component.
- A channel nobody pushed takes its default on that tick, so push held
  inputs every tick. An event channel is pushed once, on the frame the
  action triggers.
- Several sources pushing one channel are arbitrated by priority; see
  "Sample inputs" in [tick.md](tick.md#1-sample-inputs).
- A source can be switched off and on while the brain runs (IntentSource
  `brain:enabled`): `brain_set_source_enabled(brain, source, enabled)`,
  read back with `brain_get_source_enabled`. It starts as authored. The
  next tick samples with the new setting: a disabled source takes no part
  in arbitration, pushes from it return 0, what it had pushed since the
  last tick is dropped, and an upstream link on it is not read. The
  setting is part of a snapshot.
- `brain_get_out_channel` reads an Out channel after a tick. The value has
  the channel's type (`brain_program_channel_type`): an event channel gives
  a `BRAIN_EVENT` even when the slot behind it is a bool. To chain two
  brains (a mind driving a body), use `brain_set_upstream(body, source,
  mind, &error)` and tick the mind first on every step. The body holds on
  to the mind: `brain_destroy(mind)` while a body is still linked only
  ends the handle, and the mind's state stays alive, frozen at its last
  tick, until every such body is destroyed or unlinked
  (`brain_set_upstream(body, source, NULL, NULL)`). Handles may therefore
  be destroyed in any order, as a garbage-collected wrapper will.

### 3. Tick driver

The brain runs on a fixed step of `1 / brain_program_tick_rate(program)`
seconds, independent of the frame rate. Accumulate frame time and run whole
steps; never scale the step. One step is:

1. push inputs (channel adapter), drags and tap values;
2. `brain_tick(brain)`, during which every host callback arrives;
3. evaluate the rig;
4. read the rig's op outputs and feed them as taps for the next step.

`brain_tick_count` is the number of steps run.

Create the instance with `brain_create(program, &host, seed, &error)`. The
`brain_host` struct is copied. The seed feeds the random ops; pass
`brain_program_seed(program)` to use the authored one, or your own per
character. Two instances with the same program, seed and inputs produce the
same results bit for bit.

**`brain_host` carries its own size.** Its first member is `uint32_t
struct_size`; set it to `sizeof(brain_host)` after zeroing the struct.
`brain_create` refuses a host whose `struct_size` is 0 or smaller than the
struct of the first header (which ended with `move_capsule`), with the
reason in `*error`. Later versions of the header only append callbacks: a
library newer than the plugin reads the callbacks the plugin's header had
and takes the rest as NULL, even one that lies partly inside `struct_size`,
and a library older than the plugin ignores what it does not know.
`drag_released` is the first appended callback; a plugin built before it
existed keeps working unchanged and is never called for a release.

#### Drags and what a release keeps

`brain_push_drag` holds a rig input at a dragged value, above the brain's
own write. On the tick that samples the release, after
`commit_rig_inputs` and before any `emit_event`, the host's
`drag_released(ctx, rig_input, value, commit)` is called once per released
input, in ascending input order: `value` is the last value the drag held
and `commit` the program's `brain_manip_commit`
(`brain_program_manip_commit`), which says what the author wants kept of
it. `BRAIN_COMMIT_NONE` keeps nothing. The other three are authoring
actions of a DCC, which the brain does not perform: `ANIMATION` and
`DEFAULT` are the viewport tools' Write: Animation and Write: Default,
and `LAYER` keys the pose into the anim layer whose influence is rig
input `brain_program_manip_layer_input`. An engine usually ignores them.
Whatever the mode, the brain blends the input back to its own value over
the release blend. `brain_program_manip_pause_while_held` says whether
the outputs writing an input stand still while a drag holds it
([tick.md](tick.md#rig-inputs)).

#### Clips

A layer drive with a clip writes the clip's time and weight to rig host
inputs on every tick, so an engine that plays the rig's `.rigexec` needs
nothing more. An engine that binds its own animation assets instead reads
`brain_program_output_clip_length` at bind time and `brain_get_clip_time`
after each tick: the time in seconds exactly as the brain keeps it, where
the host input may be a float. `brain_get_last_rig_write` gives the value
the brain last wrote to any rig input (a clip's weight, a blend space
parameter, a joint target).

#### A tick that fails

`brain_tick` cannot report an error through its return type, and it does
not need to for its own work: a tick allocates nothing and brainRuntime
throws nothing in one. What can throw is a host callback (a C++ engine's
bridge). `brain_tick` catches that exception, so it never unwinds through
C frames, and marks the instance **failed**:

- `brain_is_failed(brain)` returns 1, and `brain_last_error(brain)` gives
  the reason (the exception's `what()`), a string owned by the instance
  and valid until the next call on it;
- `brain_tick` does nothing, `brain_push_input`, `brain_push_input_from`,
  `brain_push_drag`, `brain_feed_tap` and `brain_set_source_enabled` return
  0, and `brain_snapshot` returns 0: the step was abandoned half way, so
  the state is not one a tick boundary produces;
- reads (`brain_get_slot`, `brain_get_active_state`, ...) still answer;
- a `brain_restore` that succeeds clears the failure, and the instance
  runs again from the restored tick. `brain_destroy` always works.

Check `brain_is_failed` after a tick wherever a callback can throw.

### 4. Pose bridge

Carries the brain's rig writes to the engine's rigExec runtime, and the
rig's results back.

Three callbacks write the rig:

```c
int  (BRAIN_C_CALL *set_rig_input)(void *ctx, uint32_t input, uint8_t host_kind, const void *value);
int  (BRAIN_C_CALL *reset_rig_input)(void *ctx, uint32_t input);
void (BRAIN_C_CALL *commit_rig_inputs)(void *ctx);
```

`input` is an index into the rig's host inputs. `host_kind` is numbered as
`rigExec::RigExecHostValueKind`, and `value` points at one element of that
kind, valid only during the call:

| `host_kind` | `value` points at |
|---|---|
| 0 double | one `double` |
| 1 float | one `float` |
| 2 bool | one `uint8_t`, 0 or 1 |
| 3 int | one `int32_t` |
| 4 matrix4d | 16 `double`, row-major, row-vector convention (translation in elements 12–14) |
| 6 vec3d | 3 `double` |
| 7 vec3f | 3 `float` |

No other kind is ever sent. `reset_rig_input` hands the input back to the
value the rig holds without a push. Within a tick, inputs arrive in
ascending index order, each at most once, followed by one
`commit_rig_inputs` if there was at least one set or reset. Forward the
three to the rig runtime's host-input interface (`SetHostInput`,
`ResetHostInput`, `CommitHostInputs` of `rigExec::RigExecHostInputs`). The
brain ignores the `int` the callbacks return; report a refused write on the
engine side.

After the rig evaluates, feed each tap: for tap `t`, read rig op output
`brain_program_tap_rig_output(program, t)`, convert it to a `brain_value` of
type `brain_program_tap_type(program, t)`, and call `brain_feed_tap(brain,
t, &value)`; a value of another type, or one with a NaN or infinite
component, is refused (returns 0) and the tap keeps what it had.
`brain_program_tap_label` names the tap and `brain_program_tap_slot` is the
slot it fills, for error messages and debug views. Which rig types convert to
which brain types is the table in `libs/brainRig/rigBinding.h`. For an array
output, feed once per element; the brain reduces them by the tap's rule. A
tap not fed keeps its last value and ages.

Direct manipulation uses the same inputs: `brain_push_drag(brain, rig_input,
&value, 1)` while the user holds a control and `brain_push_drag(brain,
rig_input, NULL, 0)` on release. The brain writes the dragged value in place
of its own and blends back after the release. `brain_held_rig_inputs(brain,
inputs, cap)` lists the rig inputs a drag is holding as of the last tick,
in ascending order (it returns how many there are and writes at most `cap`
of them): the controls behind the brain's manip held slot, by index.

### 5. Root motion bridge

```c
void (BRAIN_C_CALL *move_capsule)(void *ctx, const float velocity[3], float dt);
```

Called once per tick for each active capsule Locomotion output, before the
rig writes. `velocity` is the desired velocity in character space, in
metres per second, already limited by the output's maximum speed and
acceleration; `dt` is the tick length. Hand it to the engine's character
controller. The brain does not read back where the capsule ended up; feed
that through a channel or a tap if the brain needs it. Only capsule mode
calls this ([limitations](tick.md#known-limitations)).

### 6. Event bridge

```c
void (BRAIN_C_CALL *emit_event)(void *ctx, uint32_t event, uint8_t phase,
                                const brain_value *payload, size_t payload_count);
```

Called when an Event output fires, opens or closes. `phase` is a
`brain_event_phase`:

| `phase` | When |
|---|---|
| `BRAIN_PHASE_FIRE` (0) | an event with no window triggered |
| `BRAIN_PHASE_OPEN` (1) | an event with a window (`brain:window` > 0) triggered: its window is now open |
| `BRAIN_PHASE_CLOSE` (2) | that window has run its length; always follows its open, by exactly the window's ticks, also when the event's state has exited in between |

An event cannot open again while its window is open; a hit window is the
ticks from an open to its close ([tick.md](tick.md#events)).

`event` is the output's index. At bind
time, walk the outputs once: those for which
`brain_program_output_kind(program, output)` is `BRAIN_OUTPUT_EVENT` are
the events, and `brain_program_output_label` gives each one's name for the
lookup of the engine-side handler. (The other kinds are
`BRAIN_OUTPUT_RIG_BINDING`, `BRAIN_OUTPUT_LAYER_DRIVE` and
`BRAIN_OUTPUT_LOCOMOTION`.) `payload` holds the values of the output's payload
slots as of the tick of the call (a close carries the values at the
close), in order, and is valid only during the call (NULL when
`payload_count` is 0). Events arrive after the rig commit, in output order;
when one output closes and opens on the same tick, the close comes first.
Do not call back into the same `brain_instance` from the callback; queue the
event and act on it after `brain_tick` returns.

### 7. World query bridge

```c
int (BRAIN_C_CALL *query_sensor)(void *ctx, uint32_t sensor, brain_value *result, float *confidence);
```

Called at the end of a tick for each sensor whose period is due. `*result`
arrives preset to the zero of the sensor's result type and `*confidence` to
1, so fill in the components and return 1; return 0 for "no answer". The
answer lands in the brain's slot on the **next** tick. An answer whose type
is not the sensor's result type, or that has a NaN or infinite component or
confidence, is dropped.

What a sensor asks for is read once, at bind time, from the program:
`brain_program_sensor_kind` (0 sight, 1 hearing, 2 nav query, 3 raycast,
4 proximity), `_sensor_range` (metres), `_sensor_fov` (degrees),
`_sensor_origin_input` (the rig host input of its origin, or `BRAIN_NONE`),
`_sensor_filter_tag_count` / `_sensor_filter_tag`, `_sensor_result_type`
(the type an answer must have), `_sensor_period_ticks` and `_sensor_label`
(each spelled out in the [function index](#function-index)).
The brain passes only the index per query; how a kind is turned into an
engine query is the plugin's to define.

The query must be answered inside the call. For determinism and rollback
the answer has to be a function of world state the engine can reproduce; an
asynchronous query should return the latest completed result.

## Callback order within brain_tick

`move_capsule` (per capsule output), `set_rig_input` / `reset_rig_input`
(ascending input index), `commit_rig_inputs` (once, if anything was
written), `drag_released` (ascending input index, on the tick a drag is
released), `emit_event` (output order; a close before an open of the same
output), `query_sensor` (sensor order). Any callback may be NULL; the brain
then drops that output.

## A complete fixed-step loop

This program loads a `.brainexec`, checks it against the rig, and runs
fixed steps from a frame loop. The "rig" is a stand-in array so the example
is self-contained; an engine forwards the three rig callbacks to its
rigExec runtime instead. It is compiled and run by `bin/test_install.sh`
(the consumer test extracts it from this page), so it cannot go stale.

<!-- BEGIN EXAMPLE engineLoop.c -->
```c
#include "brain_c.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Stand-in for the engine's rig runtime and character controller. */
enum { RIG_INPUT_COUNT = 64 };
typedef struct character {
    double rig_inputs[RIG_INPUT_COUNT][16];
    int rig_commits;
    float velocity[3];
    int events;
} character;

/* Bytes of one element of each host kind the brain sends. */
static size_t
host_kind_size(uint8_t host_kind)
{
    switch (host_kind) {
    case 0: return sizeof(double);      /* double */
    case 1: return sizeof(float);       /* float */
    case 2: return sizeof(uint8_t);     /* bool */
    case 3: return sizeof(int32_t);     /* int */
    case 4: return 16 * sizeof(double); /* matrix4d */
    case 6: return 3 * sizeof(double);  /* vec3d */
    case 7: return 3 * sizeof(float);   /* vec3f */
    default: return 0;
    }
}

/* Pose bridge: the brain writes rig host inputs. */
static int
set_rig_input(void *ctx, uint32_t input, uint8_t host_kind, const void *value)
{
    character *c = (character *)ctx;
    const size_t size = host_kind_size(host_kind);
    if (input >= RIG_INPUT_COUNT || size == 0)
        return 0;
    memcpy(c->rig_inputs[input], value, size); /* engine: SetHostInput */
    return 1;
}

static int
reset_rig_input(void *ctx, uint32_t input)
{
    character *c = (character *)ctx;
    if (input >= RIG_INPUT_COUNT)
        return 0;
    memset(c->rig_inputs[input], 0, sizeof(c->rig_inputs[input])); /* ResetHostInput */
    return 1;
}

static void
commit_rig_inputs(void *ctx)
{
    ((character *)ctx)->rig_commits++; /* engine: CommitHostInputs */
}

/* Root motion bridge. */
static void
move_capsule(void *ctx, const float velocity[3], float dt)
{
    character *c = (character *)ctx;
    (void)dt;
    memcpy(c->velocity, velocity, sizeof(c->velocity)); /* engine: move the controller */
}

/* Event bridge: queue it; do not call the brain from here. */
static void
emit_event(void *ctx, uint32_t event, uint8_t phase, const brain_value *payload,
           size_t payload_count)
{
    (void)event;
    (void)phase; /* BRAIN_PHASE_FIRE, or the OPEN and CLOSE of a window */
    (void)payload;
    (void)payload_count;
    ((character *)ctx)->events++;
}

/* World query bridge: no answer in this example. */
static int
query_sensor(void *ctx, uint32_t sensor, brain_value *result, float *confidence)
{
    (void)ctx;
    (void)sensor;
    (void)result;
    (void)confidence;
    return 0;
}

static uint8_t *
read_file(const char *path, size_t *size)
{
    FILE *file = fopen(path, "rb");
    uint8_t *bytes = NULL;
    long length;
    if (!file)
        return NULL;
    if (fseek(file, 0, SEEK_END) == 0 && (length = ftell(file)) >= 0 &&
        fseek(file, 0, SEEK_SET) == 0) {
        bytes = (uint8_t *)malloc(length ? (size_t)length : 1);
        if (bytes && fread(bytes, 1, (size_t)length, file) != (size_t)length) {
            free(bytes);
            bytes = NULL;
        }
        *size = (size_t)length;
    }
    fclose(file);
    return bytes;
}

/* One fixed step: inputs, tick, rig, taps. */
static void
fixed_step(brain_instance *brain, const brain_program *program, character *c,
           uint32_t move_channel, float stick)
{
    uint32_t tap;

    /* Channel adapter: held inputs are pushed on every step. */
    if (move_channel != BRAIN_NONE) {
        brain_value value;
        memset(&value, 0, sizeof(value));
        value.type = BRAIN_FLOAT;
        value.f[0] = stick;
        brain_push_input(brain, move_channel, &value);
    }

    /* The callbacks above arrive inside this call. */
    brain_tick(brain);

    /* Engine: evaluate the rig here (rigExec Execute). */

    /* Pose bridge, back: each tap takes its rig op output's value. */
    for (tap = 0; tap < brain_program_tap_count(program); ++tap) {
        const uint32_t rig_output = brain_program_tap_rig_output(program, tap);
        brain_value value;
        memset(&value, 0, sizeof(value));
        value.type = brain_program_tap_type(program, tap);
        /* Engine: fill value from rig op output rig_output. */
        (void)rig_output;
        (void)c;
        brain_feed_tap(brain, tap, &value);
    }
}

int
main(int argc, char **argv)
{
    character hero;
    brain_host host;
    brain_program *program;
    brain_instance *brain;
    char *error = NULL;
    uint8_t *bytes;
    size_t size = 0;
    uint32_t move_channel;
    double step, accumulator = 0.0;
    int frame;

    if (argc < 2) {
        printf("usage: engineLoop <file.brainexec> [in-channel-label]\n");
        return 2;
    }
    if (brain_api_version() != BRAIN_C_API_VERSION) {
        printf("brain_c is API %u, this was compiled for %u\n",
               (unsigned)brain_api_version(), (unsigned)BRAIN_C_API_VERSION);
        return 1;
    }

    /* 1. Importer: load, then check the rig the brain was compiled for. */
    bytes = read_file(argv[1], &size);
    if (!bytes) {
        printf("cannot read %s\n", argv[1]);
        return 1;
    }
    program = brain_load(bytes, size, &error);
    free(bytes); /* the program keeps nothing of the buffer */
    if (!program) {
        printf("refused: %s\n", error ? error : "unknown reason");
        brain_free_string(error);
        return 1;
    }
    {
        /* Engine: the tables, format and ABI of its .rigexec. This example
         * has no rig, which is a hash of 0. */
        const uint64_t rig_hash = 0;
        const uint32_t rigexec_format = 0, registry_abi = 0;
        if (!brain_program_check_rig(program, rig_hash, rigexec_format,
                                     registry_abi, &error)) {
            printf("wrong rig: %s\n", error ? error : "unknown reason");
            brain_free_string(error);
            brain_program_free(program);
            return 1;
        }
    }

    /* 2. Channel adapter: labels to indices, once. */
    move_channel = argc > 2 ? brain_program_find_channel(program, argv[2])
                            : BRAIN_NONE;
    if (move_channel != BRAIN_NONE &&
        (brain_program_channel_is_out(program, move_channel) ||
         brain_program_channel_type(program, move_channel) != BRAIN_FLOAT)) {
        printf("channel %s is not a float in channel\n", argv[2]);
        move_channel = BRAIN_NONE;
    }

    /* 4-7. The bridges. */
    memset(&hero, 0, sizeof(hero));
    memset(&host, 0, sizeof(host));
    host.struct_size = sizeof(host); /* which callbacks this header has */
    host.ctx = &hero;
    host.set_rig_input = set_rig_input;
    host.reset_rig_input = reset_rig_input;
    host.commit_rig_inputs = commit_rig_inputs;
    host.move_capsule = move_capsule;
    host.emit_event = emit_event;
    host.query_sensor = query_sensor;

    brain = brain_create(program, &host, brain_program_seed(program), &error);
    if (!brain) {
        printf("cannot create: %s\n", error ? error : "unknown reason");
        brain_free_string(error);
        brain_program_free(program);
        return 1;
    }

    /* 3. Tick driver: whole fixed steps out of variable frame time. */
    step = 1.0 / brain_program_tick_rate(program);
    for (frame = 0; frame < 120; ++frame) {
        const double frame_seconds = frame % 2 ? 0.012 : 0.021; /* engine: delta time */
        accumulator += frame_seconds;
        while (accumulator >= step) {
            fixed_step(brain, program, &hero, move_channel, 1.0f);
            accumulator -= step;
        }
        /* Engine: render, interpolating between the last two poses. */
    }

    printf("ran %llu ticks, %d rig commits, %d events\n",
           (unsigned long long)brain_tick_count(brain), hero.rig_commits,
           hero.events);

    brain_destroy(brain);
    brain_program_free(program);
    return 0;
}
```
<!-- END EXAMPLE engineLoop.c -->

## Rollback with brain_snapshot and brain_restore

A snapshot is the instance's whole mutable state as bytes: tick counter,
slots, op state, machine states and cross-fades, smoothing, layer fades,
open event windows, source enables, drags, and inputs pushed but not yet
ticked ([contents](tick.md#snapshot-and-restore)).
The bytes are a pure function of the state, so two instances in the same
state give identical snapshots, which makes a snapshot a cheap
desynchronisation check as well.

Save:

```c
size_t need = brain_snapshot(brain, NULL, 0);     /* size for the current state */
if (need > buffer_cap) { /* grow the buffer */ }
size_t wrote = brain_snapshot(brain, buffer, buffer_cap);
```

`brain_snapshot` returns the size needed and writes only when `cap` is large
enough. **The size is not a constant of the program.** It varies from tick
to tick with the state (inputs pushed and not yet ticked, drags on inputs
no output writes, the transitions fired in the last tick), so size every
call: a buffer that was large enough last tick may be too small now, and a
return value above `cap` means nothing was written.

Roll back and resimulate:

```c
if (!brain_restore(brain, saved_bytes, saved_size)) {
    /* not a snapshot of this program and seed, or damaged: nothing changed */
}
for (tick = saved_tick + 1; tick <= present_tick; ++tick) {
    /* push the (corrected) inputs of that tick, feed its taps */
    brain_tick(brain);
    /* evaluate the rig */
}
```

Rules:

- A snapshot restores only into an instance of the **same program with the
  same seed**; anything else returns 0 and changes nothing. "The same
  program" means the same content: a snapshot carries a hash of the
  program's `.brainexec` bytes, so a recompiled brain that differs in one
  constant or one label refuses the snapshots of the old one, even though
  its tables have the same sizes. Instances created from two loads of the
  same file exchange snapshots freely.
- Snapshots are for rollback within one run of one build of the library.
  The layout has a version (3), and a library with another layout version
  refuses the bytes; do not store them in save games.
- A snapshot is also refused when it describes a state the program cannot
  be in (a machine active under a parent state that is not, more fired
  transitions than a tick can take, an index out of range), so edited
  bytes cannot put an instance into a state a tick would not survive.
- **The rig's inputs after a restore.** `brain_restore` calls no callback,
  so right after it the rig still holds every input the abandoned ticks
  set. What the library guarantees:
  1. The inputs the abandoned state had set and the restored state has
     not are queued. `brain_pending_rig_resets(brain, inputs, cap)` reads
     the queue (ascending; it returns the count and writes at most `cap`).
  2. The **next `brain_tick`** calls `reset_rig_input` for each queued
     input, in ascending input order together with its own writes, except
     for an input that tick sets or resets itself; it rewrites every input
     the restored state holds, as every tick does; and it calls
     `commit_rig_inputs`. The queue is then empty.
  3. So after the first tick following a restore, the set of rig inputs
     the brain holds, and their values, are exactly what they would be if
     the abandoned ticks had never run. Nothing lingers.
  4. Between the restore and that tick the rig is stale. A host that
     evaluates the rig in that gap calls `reset_rig_input` on the queued
     inputs itself (resetting one twice is harmless); inputs that both
     states had set keep the abandoned values until the tick rewrites
     them.
  The queue is not part of a snapshot. A second restore before a tick adds
  to it. With a NULL `reset_rig_input` the resets are dropped like any
  other output.
- The rig's own state (what its evaluation produced) is not in the
  snapshot either. Re-evaluate the rig during the resimulation, so the
  taps fed at each resimulated tick are the ones the original run fed.
- Sensor answers are inputs. A resimulated `query_sensor` must return what
  it returned the first time for the result to match.
- Callbacks fire again during resimulation: `emit_event` and `move_capsule`
  are called for the replayed ticks. Suppress or reconcile their effects on
  the engine side.
- Upstream links (`brain_set_upstream`) are not part of a snapshot; they
  stay as they are. Snapshot and restore the mind and the body together.
- A failed instance ([above](#a-tick-that-fails)) gives no snapshot;
  restoring one taken earlier is how it recovers.

## The robot path

A robot host that is not ros2_control drives a joint loop from C. The loop
is one hardware bridge of the program with the Safety it names; everything
it decides is described in [robot.md](robot.md).

```c
brain_joint_loop *loop = brain_joint_loop_create(program, 0, &error);
uint32_t joints = brain_joint_loop_joint_count(loop);

/* Brain thread, after each brain_tick and rig evaluation: one target
 * angle per joint, in the bridge's hardware order. */
brain_joint_loop_publish(loop, brain_tick_count(brain), targets, joints);

/* Hardware thread, at the bridge's rate (brain_program_bridge_rate): */
uint8_t trip = brain_joint_loop_step(loop, dt, measured_positions,
                                     measured_velocities, measured_efforts,
                                     command_positions, command_velocities,
                                     command_efforts, command_modes, joints);
```

Where the targets come from depends on the bridge's joints
(`brain_program_bridge_joint_source`): for `BRAIN_JOINT_FROM_RIG_INPUT`
the target is `brain_get_last_rig_write` of the joint's index; for the
other two sources the host reads the evaluated rig (`brainRig`'s
`JointAngleReader` does it for a `.rigexec` reader). `brain_joint_loop_step`
returns `BRAIN_TRIP_NONE` while running. After a trip the commands are
what the Safety's `onTrip` says, until `brain_joint_loop_reset` succeeds:
the e-stop request withdrawn (`brain_joint_loop_set_estop(loop, 0)`), a
target published since the trip, and a finite measured position per
joint. Publish from one thread and step from one thread; the two may
differ, and neither call allocates, locks or blocks.

## Function index

Every function `capi/brain_c.h` declares. `docsCApiCurrent` (ctest) and
`bin/lint` fail when the header declares one that is missing here, that
`capi/brain_c.map` does not export, or that the C99 driver
`tests/brainE2ECApi.c` never calls.

| Function | What it does |
|---|---|
| `brain_api_version` | the `BRAIN_C_API_VERSION` the library was built with |
| `brain_format_version` | the `.brainexec` format version it reads and writes |
| `brain_load` | a `brain_program` from `.brainexec` bytes; NULL with `*error` when refused |
| `brain_program_free` | frees the handle; instances created from it stay valid |
| `brain_free_string` | frees an error message |
| `brain_program_rig_hash`, `brain_program_rigexec_format`, `brain_program_registry_abi` | the rig pin: table hash (0: compiled against no rig), `.rigexec` format version, op registry ABI |
| `brain_program_tick_rate` | ticks per second |
| `brain_program_seed` | the authored seed, for `brain_create` |
| `brain_hash_rig_table` | the hash of a rig's host input and op output tables; never 0 for a table, 0 only for a NULL array with a non-zero count |
| `brain_program_check_rig` | 1 when the program may run against that rig. `rig_hash` 0 means "no rig is bound": the program must then be pinned to none, and the two versions are not compared |
| `brain_program_channel_count`, `brain_program_find_channel`, `brain_program_channel_label`, `brain_program_channel_type`, `brain_program_channel_is_out` | channels: count, index by label, label, `brain_value_type`, 1 for an Out channel |
| `brain_program_source_count`, `brain_program_find_source`, `brain_program_source_label` | sources: count, index by label, label |
| `brain_program_tap_count`, `brain_program_tap_rig_output`, `brain_program_tap_type`, `brain_program_tap_slot`, `brain_program_tap_label` | taps: count, the rig op output read, the value type to feed, the slot filled, label |
| `brain_program_output_count`, `brain_program_output_label`, `brain_program_output_kind` | outputs: count, label, `brain_output_kind` (`BRAIN_OUTPUT_EVENT` marks the indices `emit_event` reports) |
| `brain_program_slot_count`, `brain_program_find_slot`, `brain_program_slot_label`, `brain_program_slot_type` | slots: count, index by label, label, the `brain_value_type` `brain_get_slot` gives |
| `brain_program_machine_count`, `brain_program_machine_label` | state machines: count, label |
| `brain_program_state_count`, `brain_program_state_label` | states, numbered program-wide as `brain_get_active_state` returns them: count, label |
| `brain_program_sensor_count`, `brain_program_sensor_label`, `brain_program_sensor_kind`, `brain_program_sensor_range`, `brain_program_sensor_fov`, `brain_program_sensor_origin_input`, `brain_program_sensor_result_type`, `brain_program_sensor_period_ticks`, `brain_program_sensor_filter_tag_count`, `brain_program_sensor_filter_tag` | sensors: count, label, kind, range in metres, field of view in degrees, the rig input of the origin or `BRAIN_NONE`, the type an answer must have, how often the brain asks, and the filter tags |
| `brain_create` | an instance of a program with a host and a seed; it keeps the program alive. Refuses a host whose `struct_size` is 0 or too small |
| `brain_destroy` | ends the handle; the state lives on while another instance is linked to it as its mind |
| `brain_push_input`, `brain_push_input_from` | queue a value on an In channel from source 0 / a named source |
| `brain_push_drag` | queue a drag sample (held) or a release on a rig input |
| `brain_feed_tap` | feed a tap's value from the rig's last evaluation |
| `brain_set_upstream` | link an upstream source to a mind's Out channels, keeping the mind alive while linked; NULL unlinks |
| `brain_set_source_enabled`, `brain_get_source_enabled` | switch a source on or off from the next tick; read the setting |
| `brain_held_rig_inputs` | the rig inputs a drag is holding as of the last tick: count, and up to `cap` indices |
| `brain_tick` | one fixed step; does nothing on a failed instance |
| `brain_tick_count` | steps run so far |
| `brain_is_failed`, `brain_last_error` | 1 after an exception escaped a tick, until a restore succeeds; the reason, empty while not failed |
| `brain_get_slot` | a slot's value, in the slot's type |
| `brain_get_out_channel` | an Out channel's value, in the channel's type |
| `brain_get_active_state` | the active state of a machine, or `BRAIN_NONE` while it is not running |
| `brain_snapshot` | the instance's state as bytes; returns the size needed, which varies per tick; 0 on a failed instance |
| `brain_restore` | puts a snapshot of the same program and seed back, and clears a failure; 0 and no change otherwise |
| `brain_pending_rig_resets` | the rig inputs the next tick will reset after a restore: count, and up to `cap` indices |
| `brain_program_manip_commit`, `brain_program_manip_layer_input`, `brain_program_manip_pause_while_held` | direct manipulation as authored: the `brain_manip_commit` a release reports, the layer's rig input for `BRAIN_COMMIT_LAYER`, and whether held inputs pause their outputs |
| `brain_program_inner_rate` | `brain:innerRate`, Hz of the robot joint loop; 0 for none |
| `brain_program_output_clip_length` | seconds of the clip a layer drive plays; 0 without one |
| `brain_get_clip_time` | that clip's time as of the last tick, in seconds; 0 while it is not playing |
| `brain_get_last_rig_write` | the value the brain last wrote to a rig input, before conversion; 0 after a reset or before any write |
| `brain_program_bridge_count`, `brain_program_bridge_label`, `brain_program_bridge_rate`, `brain_program_bridge_joint_count` | hardware bridges: count, label, inner loop rate in Hz, joint count |
| `brain_program_bridge_hardware_joint`, `brain_program_bridge_joint_source`, `brain_program_bridge_joint_index` | a bridge joint: hardware interface id, the `brain_joint_source` of its target, and that source's index |
| `brain_joint_loop_create`, `brain_joint_loop_destroy` | a joint loop for one bridge and the Safety it names; NULL with `*error` for a bad bridge |
| `brain_joint_loop_joint_count` | its joint count |
| `brain_joint_loop_publish` | brain thread: the joint targets of one brain tick, radians; 0 and nothing published for a wrong count or a non-finite target |
| `brain_joint_loop_step` | inner thread: one step of `dt` seconds through Safety; writes position, velocity, effort and `brain_joint_mode` per joint and returns the `brain_trip_reason` |
| `brain_joint_loop_set_estop` | any thread: request or withdraw the e-stop; a request trips at the next step and the trip latches |
| `brain_joint_loop_reset` | inner thread: end a trip, when its preconditions hold; resumes from the measured positions |
| `brain_joint_loop_trip` | any thread: the loop's `brain_trip_reason` |

## Gaps

Things an integration will want that `brain_c` (API version 1) does not
expose yet. Each is available in the C++ API.

- **Tap reduce rules.** A tap's label, slot and value type are available;
  its reduce rule is not (the brain applies it, so a bridge rarely needs
  it).
- **Machine structure.** Machines and states have counts and labels, but
  nothing says which machine a state belongs to, which machine is the entry
  machine, or which states nest a machine.
- **Slot meta** (age, confidence, source), `IsBlending`, fired transitions.
- **The robot path's details.** A joint loop's limits, caps and watchdog
  are the program's and are not readable back; the dynamics hook
  (`JointLoop::SetDynamics`) and the loop's target and commanded-position
  getters are C++ only. Reading joint angles from a rig
  (`brain::JointAngleReader`) is in `brainRig`, C++ only. See
  [robot.md](robot.md).
- **A source's authored `enabled`** as the program has it; the instance's
  current setting is `brain_get_source_enabled`.
- **Held controls as names.** `brain_held_rig_inputs` gives rig input
  indices; the spec's token array of held controls is the host's to build
  from them.
- **Recording and replay** (`SetRecording`, `ReplayNextTick`).
- **Op registration.** External ops are registered in C++
  ([ops.md](ops.md#register-an-external-op)).
- **Compilation.** `brain_c` loads programs; it does not compile them.
