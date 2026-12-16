# Integrating an engine through brain_c

`brain_c` is the C API over brainRuntime (`capi/brain_c.h`): what an Unreal,
Unity, Godot or ros2_control plugin calls to load a `.brainexec` and tick it.
No C++ type and no USD type crosses it. This page walks the seven pieces a
plugin needs, then gives a complete fixed-step loop and the rollback calls.

The header is the reference for each function. What one tick does, in
order, is in [tick.md](tick.md).

## Linking

```cmake
find_package(usdBrain CONFIG REQUIRED)
target_link_libraries(myPlugin PRIVATE usdBrain::brain_c)          # shared
# or: target_link_libraries(myPlugin PRIVATE usdBrain::brain_c_static)
```

The shared library exports only the `brain_*` functions and depends on the
C++ runtime and nothing else: no OpenUSD, no TBB, no rigExec. The static
variant defines `BRAIN_C_STATIC` for its consumers and must be linked by a
C++ linker.

Check at start-up that the library is the one the plugin was compiled for:

```c
if (brain_api_version() != BRAIN_C_API_VERSION) { /* refuse to load */ }
```

## Conventions

- **Handles.** `brain_program` is a loaded, immutable program; any number of
  `brain_instance`s can be created from one. Keep the program alive for as
  long as its instances.
- **Threads.** One `brain_instance` is used from one thread at a time.
  Separate instances are independent. A `brain_program` may be read from
  several threads.
- **Errors.** Functions that take `char **error` set it to a message on
  failure (NULL on success); free it with `brain_free_string`. Passing NULL
  for `error` is allowed. `int` results are 1 for success and 0 for failure.
- **Robustness.** Every entry point tolerates NULL handles, NULL pointers
  and out-of-range indices, and no C++ exception leaves the library.
- **Indices, not names.** Channels, sources, slots, taps, outputs, sensors
  and rig inputs are addressed by index. Look labels up once, when binding
  (`brain_program_find_*`), never per tick. `BRAIN_NONE` means "not found".
- **Values.** `brain_value` is a type tag, an `int32_t` (bool, int, event)
  and four floats (float, float2, float3, quatf as x, y, z, w). Values read
  back from the library have every byte written, unused components zero, so
  they can be compared with `memcmp`.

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
   asset: channels (`brain_program_find_channel`, `_channel_type`,
   `_channel_is_out`), sources (`brain_program_find_source`), taps
   (`brain_program_tap_count`, `_tap_rig_output`, `_tap_type`), event
   outputs (`brain_program_output_count`, `_output_label`), sensors
   (`brain_program_sensor_count` and the `brain_program_sensor_*` getters),
   debug slots (`brain_program_find_slot`).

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
  A push returns 0 for an unknown index, an Out channel, a disabled source
  or a value of the wrong type.
- A channel nobody pushed takes its default on that tick, so push held
  inputs every tick. An event channel is pushed once, on the frame the
  action triggers.
