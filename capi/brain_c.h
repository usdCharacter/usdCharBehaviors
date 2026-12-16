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

/* The API version. It is raised once per release whose header added
 * anything (functions, enumerators, brain_host callbacks): the header only
 * grows, nothing is removed or changes meaning, so a host compiled against
 * version N runs on a library of version N or later. A binding that wants
 * a function newer than the version it requires probes it by name with
 * brain_api_has instead of looking for the symbol. Version 2 added
 * everything marked "Version 2" below; docs/c-api.md has the policy. */
#define BRAIN_C_API_VERSION 2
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

/* Numbered as brain::ManipCommit; the `commit` argument of drag_released
 * and what brain_program_manip_commit returns: what the host should keep
 * of a released drag. The three commits are authoring actions of a DCC
 * (its Write: Animation and Write: Default, and keying the pose into the
 * layer brain_program_manip_layer_input names); the brain itself only
 * reports the release. */
typedef enum brain_manip_commit {
    BRAIN_COMMIT_NONE = 0,
    BRAIN_COMMIT_ANIMATION = 1,
    BRAIN_COMMIT_DEFAULT = 2,
    BRAIN_COMMIT_LAYER = 3
} brain_manip_commit;

/* Numbered as brain::JointMode; what brain_joint_loop_step writes per
 * joint. POSITION: go to the position at the velocity, with the effort
 * as feed-forward. HOLD: stay at the position (before the first target,
 * and after a trip whose safety says holdPose). DAMP and ZERO_TORQUE:
 * after a trip whose safety says damp or zeroTorque. A loop tripped
 * before any step measured a finite position for every joint knows no
 * position: it writes NaN there, "no position", never a made-up one. */
typedef enum brain_joint_mode {
    BRAIN_JOINT_POSITION = 0,
    BRAIN_JOINT_HOLD = 1,
    BRAIN_JOINT_DAMP = 2,
    BRAIN_JOINT_ZERO_TORQUE = 3
} brain_joint_mode;

/* Numbered as brain::TripReason; why a joint loop tripped. */
typedef enum brain_trip_reason {
    BRAIN_TRIP_NONE = 0,
    BRAIN_TRIP_ESTOP = 1,
    BRAIN_TRIP_WATCHDOG = 2,
    BRAIN_TRIP_TORQUE = 3,
    BRAIN_TRIP_BAD_INPUT = 4,
    BRAIN_TRIP_DYNAMICS = 5
} brain_trip_reason;

/* Numbered as brain::JointSource; where a bridge joint's target angle is
 * read after the rig evaluated: a hinge angle from the rig's joint pose
 * matrices, a published rig op output, or the float the brain last wrote
 * to a rig host input (brain_get_last_rig_write). */
typedef enum brain_joint_source {
    BRAIN_JOINT_FROM_POSE_MATRIX = 0,
    BRAIN_JOINT_FROM_OP_OUTPUT = 1,
    BRAIN_JOINT_FROM_RIG_INPUT = 2
} brain_joint_source;

/* Version 2. Numbered as brain::ChannelSemantic, brain::SourceKind,
 * brain::TapReduce, brain::LocomotionMode and brain::UpAxis: what
 * brain_program_channel_semantic, brain_program_source_kind,
 * brain_program_tap_reduce, brain_program_output_locomotion_mode and
 * brain_program_up_axis return. */
typedef enum brain_channel_semantic {
    BRAIN_SEMANTIC_CUSTOM = 0,
    BRAIN_SEMANTIC_MOVE = 1,
    BRAIN_SEMANTIC_LOOK = 2,
    BRAIN_SEMANTIC_ACTION = 3
} brain_channel_semantic;

typedef enum brain_source_kind {
    BRAIN_SOURCE_PLAYER = 0,
    BRAIN_SOURCE_AI = 1,
    BRAIN_SOURCE_TIMELINE = 2,
    BRAIN_SOURCE_NETWORK = 3,
    BRAIN_SOURCE_SCRIPT = 4
} brain_source_kind;

typedef enum brain_tap_reduce {
    BRAIN_REDUCE_LATEST = 0,
    BRAIN_REDUCE_ANY = 1,
    BRAIN_REDUCE_ALL = 2,
    BRAIN_REDUCE_MIN = 3,
    BRAIN_REDUCE_MAX = 4
} brain_tap_reduce;

