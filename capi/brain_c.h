#ifndef BRAIN_C_H
#define BRAIN_C_H

/* brain_c: the stable C API over brainRuntime, called by the Unreal,
 * Unity, Godot and ros2_control plugins. No C++ type and no USD type
 * crosses it. Values cross as brain_value.
 *
 * Threads. One brain_instance is used from one thread at a time. Separate
 * instances share nothing mutable: they may be created, ticked and
 * destroyed on different threads at once, from one shared brain_program,
 * and the first brain_create of a process is as safe as any other. A
 * brain_program is immutable after brain_load; any number of threads may
 * read it. An instance linked to an upstream mind reads the mind inside
 * its own brain_tick, so tick a mind and its bodies on one thread, or keep
 * the mind still while a body ticks.
 *
 * Calling convention. Every function and every brain_host callback is
 * BRAIN_C_CALL: cdecl, the platform's C default, spelled out on 32-bit
 * x86 Windows where a compiler option could otherwise change it. */

#include <stddef.h>
#include <stdint.h>

/* A program that links the static library defines BRAIN_C_STATIC (the
 * usdBrain::brain_c_static CMake target does it): its functions are then
 * neither imported nor exported. BRAIN_C_BUILD is set while the library
 * itself is compiled. */
#if defined(_WIN32)
#  if defined(BRAIN_C_STATIC)
#    define BRAIN_C_API
#  elif defined(BRAIN_C_BUILD)
#    define BRAIN_C_API __declspec(dllexport)
#  else
#    define BRAIN_C_API __declspec(dllimport)
#  endif
#else
#  define BRAIN_C_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32) && (defined(_M_IX86) || defined(__i386__))
#  define BRAIN_C_CALL __cdecl
#else
#  define BRAIN_C_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define BRAIN_C_API_VERSION 1
#define BRAIN_NONE 0xffffffffu

/* Numbered as brain::ValueType. */
typedef enum brain_value_type {
    BRAIN_BOOL = 0,
    BRAIN_INT = 1,
    BRAIN_FLOAT = 2,
    BRAIN_FLOAT2 = 3,
    BRAIN_FLOAT3 = 4,
    BRAIN_QUATF = 5,
    BRAIN_EVENT = 6
} brain_value_type;

/* 24 bytes, natural alignment 4: type at offset 0, three bytes of
 * padding, i at 4, f at 8. A binding in another language lays it out
 * sequentially with those offsets. */
typedef struct brain_value {
    uint8_t type; /* brain_value_type */
    int32_t i;    /* bool, int, event */
    float f[4];   /* float, float2, float3, quatf (x, y, z, w) */
} brain_value;

#if defined(__cplusplus)
static_assert(sizeof(brain_value) == 24, "brain_value is 24 bytes");
static_assert(offsetof(brain_value, type) == 0, "brain_value.type is at 0");
static_assert(offsetof(brain_value, i) == 4, "brain_value.i is at 4");
static_assert(offsetof(brain_value, f) == 8, "brain_value.f is at 8");
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(brain_value) == 24, "brain_value is 24 bytes");
_Static_assert(offsetof(brain_value, type) == 0, "brain_value.type is at 0");
_Static_assert(offsetof(brain_value, i) == 4, "brain_value.i is at 4");
_Static_assert(offsetof(brain_value, f) == 8, "brain_value.f is at 8");
#endif

/* Numbered as brain::OutputKind; what brain_program_output_kind returns. */
typedef enum brain_output_kind {
    BRAIN_OUTPUT_RIG_BINDING = 0,
    BRAIN_OUTPUT_LAYER_DRIVE = 1,
    BRAIN_OUTPUT_EVENT = 2,
    BRAIN_OUTPUT_LOCOMOTION = 3
} brain_output_kind;

/* Numbered as brain::EventPhase; the `phase` argument of emit_event. An
 * event without a window only fires. An event with a window opens when
 * it triggers and closes when its window has run. */
