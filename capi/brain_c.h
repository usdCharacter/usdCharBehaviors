#ifndef BRAIN_C_H
#define BRAIN_C_H

/* brain_c: the stable C API over brainRuntime, called by the Unreal,
 * Unity, Godot and ros2_control plugins. No C++ type and no USD type
 * crosses it. Values cross as brain_value. Thread rule: one
 * brain_instance is used from one thread at a time. */

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#  if defined(BRAIN_C_BUILD)
#    define BRAIN_C_API __declspec(dllexport)
#  elif defined(BRAIN_C_STATIC)
#    define BRAIN_C_API
#  else
#    define BRAIN_C_API __declspec(dllimport)
#  endif
#else
#  define BRAIN_C_API __attribute__((visibility("default")))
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

typedef struct brain_value {
    uint8_t type; /* brain_value_type */
    int32_t i;    /* bool, int, event */
    float f[4];   /* float, float2, float3, quatf (x, y, z, w) */
} brain_value;

/* Numbered as brain::OutputKind; what brain_program_output_kind returns. */
typedef enum brain_output_kind {
    BRAIN_OUTPUT_RIG_BINDING = 0,
    BRAIN_OUTPUT_LAYER_DRIVE = 1,
    BRAIN_OUTPUT_EVENT = 2,
    BRAIN_OUTPUT_LOCOMOTION = 3
} brain_output_kind;

typedef struct brain_program brain_program;
typedef struct brain_instance brain_instance;

/* Callbacks the engine implements. Any may be NULL; the brain then drops
 * that output. They are called only inside brain_tick, on its thread.
 * host_kind is numbered as rigExec::RigExecHostValueKind, and value
 * points at one element of that kind. */
typedef struct brain_host {
    void *ctx;
    int (*set_rig_input)(void *ctx, uint32_t input, uint8_t host_kind,
                         const void *value);
    int (*reset_rig_input)(void *ctx, uint32_t input);
    void (*commit_rig_inputs)(void *ctx);
    int (*query_sensor)(void *ctx, uint32_t sensor, brain_value *result,
                        float *confidence);
    void (*emit_event)(void *ctx, uint32_t event, const brain_value *payload,
                       size_t payload_count);
    void (*move_capsule)(void *ctx, const float velocity[3], float dt);
} brain_host;

BRAIN_C_API uint32_t brain_api_version(void);
BRAIN_C_API uint32_t brain_format_version(void);

/* Loads a .brainexec image. NULL with *error set (free it with
 * brain_free_string) on a refused file. error may be NULL. */
BRAIN_C_API brain_program *brain_load(const uint8_t *bytes, size_t size,
                                      char **error);
BRAIN_C_API void brain_program_free(brain_program *program);
BRAIN_C_API void brain_free_string(char *text);

/* The rig the program was compiled against; an importer checks these at
 * import time against its .rigexec (hash from brain_hash_rig_table). */
BRAIN_C_API uint64_t brain_program_rig_hash(const brain_program *program);
BRAIN_C_API uint32_t brain_program_rigexec_format(const brain_program *program);
BRAIN_C_API uint32_t brain_program_registry_abi(const brain_program *program);
BRAIN_C_API double brain_program_tick_rate(const brain_program *program);

/* Hash of a rig's tables: host input names and kinds in index order,
 * then published op output names in index order. */
BRAIN_C_API uint64_t brain_hash_rig_table(const char *const *input_names,
                                          const uint8_t *input_kinds,
                                          size_t input_count,
                                          const char *const *op_output_names,
                                          size_t op_output_count);
/* 1 when the program may run against that rig, else 0 with *error.
 * rig_hash 0 says that no rig is bound (brain_hash_rig_table never
 * returns 0 for a table): the program must then have been compiled
 * against no rig, and rigexec_format and registry_abi are not compared.
 * With any other rig_hash all three must equal the program's pin. */