typedef enum brain_locomotion_mode {
    BRAIN_LOCOMOTION_ROOT_MOTION = 0,
    BRAIN_LOCOMOTION_CAPSULE = 1,
    BRAIN_LOCOMOTION_PROCEDURAL = 2,
    BRAIN_LOCOMOTION_LEARNED = 3
} brain_locomotion_mode;

/* The stage's UsdGeom upAxis. */
typedef enum brain_up_axis {
    BRAIN_UP_AXIS_Y = 0,
    BRAIN_UP_AXIS_Z = 1
} brain_up_axis;

/* Version 2. Numbered as brain::InputEvent::Kind: one recorded input. */
typedef enum brain_input_event_kind {
    BRAIN_EVENT_INPUT = 0,
    BRAIN_EVENT_DRAG = 1,
    BRAIN_EVENT_TAP = 2,
    BRAIN_EVENT_SENSOR_ANSWER = 3,
    BRAIN_EVENT_SOURCE_ENABLED = 4,
    BRAIN_EVENT_HELD = 5
} brain_input_event_kind;

/* Version 2. One input a tick consumed, as brain_read_recording gives it
 * and brain_replay_next_tick takes it. kind is a brain_input_event_kind;
 * tick is the tick that consumed it (for a sensor answer, the tick whose
 * query took it: it lands in the slot one tick later); index is the
 * channel, rig input, tap, sensor or source; source is the source of an
 * input, held (0 or 1) of a drag or a brain_set_held and enabled (0 or
 * 1) of a source switch; confidence is a tap's or a sensor answer's. 48 bytes, natural
 * alignment 8: kind at 0, three bytes of padding, index at 4, tick at 8,
 * source at 16, confidence at 20, value at 24. */
typedef struct brain_input_event {
    uint8_t kind;
    uint32_t index;
    uint64_t tick;
    uint32_t source;
    float confidence;
    brain_value value;
} brain_input_event;

#if defined(__cplusplus)
static_assert(sizeof(brain_input_event) == 48, "brain_input_event is 48 bytes");
static_assert(offsetof(brain_input_event, index) == 4 &&
                  offsetof(brain_input_event, tick) == 8 &&
                  offsetof(brain_input_event, source) == 16 &&
                  offsetof(brain_input_event, confidence) == 20 &&
                  offsetof(brain_input_event, value) == 24,
              "brain_input_event layout");
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(brain_input_event) == 48, "brain_input_event is 48 bytes");
_Static_assert(offsetof(brain_input_event, value) == 24,
               "brain_input_event layout");
#endif

typedef struct brain_program brain_program;
typedef struct brain_instance brain_instance;
typedef struct brain_joint_loop brain_joint_loop;

/* Callbacks the engine implements. Any may be NULL; the brain then drops
 * that output. They are called only inside brain_tick, on its thread.
 * host_kind is numbered as rigExec::RigExecHostValueKind, and value
 * points at one element of that kind.
 *
 * struct_size is the first member and the caller sets it to
 * sizeof(brain_host): it is how the library knows which callbacks the
 * caller's header had. Later versions only append members; a callback
 * past struct_size is taken as NULL. brain_create refuses a struct_size
 * of 0 or one smaller than the first version's struct, which ended with
 * move_capsule: a host built against that header keeps working, and is
 * never called for what came later. */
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
    /* Appended after the first version. A drag on rig_input was released
     * on this tick: value is the last value it held and commit a
     * brain_manip_commit, the program's. Called once per released input,
     * in ascending input order, after commit_rig_inputs and before
     * emit_event. */
    void (BRAIN_C_CALL *drag_released)(void *ctx, uint32_t rig_input,
                                       const brain_value *value,
                                       uint8_t commit);
    /* Version 2. move_capsule with the index of the capsule Locomotion
     * output that moves: when this member is within struct_size and not
     * NULL, the brain calls it in place of move_capsule, once per active
     * capsule output in output order. A host with one capsule output
     * needs only move_capsule. */
    void (BRAIN_C_CALL *move_capsule_output)(void *ctx, uint32_t output,
                                             const float velocity[3],
                                             float dt);
} brain_host;

BRAIN_C_API uint32_t BRAIN_C_CALL brain_api_version(void);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_format_version(void);
/* Version 2. 1 when this library implements `name`: a function of this
 * header (or, in the brain_rig_c library, of brain_rig_c.h), or a
 * brain_host callback spelled "brain_host.<member>" (for example
 * "brain_host.move_capsule_output"). 0 for anything else and for NULL. A
 * binding built against a newer header than the library it loads asks
 * here before calling a function newer than the library's
 * brain_api_version. */