typedef enum brain_event_phase {
    BRAIN_PHASE_FIRE = 0,
    BRAIN_PHASE_OPEN = 1,
    BRAIN_PHASE_CLOSE = 2
} brain_event_phase;

typedef struct brain_program brain_program;
typedef struct brain_instance brain_instance;

/* Callbacks the engine implements. Any may be NULL; the brain then drops
 * that output. They are called only inside brain_tick, on its thread.
 * host_kind is numbered as rigExec::RigExecHostValueKind, and value
 * points at one element of that kind.
 *
 * struct_size is the first member and the caller sets it to
 * sizeof(brain_host): it is how the library knows which callbacks the
 * caller's header had. Later versions only append members; a callback
 * past struct_size is taken as NULL. brain_create refuses a struct_size
 * of 0 or one smaller than this version's struct. */
typedef struct brain_host {
    uint32_t struct_size;
    void *ctx;
    int (BRAIN_C_CALL *set_rig_input)(void *ctx, uint32_t input,
                                      uint8_t host_kind, const void *value);
    int (BRAIN_C_CALL *reset_rig_input)(void *ctx, uint32_t input);
    void (BRAIN_C_CALL *commit_rig_inputs)(void *ctx);
    int (BRAIN_C_CALL *query_sensor)(void *ctx, uint32_t sensor,
                                     brain_value *result, float *confidence);
    /* phase is a brain_event_phase. */
    void (BRAIN_C_CALL *emit_event)(void *ctx, uint32_t event, uint8_t phase,
                                    const brain_value *payload,
                                    size_t payload_count);
    void (BRAIN_C_CALL *move_capsule)(void *ctx, const float velocity[3],
                                      float dt);
} brain_host;

BRAIN_C_API uint32_t BRAIN_C_CALL brain_api_version(void);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_format_version(void);

/* Loads a .brainexec image. NULL with *error set (free it with
 * brain_free_string) on a refused file. error may be NULL. */
BRAIN_C_API brain_program *BRAIN_C_CALL brain_load(
    const uint8_t *bytes, size_t size, char **error);
BRAIN_C_API void BRAIN_C_CALL brain_program_free(brain_program *program);
BRAIN_C_API void BRAIN_C_CALL brain_free_string(char *text);

/* The rig the program was compiled against; an importer checks these at
 * import time against its .rigexec (hash from brain_hash_rig_table). */
BRAIN_C_API uint64_t BRAIN_C_CALL brain_program_rig_hash(
    const brain_program *program);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_rigexec_format(
    const brain_program *program);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_registry_abi(
    const brain_program *program);
BRAIN_C_API double BRAIN_C_CALL brain_program_tick_rate(
    const brain_program *program);

/* Hash of a rig's tables: host input names and kinds in index order,
 * then published op output names in index order. */
BRAIN_C_API uint64_t BRAIN_C_CALL brain_hash_rig_table(
    const char *const *input_names, const uint8_t *input_kinds,
    size_t input_count, const char *const *op_output_names,
    size_t op_output_count);
/* 1 when the program may run against that rig, else 0 with *error.
 * rig_hash 0 says that no rig is bound (brain_hash_rig_table never
 * returns 0 for a table): the program must then have been compiled
 * against no rig, and rigexec_format and registry_abi are not compared.
 * With any other rig_hash all three must equal the program's pin. */
BRAIN_C_API int BRAIN_C_CALL brain_program_check_rig(
    const brain_program *program, uint64_t rig_hash, uint32_t rigexec_format,
    uint32_t registry_abi, char **error);

/* Table lookups for importers, adapters and debuggers; run them at bind
 * time, never per tick. What each returns for a NULL program or an index
 * out of range, by return type: a count is 0, an index (a find, a tap's
 * rig output or slot, a sensor's origin input) is BRAIN_NONE, a type or
 * kind (uint8_t) is 0xff, a string is NULL, a float is 0, and
 * brain_program_channel_is_out is 0. A find also gives BRAIN_NONE for a
 * NULL label and for a label no entry has; of several entries with one
 * label it gives the first. Strings live as long as the brain_program
 * handle and must not be freed. */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_channel_count(
    const brain_program *program);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_find_channel(
    const brain_program *program, const char *label);