BRAIN_C_API int brain_program_check_rig(const brain_program *program,
                                        uint64_t rig_hash,
                                        uint32_t rigexec_format,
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
BRAIN_C_API uint32_t brain_program_channel_count(const brain_program *program);
BRAIN_C_API uint32_t brain_program_find_channel(const brain_program *program,
                                                const char *label);
BRAIN_C_API const char *brain_program_channel_label(const brain_program *program,
                                                    uint32_t channel);
BRAIN_C_API uint8_t brain_program_channel_type(const brain_program *program,
                                               uint32_t channel);
BRAIN_C_API int brain_program_channel_is_out(const brain_program *program,
                                             uint32_t channel);
BRAIN_C_API uint32_t brain_program_source_count(const brain_program *program);
BRAIN_C_API uint32_t brain_program_find_source(const brain_program *program,
                                               const char *label);
BRAIN_C_API const char *brain_program_source_label(const brain_program *program,
                                                   uint32_t source);
BRAIN_C_API uint32_t brain_program_tap_count(const brain_program *program);
/* The rig op output index tap `tap` reads, for the tap bridge. */
BRAIN_C_API uint32_t brain_program_tap_rig_output(const brain_program *program,
                                                  uint32_t tap);
/* The slot tap `tap` fills, and the tap's label. */
BRAIN_C_API uint32_t brain_program_tap_slot(const brain_program *program,
                                            uint32_t tap);
BRAIN_C_API const char *brain_program_tap_label(const brain_program *program,
                                                uint32_t tap);
BRAIN_C_API uint32_t brain_program_output_count(const brain_program *program);
BRAIN_C_API const char *brain_program_output_label(const brain_program *program,
                                                   uint32_t output);
/* A brain_output_kind. emit_event's `event` argument is the index of an
 * output of kind BRAIN_OUTPUT_EVENT, so an event bridge walks the outputs
 * once and keeps those. */
BRAIN_C_API uint8_t brain_program_output_kind(const brain_program *program,
                                              uint32_t output);
BRAIN_C_API uint32_t brain_program_sensor_count(const brain_program *program);
BRAIN_C_API uint32_t brain_program_slot_count(const brain_program *program);
BRAIN_C_API uint32_t brain_program_find_slot(const brain_program *program,
                                             const char *label);
/* The brain_value_type brain_get_slot gives for `slot`, and its label. */
BRAIN_C_API uint8_t brain_program_slot_type(const brain_program *program,
                                            uint32_t slot);
BRAIN_C_API const char *brain_program_slot_label(const brain_program *program,
                                                 uint32_t slot);
/* State machines and their states, for a debugger. Machine and state
 * indices are program-wide: brain_get_active_state takes a machine index
 * and returns a state index of the same numbering. */
BRAIN_C_API uint32_t brain_program_machine_count(const brain_program *program);
BRAIN_C_API const char *brain_program_machine_label(const brain_program *program,
                                                    uint32_t machine);
BRAIN_C_API uint32_t brain_program_state_count(const brain_program *program);
BRAIN_C_API const char *brain_program_state_label(const brain_program *program,
                                                  uint32_t state);

/* Creates an instance. host is copied; NULL host drops every output.
 * The instance keeps the program alive: the brain_program handle may be
 * freed before the instance, which stays usable until brain_destroy
 * (strings a brain_program_* lookup returned die with the handle).
 * NULL with *error on failure. */
BRAIN_C_API brain_instance *brain_create(const brain_program *program,
                                         const brain_host *host, uint64_t seed,
                                         char **error);
BRAIN_C_API void brain_destroy(brain_instance *brain);

/* Writes an In channel from source 0 / from `source`. 1 on success.
 * brain_push_input, brain_push_input_from, brain_push_drag (held) and
 * brain_feed_tap return 0 and change nothing for a value with a NaN or
 * infinite float component, as for a bad index or a value of the wrong
 * type. A query_sensor answer with such a component or confidence is
 * dropped. */
BRAIN_C_API int brain_push_input(brain_instance *brain, uint32_t channel,
                                 const brain_value *value);
BRAIN_C_API int brain_push_input_from(brain_instance *brain, uint32_t channel,
                                      uint32_t source, const brain_value *value);
BRAIN_C_API int brain_push_drag(brain_instance *brain, uint32_t rig_input,
                                const brain_value *value, int held);
BRAIN_C_API int brain_feed_tap(brain_instance *brain, uint32_t tap,
                               const brain_value *value);
/* Feeds this brain's upstream source from mind's out channels; mind must
 * be ticked first each step. mind NULL unlinks. */
BRAIN_C_API int brain_set_upstream(brain_instance *brain, uint32_t source,
                                   const brain_instance *mind, char **error);

BRAIN_C_API void brain_tick(brain_instance *brain); /* one fixed step */
BRAIN_C_API uint64_t brain_tick_count(const brain_instance *brain);

/* 1 with *value filled; 0, leaving *value alone, for a NULL argument or
 * an index out of range (and, for brain_get_out_channel, an In channel).
 * brain_get_out_channel gives a value of the channel's type: an event
 * channel gives BRAIN_EVENT even when its slot is a bool. */
BRAIN_C_API int brain_get_slot(const brain_instance *brain, uint32_t slot,
                               brain_value *value);
BRAIN_C_API int brain_get_out_channel(const brain_instance *brain,
                                      uint32_t channel, brain_value *value);
/* The active state of `machine`. BRAIN_NONE for a NULL brain, a machine
 * out of range, and a machine that is not running (its parent state is
 * not active, or it is not reachable from the entry machine). */
BRAIN_C_API uint32_t brain_get_active_state(const brain_instance *brain,
                                            uint32_t machine);

/* Rollback: returns the size needed; writes only when cap is enough.
 * The size is not a constant of the program: it varies from tick to tick
 * with the state (pending pushes, drags, fired transitions), so size every
 * call: ask with out NULL, allocate, call again, and treat a return above
 * cap as "nothing was written". 0 for a NULL brain. brain_restore returns
 * 0 and changes nothing for bytes of another program (any difference in
 * content), seed or library build's snapshot layout, and for damaged
 * bytes. */
BRAIN_C_API size_t brain_snapshot(const brain_instance *brain, uint8_t *out,
                                  size_t cap);
BRAIN_C_API int brain_restore(brain_instance *brain, const uint8_t *in,
                              size_t size);

/* The seed the program was authored with (BrainRoot brain:seed), for a
 * host that wants brain_create to use it. 0 for a NULL program. */
BRAIN_C_API uint64_t brain_program_seed(const brain_program *program);

/* The value type brain_feed_tap takes for tap `tap` (its slot's type),
 * for the tap bridge. 0xff when out of range. */
BRAIN_C_API uint8_t brain_program_tap_type(const brain_program *program,
                                           uint32_t tap);

/* What a host needs at bind time to answer query_sensor for `sensor`.
 * kind is numbered as brain::SensorKind (0 sight, 1 hearing, 2 nav query,
 * 3 raycast, 4 proximity); range is in metres and fov in degrees;
 * origin_input is the rig host input of the sensor's origin or BRAIN_NONE;
 * result_type is the brain_value_type an answer must have; period_ticks
 * is how often the brain asks. Strings live as long as the program.
 * Out of range: NULL, 0xff, 0, BRAIN_NONE. */
BRAIN_C_API const char *brain_program_sensor_label(const brain_program *program,
                                                   uint32_t sensor);
BRAIN_C_API uint8_t brain_program_sensor_kind(const brain_program *program,
                                              uint32_t sensor);
BRAIN_C_API float brain_program_sensor_range(const brain_program *program,
                                             uint32_t sensor);
BRAIN_C_API float brain_program_sensor_fov(const brain_program *program,
                                           uint32_t sensor);
BRAIN_C_API uint32_t brain_program_sensor_origin_input(
    const brain_program *program, uint32_t sensor);
BRAIN_C_API uint8_t brain_program_sensor_result_type(
    const brain_program *program, uint32_t sensor);
BRAIN_C_API uint32_t brain_program_sensor_period_ticks(
    const brain_program *program, uint32_t sensor);
BRAIN_C_API uint32_t brain_program_sensor_filter_tag_count(
    const brain_program *program, uint32_t sensor);
BRAIN_C_API const char *brain_program_sensor_filter_tag(
    const brain_program *program, uint32_t sensor, uint32_t tag);

#ifdef __cplusplus
}
#endif

#endif