BRAIN_C_API int BRAIN_C_CALL brain_api_has(const char *name);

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
/* Version 2. Marks a rig input held (held 1) or no longer held (0)
 * from outside the brain, for a host that applies a manipulation itself
 * and only wants the brain to know. Sampled at the next tick like
 * brain_push_drag; a later call before the tick replaces an earlier one.
 * While held the input counts toward the manip held slot and
 * brain_held_rig_inputs as a held drag does, but the brain's own write
 * to it still goes out, pause-while-held does not pause it and no
 * drag_released is called. Independent of brain_push_drag on the same
 * input; part of a snapshot and of a recording (BRAIN_EVENT_HELD).
 * 1 on success; 0 for a NULL or failed brain and for rig_input
 * 0xFFFFFFFF. */
BRAIN_C_API int BRAIN_C_CALL brain_set_held(brain_instance *brain,
                                            uint32_t rig_input, int held);
/* The rig inputs a drag or brain_set_held is holding as of the last
 * tick, ascending: the controls behind the manip held slot. Returns how many there are and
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

/* Direct manipulation as authored (BrainRoot brain:manip:*): the
 * brain_manip_commit a release reports (0xff for a NULL program), the rig
 * host input of the layer's influence for BRAIN_COMMIT_LAYER (BRAIN_NONE
 * otherwise), and 1 when the outputs that write a rig input stand still
 * while a drag holds it. */
BRAIN_C_API uint8_t BRAIN_C_CALL brain_program_manip_commit(
    const brain_program *program);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_manip_layer_input(
    const brain_program *program);
BRAIN_C_API int BRAIN_C_CALL brain_program_manip_pause_while_held(
    const brain_program *program);

/* BrainRoot brain:innerRate, Hz of the robot joint loop; 0 for none and
 * for a NULL program. */
BRAIN_C_API double BRAIN_C_CALL brain_program_inner_rate(
    const brain_program *program);

/* The length in seconds of the clip layer drive `output` plays; 0 for an
 * output without a clip, out of range, or a NULL program. */
BRAIN_C_API double BRAIN_C_CALL brain_program_output_clip_length(
    const brain_program *program, uint32_t output);
/* The time of that clip as of the last tick, in seconds, as the brain
 * keeps it (the host input it is written to may be a float). 1 with
 * *seconds filled (seconds may be NULL); 0 while the clip is not
 * playing, for an output without a clip, and for a NULL brain. */
BRAIN_C_API int BRAIN_C_CALL brain_get_clip_time(
    const brain_instance *brain, uint32_t output, double *seconds);
/* The value the brain last wrote to rig host input rig_input, before its
 * conversion to the input's kind (a float, bool, int, float3 or quatf).
 * 1 with *value filled; 0, leaving *value alone, when the input was never
 * written, its last action was a reset, or an argument is NULL.
 *
 * It only reads, so a brain_host callback may call it on its own
 * instance. Inside the set_rig_input or reset_rig_input call for input
 * k it gives this tick's value for the inputs written before k and the
 * previous tick's for k and after; from commit_rig_inputs on (and so in
 * drag_released, emit_event and query_sensor) it gives this tick's for
 * every input: a query_sensor reading its sensor's origin input sees the
 * origin of the tick that asks. */
BRAIN_C_API int BRAIN_C_CALL brain_get_last_rig_write(
    const brain_instance *brain, uint32_t rig_input, brain_value *value);

/* The robot path. A program's hardware bridges, for a host that is not
 * ros2_control: how many there are, and for bridge `bridge` its label,
 * the rate in Hz its inner loop is meant to step at, its joint count,
 * and per joint the hardware interface id, the brain_joint_source of its
 * target and that source's index (a rig joint, a published op output or
 * a rig host input). Out of range or a NULL program: 0, NULL, 0, 0, NULL,
 * 0xff, BRAIN_NONE. Strings live as long as the program handle. */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_bridge_count(
    const brain_program *program);
BRAIN_C_API const char *BRAIN_C_CALL brain_program_bridge_label(
    const brain_program *program, uint32_t bridge);