BRAIN_C_API const char *BRAIN_C_CALL brain_program_channel_label(
    const brain_program *program, uint32_t channel);
BRAIN_C_API uint8_t BRAIN_C_CALL brain_program_channel_type(
    const brain_program *program, uint32_t channel);
BRAIN_C_API int BRAIN_C_CALL brain_program_channel_is_out(
    const brain_program *program, uint32_t channel);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_source_count(
    const brain_program *program);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_find_source(
    const brain_program *program, const char *label);
BRAIN_C_API const char *BRAIN_C_CALL brain_program_source_label(
    const brain_program *program, uint32_t source);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_tap_count(
    const brain_program *program);
/* The rig op output index tap `tap` reads, for the tap bridge. */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_tap_rig_output(
    const brain_program *program, uint32_t tap);
/* The slot tap `tap` fills, and the tap's label. */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_tap_slot(
    const brain_program *program, uint32_t tap);
BRAIN_C_API const char *BRAIN_C_CALL brain_program_tap_label(
    const brain_program *program, uint32_t tap);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_output_count(
    const brain_program *program);
BRAIN_C_API const char *BRAIN_C_CALL brain_program_output_label(
    const brain_program *program, uint32_t output);
/* A brain_output_kind. emit_event's `event` argument is the index of an
 * output of kind BRAIN_OUTPUT_EVENT, so an event bridge walks the outputs
 * once and keeps those. */
BRAIN_C_API uint8_t BRAIN_C_CALL brain_program_output_kind(
    const brain_program *program, uint32_t output);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_sensor_count(
    const brain_program *program);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_slot_count(
    const brain_program *program);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_find_slot(
    const brain_program *program, const char *label);
/* The brain_value_type brain_get_slot gives for `slot`, and its label. */
BRAIN_C_API uint8_t BRAIN_C_CALL brain_program_slot_type(
    const brain_program *program, uint32_t slot);
BRAIN_C_API const char *BRAIN_C_CALL brain_program_slot_label(
    const brain_program *program, uint32_t slot);
/* State machines and their states, for a debugger. Machine and state
 * indices are program-wide: brain_get_active_state takes a machine index
 * and returns a state index of the same numbering. */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_machine_count(
    const brain_program *program);
BRAIN_C_API const char *BRAIN_C_CALL brain_program_machine_label(
    const brain_program *program, uint32_t machine);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_state_count(
    const brain_program *program);
BRAIN_C_API const char *BRAIN_C_CALL brain_program_state_label(
    const brain_program *program, uint32_t state);

/* Creates an instance. host is copied (its first struct_size bytes); a
 * NULL host drops every output. The instance keeps the program alive: the
 * brain_program handle may be freed before the instance, which stays
 * usable until brain_destroy (strings a brain_program_* lookup returned
 * die with the handle). NULL with *error on failure: no program, a host
 * whose struct_size is 0 or too small, a program the op registry cannot
 * bind, or not enough memory.
 *
 * brain_destroy ends the handle. If other instances are still linked to
 * it as their upstream mind (brain_set_upstream), the mind's state stays
 * alive, frozen at its last tick, until each of them is destroyed or
 * unlinked: destroying a mind before its bodies is safe, in any order. */
BRAIN_C_API brain_instance *BRAIN_C_CALL brain_create(
    const brain_program *program, const brain_host *host, uint64_t seed,
    char **error);
BRAIN_C_API void BRAIN_C_CALL brain_destroy(brain_instance *brain);