- Several sources pushing one channel are arbitrated by priority; see
  "Sample inputs" in [tick.md](tick.md#1-sample-inputs).
- `brain_get_out_channel` reads an Out channel after a tick. To chain two
  brains (a mind driving a body), use `brain_set_upstream(body, source,
  mind, &error)` and tick the mind first on every step.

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

### 4. Pose bridge

Carries the brain's rig writes to the engine's rigExec runtime, and the
rig's results back.

Three callbacks write the rig:

```c
int  (*set_rig_input)(void *ctx, uint32_t input, uint8_t host_kind, const void *value);
int  (*reset_rig_input)(void *ctx, uint32_t input);
void (*commit_rig_inputs)(void *ctx);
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
t, &value)`; a value of another type is refused. Which rig types convert to
which brain types is the table in `libs/brainRig/rigBinding.h`. For an array
output, feed once per element; the brain reduces them by the tap's rule. A
tap not fed keeps its last value and ages.

Direct manipulation uses the same inputs: `brain_push_drag(brain, rig_input,
&value, 1)` while the user holds a control and `brain_push_drag(brain,
rig_input, NULL, 0)` on release. The brain writes the dragged value in place
of its own and blends back after the release.

### 5. Root motion bridge

```c
void (*move_capsule)(void *ctx, const float velocity[3], float dt);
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
void (*emit_event)(void *ctx, uint32_t event, const brain_value *payload, size_t payload_count);
```

Called when an Event output fires. `event` is the output's index;
`brain_program_output_label` gives its name for the bind-time lookup of the
engine-side handler. `payload` holds the values of the output's payload
slots, in order, and is valid only during the call (NULL when
`payload_count` is 0). Events arrive after the rig commit, in output order.
Do not call back into the same `brain_instance` from the callback; queue the
event and act on it after `brain_tick` returns.

### 7. World query bridge

```c
int (*query_sensor)(void *ctx, uint32_t sensor, brain_value *result, float *confidence);
```

Called at the end of a tick for each sensor whose period is due. `*result`
arrives preset to the zero of the sensor's result type and `*confidence` to
1, so fill in the components and return 1; return 0 for "no answer". The
answer lands in the brain's slot on the **next** tick. An answer whose type
is not the sensor's result type is dropped.

What a sensor asks for is read once, at bind time, from the program:
`brain_program_sensor_kind` (0 sight, 1 hearing, 2 nav query, 3 raycast,
4 proximity), `_sensor_range` (metres), `_sensor_fov` (degrees),
`_sensor_origin_input` (the rig host input of its origin, or `BRAIN_NONE`),
`_sensor_filter_tag_count` / `_sensor_filter_tag`, `_sensor_result_type`
(the type an answer must have), `_sensor_period_ticks` and `_sensor_label`.
The brain passes only the index per query; how a kind is turned into an
engine query is the plugin's to define.

The query must be answered inside the call. For determinism and rollback
the answer has to be a function of world state the engine can reproduce; an
asynchronous query should return the latest completed result.

## Callback order within brain_tick

`move_capsule` (per capsule output), `set_rig_input` / `reset_rig_input`
(ascending input index), `commit_rig_inputs` (once, if anything was
written), `emit_event` (output order), `query_sensor` (sensor order). Any
callback may be NULL; the brain then drops that output.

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
emit_event(void *ctx, uint32_t event, const brain_value *payload, size_t payload_count)
{
    (void)event;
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
slots, op state, machine states and cross-fades, smoothing, drags, and
inputs pushed but not yet ticked ([contents](tick.md#snapshot-and-restore)).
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
enough. The size varies with the state, so ask each time or keep headroom.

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
  same seed**; anything else returns 0 and changes nothing.
- The rig is not in the snapshot. Roll the rig runtime back with it, or
  re-evaluate it during the resimulation, so the taps fed at each
  resimulated tick are the ones the original run fed.
- Sensor answers are inputs. A resimulated `query_sensor` must return what
  it returned the first time for the result to match.
- Callbacks fire again during resimulation: `emit_event` and `move_capsule`
  are called for the replayed ticks. Suppress or reconcile their effects on
  the engine side.
- Upstream links (`brain_set_upstream`) are not part of a snapshot; they
  stay as they are. Snapshot and restore the mind and the body together.

## Gaps

Things an integration will want that `brain_c` (API version 1) does not
expose yet. Each is available in the C++ API.

- **Tap details.** A tap's value type is available
  (`brain_program_tap_type`); its label, slot and reduce rule are not.
- **Machines and states.** `brain_get_active_state` takes a machine index,
  but there is no machine count, no label lookup for machines or states.
- **Output kinds.** `brain_program_output_count` and `_output_label` cover
  every output; nothing says which ones are events.
- **Slot and source labels by index**, slot types, slot meta (age,
  confidence), `IsBlending`, fired transitions, the last rig write.
- **Recording and replay** (`SetRecording`, `ReplayNextTick`).
- **Op registration.** External ops are registered in C++
  ([ops.md](ops.md#register-an-external-op)).
- **Compilation.** `brain_c` loads programs; it does not compile them.