BRAIN_C_API double BRAIN_C_CALL brain_program_bridge_rate(
    const brain_program *program, uint32_t bridge);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_bridge_joint_count(
    const brain_program *program, uint32_t bridge);
BRAIN_C_API const char *BRAIN_C_CALL brain_program_bridge_hardware_joint(
    const brain_program *program, uint32_t bridge, uint32_t joint);
BRAIN_C_API uint8_t BRAIN_C_CALL brain_program_bridge_joint_source(
    const brain_program *program, uint32_t bridge, uint32_t joint);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_bridge_joint_index(
    const brain_program *program, uint32_t bridge, uint32_t joint);

/* A joint loop: one hardware bridge with the Safety it names, between the
 * brain's targets and the hardware's commands. The brain's thread
 * publishes one target angle per joint after each tick; the hardware's
 * thread steps near the bridge's rate. Each step interpolates to the
 * newest target over one brain tick and holds Safety: joint limits, the
 * velocity cap, the torque cap, a watchdog that trips when targets stop
 * coming, and an e-stop. A trip latches until brain_joint_loop_reset.
 * Time is the dt the caller passes; the loop reads no clock.
 *
 * Threads: brain_joint_loop_publish from one thread; brain_joint_loop_step
 * and brain_joint_loop_reset from one thread, which may be another;
 * brain_joint_loop_set_estop and brain_joint_loop_trip from any. After
 * brain_joint_loop_create nothing allocates, locks or blocks.
 *
 * brain_joint_loop_create: NULL with *error (brain_free_string) for a
 * NULL program or a bridge out of range. The loop keeps nothing of the
 * program. It starts tripped on BRAIN_TRIP_ESTOP when the bridge's Safety
 * has its estop set. brain_joint_loop_destroy takes NULL. */
BRAIN_C_API brain_joint_loop *BRAIN_C_CALL brain_joint_loop_create(
    const brain_program *program, uint32_t bridge, char **error);
BRAIN_C_API void BRAIN_C_CALL brain_joint_loop_destroy(brain_joint_loop *loop);
/* 0 for a NULL loop. */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_joint_loop_joint_count(
    const brain_joint_loop *loop);
/* The targets of brain tick `tick`, radians, in hardware order; the
 * newest publication replaces one the loop has not taken yet. 1 when
 * published; 0, publishing nothing, for a NULL argument, a count other
 * than the joint count, or a target that is not finite. */
BRAIN_C_API int BRAIN_C_CALL brain_joint_loop_publish(
    brain_joint_loop *loop, uint64_t tick, const double *targets,
    uint32_t count);
/* One inner step of dt seconds. positions, velocities and efforts are
 * what the hardware measured, one per joint (radians, rad/s, N.m); each
 * may be NULL, except that the first step needs positions. The four
 * command arrays are required; modes are brain_joint_mode. Returns the
 * brain_trip_reason after the step, BRAIN_TRIP_NONE while running. A NULL
 * loop returns BRAIN_TRIP_BAD_INPUT and writes nothing, as does a step
 * with a missing command array or a count other than the joint count
 * (which also trips the loop). */
BRAIN_C_API uint8_t BRAIN_C_CALL brain_joint_loop_step(
    brain_joint_loop *loop, double dt, const double *positions,
    const double *velocities, const double *efforts,
    double *command_positions, double *command_velocities,
    double *command_efforts, uint8_t *command_modes, uint32_t count);
/* Requests (non-zero) or withdraws (0) the e-stop. A request trips the
 * loop at its next step, even one withdrawn before that step runs;
 * withdrawing it does not end the trip, and brain_joint_loop_reset
 * refuses until a step has seen the last request. */
BRAIN_C_API void BRAIN_C_CALL brain_joint_loop_set_estop(
    brain_joint_loop *loop, int requested);
/* Ends a trip: 1 on success. 0, changing nothing, unless the loop is
 * tripped, no e-stop is requested, a target was published after the
 * trip, positions holds a finite measured position per joint, and (when
 * the torque cap is checked and efforts is not NULL) no effort is over
 * the cap. The loop resumes from the measured positions. */
BRAIN_C_API int BRAIN_C_CALL brain_joint_loop_reset(
    brain_joint_loop *loop, const double *positions, const double *efforts,
    uint32_t count);
/* The loop's brain_trip_reason; BRAIN_TRIP_NONE for a NULL loop. */
BRAIN_C_API uint8_t BRAIN_C_CALL brain_joint_loop_trip(
    const brain_joint_loop *loop);