/* Writes an In channel from source 0 / from `source`. 1 on success.
 * brain_push_input, brain_push_input_from, brain_push_drag (held) and
 * brain_feed_tap return 0 and change nothing for a value with a NaN or
 * infinite float component, as for a bad index or a value of the wrong
 * type. A query_sensor answer with such a component or confidence is
 * dropped. */
BRAIN_C_API int BRAIN_C_CALL brain_push_input(
    brain_instance *brain, uint32_t channel, const brain_value *value);
BRAIN_C_API int BRAIN_C_CALL brain_push_input_from(
    brain_instance *brain, uint32_t channel, uint32_t source,
    const brain_value *value);
BRAIN_C_API int BRAIN_C_CALL brain_push_drag(
    brain_instance *brain, uint32_t rig_input, const brain_value *value,
    int held);
BRAIN_C_API int BRAIN_C_CALL brain_feed_tap(
    brain_instance *brain, uint32_t tap, const brain_value *value);
/* Turns `source` on or off (IntentSource brain:enabled; it starts as
 * authored). The next brain_tick samples with the new setting: a disabled
 * source takes no part in arbitration, its upstream link is not read,
 * pushes from it return 0, and what it pushed since the last tick is
 * dropped. Part of a snapshot. brain_set_source_enabled returns 1, or 0
 * for a NULL brain or a source out of range; brain_get_source_enabled
 * returns 1 for an enabled source and 0 otherwise. */
BRAIN_C_API int BRAIN_C_CALL brain_set_source_enabled(
    brain_instance *brain, uint32_t source, int enabled);
BRAIN_C_API int BRAIN_C_CALL brain_get_source_enabled(
    const brain_instance *brain, uint32_t source);
/* The rig inputs a drag is holding as of the last tick, ascending: the
 * controls behind the manip held slot. Returns how many there are and
 * writes at most cap of them to inputs (which may be NULL when cap is
 * 0). 0 for a NULL brain. */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_held_rig_inputs(
    const brain_instance *brain, uint32_t *inputs, uint32_t cap);
/* Feeds this brain's upstream source from mind's out channels; mind must
 * be ticked first each step. mind NULL unlinks. The brain keeps the
 * mind's state alive while linked (see brain_destroy). */
BRAIN_C_API int BRAIN_C_CALL brain_set_upstream(
    brain_instance *brain, uint32_t source, const brain_instance *mind,
    char **error);

/* One fixed step. It allocates nothing and its own code throws nothing.
 * If an exception does escape it (from a host callback, say), the step
 * is abandoned half done and the instance is marked failed: brain_tick
 * then does nothing, the push, feed and enable calls return 0 and
 * brain_snapshot returns 0, until a brain_restore succeeds, which clears
 * the mark. Reads still work and show the half-done state. */
BRAIN_C_API void BRAIN_C_CALL brain_tick(brain_instance *brain);
BRAIN_C_API uint64_t BRAIN_C_CALL brain_tick_count(const brain_instance *brain);
/* 1 while the instance is failed, else 0 (and 0 for a NULL brain). */
BRAIN_C_API int BRAIN_C_CALL brain_is_failed(const brain_instance *brain);
/* Why the instance failed: a string owned by the instance, valid until
 * the next call on it, and empty while it is not failed. NULL for a NULL
 * brain. */
BRAIN_C_API const char *BRAIN_C_CALL brain_last_error(
    const brain_instance *brain);

/* 1 with *value filled; 0, leaving *value alone, for a NULL argument or
 * an index out of range (and, for brain_get_out_channel, an In channel).
 * brain_get_out_channel gives a value of the channel's type: an event
 * channel gives BRAIN_EVENT even when its slot is a bool. */
BRAIN_C_API int BRAIN_C_CALL brain_get_slot(
    const brain_instance *brain, uint32_t slot, brain_value *value);
BRAIN_C_API int BRAIN_C_CALL brain_get_out_channel(
    const brain_instance *brain, uint32_t channel, brain_value *value);
/* The active state of `machine`. BRAIN_NONE for a NULL brain, a machine
 * out of range, and a machine that is not running (its parent state is
 * not active, or it is not reachable from the entry machine). */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_get_active_state(
    const brain_instance *brain, uint32_t machine);

/* Rollback: returns the size needed; writes only when cap is enough.
 * The size is not a constant of the program: it varies from tick to tick
 * with the state (pending pushes, drags, fired transitions), so size every
 * call: ask with out NULL, allocate, call again, and treat a return above
 * cap as "nothing was written". 0 for a NULL brain. brain_restore returns
 * 0 and changes nothing for bytes of another program (any difference in
 * content), seed or library build's snapshot layout, and for damaged
 * bytes or a state the program cannot be in. */
BRAIN_C_API size_t BRAIN_C_CALL brain_snapshot(
    const brain_instance *brain, uint8_t *out, size_t cap);
BRAIN_C_API int BRAIN_C_CALL brain_restore(
    brain_instance *brain, const uint8_t *in, size_t size);
/* The rig after a brain_restore. The restore itself calls no callback, so
 * the rig still holds what the abandoned ticks wrote. The rig inputs they
 * had set and the restored state has not are queued; the next brain_tick
 * calls reset_rig_input for each (in ascending input order with its own
 * writes, skipping an input it sets or resets itself), writes every
 * input the restored state holds, and commits. After that tick the rig's
 * inputs are what they would be had the abandoned ticks never run. A host
 * that evaluates the rig before that tick reads the queue here and
 * resets those inputs itself: returns how many are queued and writes at
 * most cap of them, ascending, to inputs (NULL allowed when cap is 0).
 * 0 for a NULL brain. */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_pending_rig_resets(
    const brain_instance *brain, uint32_t *inputs, uint32_t cap);

/* The seed the program was authored with (BrainRoot brain:seed), for a
 * host that wants brain_create to use it. 0 for a NULL program. */
BRAIN_C_API uint64_t BRAIN_C_CALL brain_program_seed(
    const brain_program *program);

/* The value type brain_feed_tap takes for tap `tap` (its slot's type),
 * for the tap bridge. 0xff when out of range. */
BRAIN_C_API uint8_t BRAIN_C_CALL brain_program_tap_type(
    const brain_program *program, uint32_t tap);

/* What a host needs at bind time to answer query_sensor for `sensor`.
 * kind is numbered as brain::SensorKind (0 sight, 1 hearing, 2 nav query,
 * 3 raycast, 4 proximity); range is in metres and fov in degrees;
 * origin_input is the rig host input of the sensor's origin or BRAIN_NONE;
 * result_type is the brain_value_type an answer must have; period_ticks
 * is how often the brain asks. Strings live as long as the program.
 * Out of range: NULL, 0xff, 0, BRAIN_NONE. */
BRAIN_C_API const char *BRAIN_C_CALL brain_program_sensor_label(
    const brain_program *program, uint32_t sensor);
BRAIN_C_API uint8_t BRAIN_C_CALL brain_program_sensor_kind(
    const brain_program *program, uint32_t sensor);
BRAIN_C_API float BRAIN_C_CALL brain_program_sensor_range(
    const brain_program *program, uint32_t sensor);
BRAIN_C_API float BRAIN_C_CALL brain_program_sensor_fov(
    const brain_program *program, uint32_t sensor);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_sensor_origin_input(
    const brain_program *program, uint32_t sensor);
BRAIN_C_API uint8_t BRAIN_C_CALL brain_program_sensor_result_type(
    const brain_program *program, uint32_t sensor);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_sensor_period_ticks(
    const brain_program *program, uint32_t sensor);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_sensor_filter_tag_count(
    const brain_program *program, uint32_t sensor);
BRAIN_C_API const char *BRAIN_C_CALL brain_program_sensor_filter_tag(
    const brain_program *program, uint32_t sensor, uint32_t tag);

#ifdef __cplusplus
}
#endif

#endif