/* ---- Version 2 ------------------------------------------------------
 * Lookups follow the rules above: for a NULL program or an index out of
 * range a count is 0, an index BRAIN_NONE, a uint8_t 0xff, a string
 * NULL, a float or double 0 and an int 0. */

/* The stage conventions the compiler recorded: a brain_up_axis and the
 * stage's metersPerUnit. The brain converts nothing, so rig values, rig
 * input vectors and sensor origins are in these units and this up axis
 * (capsule velocities and sensor ranges are metres, as authored). A
 * program whose stage authored neither, and a format 1 file, hold USD's
 * fallbacks: Y and 0.01. */
BRAIN_C_API uint8_t BRAIN_C_CALL brain_program_up_axis(
    const brain_program *program);
BRAIN_C_API double BRAIN_C_CALL brain_program_meters_per_unit(
    const brain_program *program);

/* Channels: the brain_channel_semantic, and the authored range (1 with
 * *min and *max filled, either may be NULL; 0 for a channel without one).
 * A pushed value is clamped to the range. */
BRAIN_C_API uint8_t BRAIN_C_CALL brain_program_channel_semantic(
    const brain_program *program, uint32_t channel);
BRAIN_C_API int BRAIN_C_CALL brain_program_channel_range(
    const brain_program *program, uint32_t channel, float *min, float *max);

/* Sources as authored: the brain_source_kind, the priority, 1 when an
 * instance starts with the source enabled (brain_get_source_enabled is
 * the instance's current setting), and 1 for an upstream source (one
 * brain_set_upstream can link). */
BRAIN_C_API uint8_t BRAIN_C_CALL brain_program_source_kind(
    const brain_program *program, uint32_t source);
BRAIN_C_API int32_t BRAIN_C_CALL brain_program_source_priority(
    const brain_program *program, uint32_t source);
BRAIN_C_API int BRAIN_C_CALL brain_program_source_enabled(
    const brain_program *program, uint32_t source);
BRAIN_C_API int BRAIN_C_CALL brain_program_source_is_upstream(
    const brain_program *program, uint32_t source);

/* Taps: the brain_tap_reduce several feeds of one tick are reduced by,
 * and the confidence the tap's slot takes. */
BRAIN_C_API uint8_t BRAIN_C_CALL brain_program_tap_reduce(
    const brain_program *program, uint32_t tap);
BRAIN_C_API float BRAIN_C_CALL brain_program_tap_confidence(
    const brain_program *program, uint32_t tap);

/* Outputs. The first output labelled `label`. The rig host input a
 * RigBinding or a LayerDrive without a clip writes (BRAIN_NONE
 * otherwise), so a host can map a rig input back to the output behind
 * it; rig input names are the rig's, not the program's (brain_rig_c's
 * brain_rig_host_input_name). An Event output's window in ticks (0: it
 * fires) and its payload: how many values emit_event passes, and the slot
 * each comes from (its label and type are brain_program_slot_label and
 * brain_program_slot_type). A Locomotion output's brain_locomotion_mode. */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_find_output(
    const brain_program *program, const char *label);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_output_rig_input(
    const brain_program *program, uint32_t output);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_output_event_window(
    const brain_program *program, uint32_t output);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_output_payload_count(
    const brain_program *program, uint32_t output);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_output_payload_slot(
    const brain_program *program, uint32_t output, uint32_t k);
BRAIN_C_API uint8_t BRAIN_C_CALL brain_program_output_locomotion_mode(
    const brain_program *program, uint32_t output);

/* Machine structure. The entry machine (BRAIN_NONE when the program has
 * none); a machine's parent state (BRAIN_NONE for the entry machine and
 * for a machine nothing nests) and initial state; the machine a state
 * belongs to and the machine nested in it (BRAIN_NONE for none). State
 * labels repeat across machines: brain_program_find_state looks a label
 * up within one machine (BRAIN_NONE for `machine` searches every state),
 * and "machine label / state label" names a state unambiguously as long
 * as machine labels are unique. */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_entry_machine(
    const brain_program *program);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_find_machine(
    const brain_program *program, const char *label);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_machine_parent_state(
    const brain_program *program, uint32_t machine);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_machine_initial_state(
    const brain_program *program, uint32_t machine);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_state_machine(
    const brain_program *program, uint32_t state);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_state_child_machine(
    const brain_program *program, uint32_t state);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_find_state(
    const brain_program *program, uint32_t machine, const char *label);
/* Transitions, numbered program-wide as brain_get_fired_transitions
 * reports them: count, label and the state each enters. */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_transition_count(
    const brain_program *program);
BRAIN_C_API const char *BRAIN_C_CALL brain_program_transition_label(
    const brain_program *program, uint32_t transition);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_program_transition_target(
    const brain_program *program, uint32_t transition);

/* The transitions the last tick took, in the order taken: returns how
 * many and writes at most cap of them (transitions may be NULL when cap
 * is 0). 1 while a transition of `machine` is still cross-fading. 0 for
 * a NULL brain. */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_get_fired_transitions(
    const brain_instance *brain, uint32_t *transitions, uint32_t cap);
BRAIN_C_API int BRAIN_C_CALL brain_is_blending(
    const brain_instance *brain, uint32_t machine);

/* A slot's metadata as of the last tick: the tick it was last written
 * (0 before any write; its age is brain_tick_count minus that), the
 * smallest confidence among that tick's writers, and the source that
 * wrote it (a source index for a channel's slot; BRAIN_NONE when several
 * sources or other writers merged). 1 with the outputs filled (each may
 * be NULL); 0 for a NULL brain or a slot out of range. */
BRAIN_C_API int BRAIN_C_CALL brain_get_slot_meta(
    const brain_instance *brain, uint32_t slot, uint64_t *tick,
    float *confidence, uint32_t *source);

/* The step in seconds exactly as the brain uses it: the float nearest
 * 1 / brain_program_tick_rate, the dt move_capsule receives. 0 for a NULL
 * brain. */
BRAIN_C_API float BRAIN_C_CALL brain_get_dt(const brain_instance *brain);

/* An upper bound of brain_snapshot's size over every state this instance
 * can be in while at most drag_only_inputs rig inputs that no output of
 * the program writes are dragged, blending back from a drag or held by
 * brain_set_held: allocate
 * a rollback buffer of this size once. A host that lets the user drag any
 * rig input passes the rig's host input count. 0 for a NULL brain;
 * saturates at SIZE_MAX. */
BRAIN_C_API size_t BRAIN_C_CALL brain_snapshot_max_size(
    const brain_instance *brain, uint32_t drag_only_inputs);

/* Recording and replay. While recording is on, every input a tick
 * consumes is appended to the instance's recording: channel pushes,
 * drags, holds, tap feeds, source switches, and the sensor answers query_sensor
 * gave. brain_replay_next_tick, called before a brain_tick, pushes the
 * events of `events` whose tick is brain_tick_count + 1, sensor answers
 * included: the tick then takes the recorded answer in place of calling
 * query_sensor for that sensor. So a rollback host records, and after a
 * brain_restore replays the recording tick by tick to resimulate without
 * asking the world again. A recording holds answers, not "asked and got
 * none": a sensor that gave no answer is asked again on replay. Restore
 * leaves the recording alone; clear it, or skip events by tick.
 *
 * brain_set_recording returns 1 (0 for a NULL brain, and for an instance
 * a brain_trace is attached to: its recording is the trace's then, and
 * brain_clear_recording leaves it alone too);
 * brain_is_recording 1 while on. brain_recording_count is the number of
 * events; brain_read_recording copies at most cap of them from index
 * `first` and returns how many it copied. brain_replay_next_tick returns
 * 1, or 0 for a NULL brain, a failed instance, or events NULL with a
 * count above 0. The recording grows while it is on, so it allocates;
 * clear it as often as the host can. */
BRAIN_C_API int BRAIN_C_CALL brain_set_recording(brain_instance *brain,
                                                 int on);
BRAIN_C_API int BRAIN_C_CALL brain_is_recording(const brain_instance *brain);
BRAIN_C_API size_t BRAIN_C_CALL brain_recording_count(
    const brain_instance *brain);
BRAIN_C_API size_t BRAIN_C_CALL brain_read_recording(
    const brain_instance *brain, size_t first, brain_input_event *events,
    size_t cap);
BRAIN_C_API void BRAIN_C_CALL brain_clear_recording(brain_instance *brain);
BRAIN_C_API int BRAIN_C_CALL brain_replay_next_tick(
    brain_instance *brain, const brain_input_event *events, size_t count);

#ifdef __cplusplus
}
#endif

#endif
