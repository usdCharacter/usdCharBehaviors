/* The C API from C99: includes brain_c.h as a C compiler sees it and
 * drives every function against the example brain's .brainexec and the
 * blend brain's (clips, inertializers, a hardware bridge), whose paths
 * are the two arguments (brainE2EWriteExample writes both). Returns
 * non-zero when a check fails. */
#include "brain_c.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);      \
            ++failures;                                                      \
        }                                                                    \
    } while (0)

/* What the host callbacks saw. */
typedef struct host_log {
    unsigned sets, resets, commits, events, capsules, queries;
    uint32_t last_set_input;
    uint8_t last_set_kind;
    double crouch;        /* last value set on rig input 0 (double) */
    double foot_goal[3];  /* last value set on rig input 1 (vec3d) */
    uint32_t last_event;
    uint8_t last_phase;
    size_t last_payload_count;
    brain_value last_payload[4];
    float last_velocity[3];
    float last_dt;
    unsigned sets_since_commit;
    unsigned commits_without_write;
} host_log;

static int
set_rig_input(void *ctx, uint32_t input, uint8_t host_kind, const void *value)
{
    host_log *log = (host_log *)ctx;
    ++log->sets;
    ++log->sets_since_commit;
    log->last_set_input = input;
    log->last_set_kind = host_kind;
    if (input == 0 && host_kind == 0)
        memcpy(&log->crouch, value, sizeof(double));
    if (input == 1 && host_kind == 6)
        memcpy(log->foot_goal, value, 3 * sizeof(double));
    return 1;
}

static int
reset_rig_input(void *ctx, uint32_t input)
{
    host_log *log = (host_log *)ctx;
    (void)input;
    ++log->resets;
    ++log->sets_since_commit;
    return 1;
}

static void
commit_rig_inputs(void *ctx)
{
    host_log *log = (host_log *)ctx;
    ++log->commits;
    if (log->sets_since_commit == 0)
        ++log->commits_without_write;
    log->sets_since_commit = 0;
}

static int
query_sensor(void *ctx, uint32_t sensor, brain_value *result, float *confidence)
{
    host_log *log = (host_log *)ctx;
    (void)sensor;
    (void)result;
    (void)confidence;
    ++log->queries;
    return 0;
}

static void
emit_event(void *ctx, uint32_t event, uint8_t phase, const brain_value *payload,
           size_t payload_count)
{
    host_log *log = (host_log *)ctx;
    size_t k;
    ++log->events;
    log->last_event = event;
    log->last_phase = phase;
    log->last_payload_count = payload_count;
    for (k = 0; k < payload_count && k < 4; ++k)
        log->last_payload[k] = payload[k];
}

static void
move_capsule(void *ctx, const float velocity[3], float dt)
{
    host_log *log = (host_log *)ctx;
    ++log->capsules;
    memcpy(log->last_velocity, velocity, 3 * sizeof(float));
    log->last_dt = dt;
}

static brain_value
make_value(uint8_t type, int32_t i, float x, float y, float z)
{
    brain_value v;
    memset(&v, 0, sizeof(v));
    v.type = type;
    v.i = i;
    v.f[0] = x;
    v.f[1] = y;
    v.f[2] = z;
    return v;
}

/* The whole file; NULL when it cannot be read. */
static uint8_t *
read_file(const char *path, size_t *size)
{
    FILE *file = fopen(path, "rb");
    uint8_t *bytes = NULL;
    long length = 0;
    if (!file)
        return NULL;
    if (fseek(file, 0, SEEK_END) == 0 && (length = ftell(file)) > 0 &&
        fseek(file, 0, SEEK_SET) == 0) {
        bytes = (uint8_t *)malloc((size_t)length);
        if (bytes && fread(bytes, 1, (size_t)length, file) != (size_t)length) {
            free(bytes);
            bytes = NULL;
        }
    }
    fclose(file);
    *size = bytes ? (size_t)length : 0;
    return bytes;
}

/* The instance's snapshot in a malloc'd buffer. The size depends on the
 * state, so it is asked for first, every time. */
static uint8_t *
take_snapshot(const brain_instance *brain, size_t *size)
{
    uint8_t *bytes;
    *size = brain_snapshot(brain, NULL, 0);
    CHECK(*size > 0);
    bytes = (uint8_t *)malloc(*size);
    /* One byte short writes nothing and still reports the size. */
    CHECK(brain_snapshot(brain, bytes, *size - 1) == *size);
    CHECK(brain_snapshot(brain, bytes, *size) == *size);
    return bytes;
}

/* Feeds one tick of the jump: Move held, Jump on tick 5, airborne for
 * ticks 6..15 (rising, then falling from tick 12), then ticks it. */
static void
step(brain_instance *brain, const brain_program *program, uint64_t tick)
{
    const uint32_t move = brain_program_find_channel(program, "Move");
    const uint32_t jump = brain_program_find_channel(program, "Jump");
    const uint32_t speed = brain_program_find_channel(program, "VerticalSpeed");
    const uint32_t ai = brain_program_find_source(program, "Ai");
    const int contact = !(tick >= 6 && tick <= 15);
    brain_value v;

    v = make_value(BRAIN_FLOAT2, 0, 1.0f, 0.0f, 0.0f);
    CHECK(brain_push_input(brain, move, &v));
    if (tick == 5) {
        v = make_value(BRAIN_EVENT, 1, 0.0f, 0.0f, 0.0f);
        CHECK(brain_push_input(brain, jump, &v));
    }
    if (tick >= 6 && tick <= 17) {
        v = make_value(BRAIN_FLOAT, 0, tick <= 11 ? 3.0f : -2.0f, 0.0f, 0.0f);
        CHECK(brain_push_input_from(brain, speed, ai, &v));
    }
    v = make_value(BRAIN_BOOL, contact, 0.0f, 0.0f, 0.0f);
    CHECK(brain_feed_tap(brain, 0, &v));
    CHECK(brain_feed_tap(brain, 1, &v));
    v = make_value(BRAIN_FLOAT3, 0, 0.25f, 0.0f, (float)tick * 0.125f);
    CHECK(brain_feed_tap(brain, 2, &v));
    brain_tick(brain);
}

/* What the blend brain's host saw. */
typedef struct blend_log {
    unsigned releases;
    uint32_t released_input;
    uint8_t released_commit;
    brain_value released_value;
    double walk_time; /* last double set on rig input 3 */
    int walk_time_set;
    int32_t body_pulse; /* last int set on rig input 13 */
    double body_duration;
} blend_log;

static int
blend_set_rig_input(void *ctx, uint32_t input, uint8_t host_kind,
                    const void *value)
{
    blend_log *log = (blend_log *)ctx;
    if (input == 3 && host_kind == 0) {
        memcpy(&log->walk_time, value, sizeof(double));
        log->walk_time_set = 1;
    }
    if (input == 13 && host_kind == 3)
        memcpy(&log->body_pulse, value, sizeof(int32_t));
    if (input == 14 && host_kind == 0)
        memcpy(&log->body_duration, value, sizeof(double));
    return 1;
}

static void
blend_drag_released(void *ctx, uint32_t rig_input, const brain_value *value,
                    uint8_t commit)
{
    blend_log *log = (blend_log *)ctx;
    ++log->releases;
    log->released_input = rig_input;
    log->released_commit = commit;
    log->released_value = *value;
}

/* The blend brain: clip time, the manip getters and the release
 * callback, then its hardware bridge through a joint loop fed with what
 * the brain wrote. */
static void
run_blend(const char *path)
{
    enum { JOINTS = 2 };
    uint8_t *bytes;
    size_t size = 0;
    char *error = NULL;
    brain_program *program;
    brain_instance *brain;
    brain_joint_loop *loop;
    brain_host host;
    blend_log log;
    brain_value v;
    double seconds = -1.0;
    double targets[JOINTS];
    double measured[JOINTS] = {0.0, 0.0};
    double efforts[JOINTS] = {0.0, 0.0};
    double positions[JOINTS], velocities[JOINTS], command_efforts[JOINTS];
    uint8_t modes[JOINTS];
    uint32_t speed, dash, walk = BRAIN_NONE, lean_input, walk_input, k;
    int tick, step, published = 0;
    uint8_t trip = BRAIN_TRIP_NONE;

    bytes = read_file(path, &size);
    if (!bytes) {
        printf("cannot read %s\n", path);
        ++failures;
        return;
    }
    program = brain_load(bytes, size, &error);
    free(bytes);
    CHECK(program != NULL && error == NULL);
    if (!program) {
        brain_free_string(error);
        return;
    }

    /* What the program says of itself. */
    CHECK(brain_program_manip_commit(program) == BRAIN_COMMIT_ANIMATION);
    CHECK(brain_program_manip_layer_input(program) == BRAIN_NONE);
    CHECK(brain_program_manip_pause_while_held(program) == 0);
    CHECK(brain_program_inner_rate(program) == 500.0);
    for (k = 0; k < brain_program_output_count(program); ++k)
        if (strcmp(brain_program_output_label(program, k), "Walk") == 0)
            walk = k;
    CHECK(walk != BRAIN_NONE);
    CHECK(brain_program_output_clip_length(program, walk) == 1.1);
    CHECK(brain_program_output_clip_length(program, 9999) == 0.0);
    CHECK(brain_program_bridge_count(program) == 1);
    CHECK(strcmp(brain_program_bridge_label(program, 0), "Arm") == 0);
    CHECK(brain_program_bridge_rate(program, 0) == 500.0);
    CHECK(brain_program_bridge_joint_count(program, 0) == JOINTS);
    CHECK(strcmp(brain_program_bridge_hardware_joint(program, 0, 0),
                 "lean_joint") == 0);
    CHECK(strcmp(brain_program_bridge_hardware_joint(program, 0, 1),
                 "walk_joint") == 0);
    CHECK(brain_program_bridge_joint_source(program, 0, 1) ==
          BRAIN_JOINT_FROM_RIG_INPUT);
    lean_input = brain_program_bridge_joint_index(program, 0, 0);
    walk_input = brain_program_bridge_joint_index(program, 0, 1);
    CHECK(lean_input == 17 && walk_input == 2);
    /* Out of range and NULL. */
    CHECK(brain_program_bridge_label(program, 1) == NULL);
    CHECK(brain_program_bridge_rate(program, 1) == 0.0);
    CHECK(brain_program_bridge_joint_count(program, 1) == 0);
    CHECK(brain_program_bridge_hardware_joint(program, 0, 2) == NULL);
    CHECK(brain_program_bridge_joint_source(program, 0, 2) == 0xff);
    CHECK(brain_program_bridge_joint_index(program, 1, 0) == BRAIN_NONE);
    CHECK(brain_program_bridge_count(NULL) == 0);
    CHECK(brain_program_manip_commit(NULL) == 0xff);
    CHECK(brain_program_manip_layer_input(NULL) == BRAIN_NONE);
    CHECK(brain_program_manip_pause_while_held(NULL) == 0);
    CHECK(brain_program_inner_rate(NULL) == 0.0);
    CHECK(brain_program_output_clip_length(NULL, 0) == 0.0);

    memset(&log, 0, sizeof(log));
    memset(&host, 0, sizeof(host));
    host.struct_size = sizeof(host);
    host.ctx = &log;
    host.set_rig_input = blend_set_rig_input;
    host.drag_released = blend_drag_released;
    brain = brain_create(program, &host, brain_program_seed(program), &error);
    CHECK(brain != NULL);
    loop = brain_joint_loop_create(program, 0, &error);
    CHECK(loop != NULL && error == NULL);
    CHECK(brain_joint_loop_create(program, 1, &error) == NULL && error != NULL);
    brain_free_string(error);
    error = NULL;
    CHECK(brain_joint_loop_create(NULL, 0, NULL) == NULL);
    if (!brain || !loop) {
        brain_joint_loop_destroy(loop);
        brain_destroy(brain);
        brain_program_free(program);
        return;
    }
    CHECK(brain_joint_loop_joint_count(loop) == JOINTS);
    CHECK(brain_joint_loop_trip(loop) == BRAIN_TRIP_NONE);

    speed = brain_program_find_channel(program, "Speed");
    dash = brain_program_find_channel(program, "Dash");
    CHECK(speed != BRAIN_NONE && dash != BRAIN_NONE);
    CHECK(!brain_get_clip_time(brain, walk, &seconds)); /* not playing yet */
    CHECK(!brain_get_last_rig_write(brain, lean_input, &v));

    /* 30 brain ticks at 30 Hz; after each, the two joint targets are what
     * the brain wrote, and the joint loop steps 500 / 30 times. */
    for (tick = 1; tick <= 30; ++tick) {
        v = make_value(BRAIN_FLOAT, 0, 0.6f, 0.0f, 0.0f);
        CHECK(brain_push_input(brain, speed, &v));
        if (tick == 12) {
            v = make_value(BRAIN_EVENT, 1, 0.0f, 0.0f, 0.0f);
            CHECK(brain_push_input(brain, dash, &v));
        }
        if (tick == 20) {
            v = make_value(BRAIN_FLOAT, 0, 0.125f, 0.0f, 0.0f);
            CHECK(brain_push_drag(brain, lean_input, &v, 1));
        }
        if (tick == 22)
            CHECK(brain_push_drag(brain, lean_input, &v, 0));
        brain_tick(brain);
        if (tick == 10) {
            /* Move was entered on tick 1 and its cross-fade let the walk
             * drive write from tick 2: the clip has played for a while. */
            CHECK(brain_get_clip_time(brain, walk, &seconds));
            CHECK(seconds > 0.0 && seconds < 1.1);
            CHECK(log.walk_time_set && log.walk_time == seconds);
            CHECK(brain_get_clip_time(brain, walk, NULL));
        }
        if (tick == 12) {
            /* The dash is an inertialize transition: pulse 1, 0.15 s
             * (4.5 ticks, rounded to 5, of a thirtieth of a second). */
            CHECK(log.body_pulse == 1);
            CHECK(fabs(log.body_duration - 5.0 / 30.0) < 1e-12);
        }
        targets[0] = 0.0;
        targets[1] = 0.0;
        if (brain_get_last_rig_write(brain, lean_input, &v) &&
            v.type == BRAIN_FLOAT)
            targets[0] = v.f[0];
        if (brain_get_last_rig_write(brain, walk_input, &v) &&
            v.type == BRAIN_FLOAT)
            targets[1] = v.f[0];
        published += brain_joint_loop_publish(loop, (uint64_t)tick, targets,
                                              JOINTS);
        for (step = 0; step < 17; ++step) {
            trip = brain_joint_loop_step(loop, 0.002, measured, NULL, efforts,
                                         positions, velocities,
                                         command_efforts, modes, JOINTS);
            CHECK(trip == BRAIN_TRIP_NONE);
            /* Safety: inside the limits, under the velocity cap. */
            CHECK(positions[0] >= -0.5 && positions[0] <= 0.75);
            CHECK(positions[1] >= 0.0 && positions[1] <= 1.0);
            CHECK(fabs(velocities[0]) <= 1.5 && fabs(velocities[1]) <= 1.5);
            CHECK(modes[0] == BRAIN_JOINT_POSITION && command_efforts[1] == 0.0);
            measured[0] = positions[0];
            measured[1] = positions[1];
        }
    }
    CHECK(published == 30);
    /* The drag was held on ticks 20 and 21 and released on 22. */
    CHECK(log.releases == 1 && log.released_input == lean_input);
    CHECK(log.released_commit == BRAIN_COMMIT_ANIMATION);
    CHECK(log.released_value.type == BRAIN_FLOAT &&
          log.released_value.f[0] == 0.125f);
    /* The lean joint follows the speed the brain was given. */
    CHECK(positions[0] > 0.3 && positions[0] <= 0.6 + 1e-6);

    /* A refused publication, the e-stop, and the reset rules. */
    CHECK(!brain_joint_loop_publish(loop, 31, targets, 1));
    CHECK(!brain_joint_loop_publish(loop, 31, NULL, JOINTS));
    CHECK(!brain_joint_loop_publish(NULL, 31, targets, JOINTS));
    brain_joint_loop_set_estop(loop, 1);
    trip = brain_joint_loop_step(loop, 0.002, measured, NULL, efforts,
                                 positions, velocities, command_efforts, modes,
                                 JOINTS);
    CHECK(trip == BRAIN_TRIP_ESTOP && brain_joint_loop_trip(loop) == BRAIN_TRIP_ESTOP);
    /* This bridge's Safety damps on a trip. */
    CHECK(modes[0] == BRAIN_JOINT_DAMP && modes[1] == BRAIN_JOINT_DAMP);
    CHECK(velocities[0] == 0.0 && command_efforts[0] == 0.0);
    CHECK(!brain_joint_loop_reset(loop, measured, efforts, JOINTS)); /* requested */
    brain_joint_loop_set_estop(loop, 0);
    CHECK(!brain_joint_loop_reset(loop, measured, efforts, JOINTS)); /* no target */
    CHECK(brain_joint_loop_publish(loop, 31, targets, JOINTS));
    CHECK(!brain_joint_loop_reset(loop, NULL, NULL, JOINTS));
    CHECK(!brain_joint_loop_reset(loop, measured, efforts, 1));
    CHECK(brain_joint_loop_reset(loop, measured, NULL, JOINTS));
    CHECK(brain_joint_loop_trip(loop) == BRAIN_TRIP_NONE);
    trip = brain_joint_loop_step(loop, 0.002, measured, NULL, NULL, positions,
                                 velocities, command_efforts, modes, JOINTS);
    CHECK(trip == BRAIN_TRIP_NONE && modes[0] == BRAIN_JOINT_POSITION);
    /* The watchdog: 0.1 s of steps with no brain tick. */
    for (step = 0; step < 60 && trip == BRAIN_TRIP_NONE; ++step)
        trip = brain_joint_loop_step(loop, 0.002, NULL, NULL, NULL, positions,
                                     velocities, command_efforts, modes, JOINTS);
    CHECK(trip == BRAIN_TRIP_WATCHDOG && step > 45);
    /* A step that cannot be acted on, and NULL handles. */
    CHECK(brain_joint_loop_step(loop, 0.002, measured, NULL, NULL, positions,
                                velocities, command_efforts, NULL, JOINTS) ==
          BRAIN_TRIP_WATCHDOG); /* the first reason stays */
    CHECK(brain_joint_loop_step(NULL, 0.002, measured, NULL, NULL, positions,
                                velocities, command_efforts, modes, JOINTS) ==
          BRAIN_TRIP_BAD_INPUT);
    CHECK(brain_joint_loop_joint_count(NULL) == 0);
    CHECK(brain_joint_loop_trip(NULL) == BRAIN_TRIP_NONE);
    CHECK(!brain_joint_loop_reset(NULL, measured, NULL, JOINTS));
    brain_joint_loop_set_estop(NULL, 1);
    brain_joint_loop_destroy(NULL);
    CHECK(!brain_get_clip_time(NULL, 0, &seconds));
    CHECK(!brain_get_clip_time(brain, 9999, &seconds));
    CHECK(!brain_get_last_rig_write(NULL, 0, &v));
    CHECK(!brain_get_last_rig_write(brain, lean_input, NULL));

    brain_joint_loop_destroy(loop);
    brain_destroy(brain);
    brain_program_free(program);
}

/* What the version 2 host saw of move_capsule_output. */
typedef struct v2_log {
    unsigned capsule_outputs, plain_capsules;
    uint32_t last_output;
    float last_dt;
} v2_log;

static void
v2_move_capsule_output(void *ctx, uint32_t output, const float velocity[3],
                       float dt)
{
    v2_log *log = (v2_log *)ctx;
    (void)velocity;
    ++log->capsule_outputs;
    log->last_output = output;
    log->last_dt = dt;
}

static void
v2_move_capsule(void *ctx, const float velocity[3], float dt)
{
    v2_log *log = (v2_log *)ctx;
    (void)velocity;
    (void)dt;
    ++log->plain_capsules;
}

/* API version 2 on the example brain: the probes, the stage conventions,
 * the program lookups added in version 2, the per-output capsule
 * callback, slot metadata, fired transitions, the snapshot bound, and
 * recording replayed into a second instance. */
static void
run_v2(const char *path)
{
    uint8_t *bytes;
    size_t size = 0, k, count, max_size, snapshot_size, recorded;
    brain_program *program;
    brain_instance *brain, *replica;
    brain_host host;
    v2_log log;
    float min = 0.0f, max = 0.0f, confidence = 0.0f;
    uint64_t written = 99;
    uint32_t source = 0, fired[8], fired_count, tick, saw_to_jump = 0;
    uint32_t saw_to_land = 0, held[2], held_count, holds = 0;
    brain_input_event events[512];
    uint8_t *a, *b;
    size_t a_size, b_size;

    /* The probes. */
    CHECK(brain_api_has("brain_api_has"));
    CHECK(brain_api_has("brain_load"));
    CHECK(brain_api_has("brain_snapshot_max_size"));
    CHECK(brain_api_has("brain_host.drag_released"));
    CHECK(brain_api_has("brain_host.move_capsule_output"));
    CHECK(!brain_api_has("brain_host.no_such_callback"));
    CHECK(!brain_api_has("brain_no_such_function"));
    CHECK(!brain_api_has(""));
    CHECK(!brain_api_has(NULL));
    CHECK(brain_api_version() >= 2);

    bytes = read_file(path, &size);
    program = bytes ? brain_load(bytes, size, NULL) : NULL;
    free(bytes);
    CHECK(program != NULL);
    if (!program)
        return;

    /* USD's fallbacks: the example's description sets neither. */
    CHECK(brain_program_up_axis(program) == BRAIN_UP_AXIS_Y);
    CHECK(brain_program_meters_per_unit(program) == 0.01);
    CHECK(brain_program_up_axis(NULL) == 0xff);
    CHECK(brain_program_meters_per_unit(NULL) == 0.0);

    /* Channels: Move is a ranged Move, Jump an Action, VerticalSpeed
     * neither. */
    CHECK(brain_program_channel_semantic(program, 0) == BRAIN_SEMANTIC_MOVE);
    CHECK(brain_program_channel_semantic(program, 1) == BRAIN_SEMANTIC_ACTION);
    CHECK(brain_program_channel_semantic(program, 2) == BRAIN_SEMANTIC_CUSTOM);
    CHECK(brain_program_channel_semantic(program, 99) == 0xff);
    CHECK(brain_program_channel_range(program, 0, &min, &max) && min == -1.0f &&
          max == 1.0f);
    CHECK(brain_program_channel_range(program, 0, NULL, NULL));
    CHECK(!brain_program_channel_range(program, 2, &min, &max));
    CHECK(!brain_program_channel_range(NULL, 0, &min, &max));

    /* Sources as authored. */
    CHECK(brain_program_source_kind(program, 0) == BRAIN_SOURCE_PLAYER);
    CHECK(brain_program_source_kind(program, 1) == BRAIN_SOURCE_AI);
    CHECK(brain_program_source_kind(program, 2) == 0xff);
    CHECK(brain_program_source_priority(program, 0) == 10);
    CHECK(brain_program_source_priority(program, 1) == 0);
    CHECK(brain_program_source_enabled(program, 0) == 1);
    CHECK(brain_program_source_enabled(program, 2) == 0);
    CHECK(brain_program_source_is_upstream(program, 0) == 0);
    CHECK(brain_program_source_is_upstream(NULL, 0) == 0);

    /* Taps. */
    CHECK(brain_program_tap_reduce(program, 0) == BRAIN_REDUCE_LATEST);
    CHECK(brain_program_tap_reduce(program, 3) == 0xff);
    CHECK(brain_program_tap_confidence(program, 0) == 1.0f);
    CHECK(brain_program_tap_confidence(program, 3) == 0.0f);

    /* Outputs: CrouchLayer, PlantFootL, Move, Landed. */
    CHECK(brain_program_find_output(program, "Landed") == 3);
    CHECK(brain_program_find_output(program, "Nope") == BRAIN_NONE);
    CHECK(brain_program_find_output(program, NULL) == BRAIN_NONE);
    CHECK(brain_program_output_rig_input(program, 0) == 0);
    CHECK(brain_program_output_rig_input(program, 1) == 1);
    CHECK(brain_program_output_rig_input(program, 2) == BRAIN_NONE);
    CHECK(brain_program_output_event_window(program, 3) == 0);
    CHECK(brain_program_output_event_window(program, 0) == 0);
    CHECK(brain_program_output_payload_count(program, 3) == 2);
    CHECK(brain_program_output_payload_count(program, 0) == 0);
    CHECK(strcmp(brain_program_slot_label(
                     program, brain_program_output_payload_slot(program, 3, 0)),
                 "footL:contactPos") == 0);
    CHECK(strcmp(brain_program_slot_label(
                     program, brain_program_output_payload_slot(program, 3, 1)),
                 "verticalSpeed") == 0);
    CHECK(brain_program_output_payload_slot(program, 3, 2) == BRAIN_NONE);
    CHECK(brain_program_output_locomotion_mode(program, 2) ==
          BRAIN_LOCOMOTION_CAPSULE);
    CHECK(brain_program_output_locomotion_mode(program, 3) == 0xff);

    /* Machine structure: Main holds Ground, Jump, Land. */
    CHECK(brain_program_entry_machine(program) == 0);
    CHECK(brain_program_entry_machine(NULL) == BRAIN_NONE);
    CHECK(brain_program_find_machine(program, "Main") == 0);
    CHECK(brain_program_find_machine(program, "Other") == BRAIN_NONE);
    CHECK(brain_program_machine_parent_state(program, 0) == BRAIN_NONE);
    CHECK(brain_program_machine_initial_state(program, 0) == 0);
    CHECK(brain_program_machine_initial_state(program, 1) == BRAIN_NONE);
    CHECK(brain_program_state_machine(program, 2) == 0);
    CHECK(brain_program_state_machine(program, 3) == BRAIN_NONE);
    CHECK(brain_program_state_child_machine(program, 1) == BRAIN_NONE);
    CHECK(brain_program_find_state(program, 0, "Land") == 2);
    CHECK(brain_program_find_state(program, BRAIN_NONE, "Jump") == 1);
    CHECK(brain_program_find_state(program, 1, "Land") == BRAIN_NONE);
    CHECK(brain_program_find_state(program, 0, NULL) == BRAIN_NONE);
    CHECK(brain_program_transition_count(program) == 3);
    CHECK(strcmp(brain_program_transition_label(program, 0), "ToJump") == 0);
    CHECK(brain_program_transition_label(program, 3) == NULL);
    CHECK(brain_program_transition_target(program, 0) == 1);
    CHECK(brain_program_transition_target(program, 2) == 0);
    CHECK(brain_program_transition_target(program, 3) == BRAIN_NONE);

    /* An instance whose host takes move_capsule_output. */
    memset(&log, 0, sizeof(log));
    memset(&host, 0, sizeof(host));
    host.struct_size = sizeof(host);
    host.ctx = &log;
    host.move_capsule = v2_move_capsule;
    host.move_capsule_output = v2_move_capsule_output;
    brain = brain_create(program, &host, 42, NULL);
    replica = brain_create(program, NULL, 42, NULL);
    CHECK(brain != NULL && replica != NULL);
    if (!brain || !replica) {
        brain_destroy(brain);
        brain_destroy(replica);
        brain_program_free(program);
        return;
    }
    CHECK(brain_get_dt(brain) == (float)(1.0 / 60.0));
    CHECK(brain_get_dt(NULL) == 0.0f);
    /* Drags only on the program's own inputs here: 0 drag-only inputs. */
    max_size = brain_snapshot_max_size(brain, 0);
    CHECK(max_size >= brain_snapshot(brain, NULL, 0));
    CHECK(brain_snapshot_max_size(brain, 2) == max_size + 2 * 79);
    CHECK(brain_snapshot_max_size(NULL, 0) == 0);

    CHECK(brain_set_recording(brain, 1));
    CHECK(brain_is_recording(brain) && !brain_is_recording(replica));
    CHECK(!brain_set_recording(NULL, 1) && !brain_is_recording(NULL));
    CHECK(!brain_set_held(brain, 0xFFFFFFFFu, 1));
    CHECK(!brain_set_held(NULL, 1, 1));
    for (tick = 1; tick <= 30; ++tick) {
        /* Rig input 40 is held from outside over ticks 5 to 11: one
         * hold-only input, listed as held, recorded and replayed. */
        if (tick == 5)
            CHECK(brain_set_held(brain, 40, 1));
        if (tick == 12)
            CHECK(brain_set_held(brain, 40, 0));
        step(brain, program, tick);
        held_count = brain_held_rig_inputs(brain, held, 2);
        CHECK(tick >= 5 && tick < 12 ? held_count == 1 && held[0] == 40
                                     : held_count == 0);
        snapshot_size = brain_snapshot(brain, NULL, 0);
        CHECK(snapshot_size <= (tick >= 5 && tick <= 12
                                    ? brain_snapshot_max_size(brain, 1)
                                    : max_size));
        fired_count = brain_get_fired_transitions(brain, fired, 8);
        CHECK(fired_count <= 1);
        if (fired_count == 1 && fired[0] == 0) {
            ++saw_to_jump;
            CHECK(brain_get_active_state(brain, 0) == 1);
            /* ToJump inertializes: no cross-fade. */
            CHECK(!brain_is_blending(brain, 0));
        }
        if (fired_count == 1 && fired[0] == 1) {
            ++saw_to_land;
            CHECK(brain_get_active_state(brain, 0) == 2);
            CHECK(brain_is_blending(brain, 0)); /* ToLand fades over 0.2 s */
        }
        CHECK(brain_get_fired_transitions(brain, NULL, 0) == fired_count);
    }
    CHECK(saw_to_jump == 1 && saw_to_land == 1);
    CHECK(!brain_is_blending(brain, 7) && !brain_is_blending(NULL, 0));
    CHECK(brain_get_fired_transitions(NULL, fired, 8) == 0);
    /* The capsule calls name output 2, and move_capsule is not called. */
    CHECK(log.capsule_outputs == 30 && log.plain_capsules == 0);
    CHECK(log.last_output == 2 && log.last_dt == brain_get_dt(brain));

    /* Slot meta: Move's slot (0) is written by its channel every tick. */
    CHECK(brain_get_slot_meta(brain, 0, &written, &confidence, &source));
    CHECK(written == 30 && confidence == 1.0f && source == 0);
    CHECK(brain_get_slot_meta(brain, 0, NULL, NULL, NULL));
    CHECK(!brain_get_slot_meta(brain, 99, &written, NULL, NULL));
    CHECK(!brain_get_slot_meta(NULL, 0, &written, NULL, NULL));

    /* The recording replayed tick by tick into the replica gives the
     * same state. */
    recorded = brain_recording_count(brain);
    CHECK(recorded > 30 && recorded <= 512);
    count = brain_read_recording(brain, 0, events, 512);
    CHECK(count == recorded);
    CHECK(brain_read_recording(brain, recorded - 1, events + 511, 1) == 1);
    CHECK(brain_read_recording(brain, recorded, events + 511, 1) == 0);
    CHECK(brain_read_recording(NULL, 0, events, 512) == 0);
    CHECK(events[0].tick == 1);
    for (k = 0; k < count; ++k) {
        CHECK(events[k].kind <= BRAIN_EVENT_HELD && events[k].tick >= 1 &&
              events[k].tick <= 30);
        if (events[k].kind == BRAIN_EVENT_HELD) {
            ++holds;
            CHECK(events[k].index == 40 &&
                  events[k].source == (events[k].tick == 5 ? 1u : 0u) &&
                  (events[k].tick == 5 || events[k].tick == 12));
        }
    }
    CHECK(holds == 2);
    for (tick = 1; tick <= 30; ++tick) {
        CHECK(brain_replay_next_tick(replica, events, count));
        brain_tick(replica);
    }
    CHECK(!brain_replay_next_tick(NULL, events, count));
    CHECK(!brain_replay_next_tick(replica, NULL, 1));
    CHECK(brain_replay_next_tick(replica, NULL, 0));
    a = take_snapshot(brain, &a_size);
    b = take_snapshot(replica, &b_size);
    CHECK(a_size == b_size && memcmp(a, b, a_size) == 0);
    free(a);
    free(b);
    brain_clear_recording(brain);
    CHECK(brain_recording_count(brain) == 0);
    CHECK(brain_set_recording(brain, 0) && !brain_is_recording(brain));
    brain_clear_recording(NULL);
    CHECK(brain_recording_count(NULL) == 0);
    CHECK(sizeof(brain_input_event) == 48 &&
          offsetof(brain_input_event, value) == 24);

    brain_destroy(replica);
    brain_destroy(brain);
    brain_program_free(program);
}

int
main(int argc, char **argv)
{
    uint8_t *bytes;
    size_t size = 0;
    char *error = NULL;
    brain_program *program;
    brain_program *spare;
    brain_instance *brain;
    brain_host host;
    host_log log;
    brain_value v;
    uint64_t tick;
    uint8_t *snapshot;
    uint8_t *later;
    size_t snapshot_size;
    size_t later_size = 0;
    uint32_t ground, state_at_10;
    unsigned events_at_10;

    if (argc != 3) {
        printf("expected the example .brainexec and the blend .brainexec\n");
        return 2;
    }
    bytes = read_file(argv[1], &size);
    if (!bytes) {
        printf("cannot read %s\n", argv[1]);
        return 1;
    }

    CHECK(brain_api_version() == BRAIN_C_API_VERSION);
    CHECK(brain_format_version() >= 1);

    /* A truncated image is refused with a message. */
    program = brain_load(bytes, size / 2, &error);
    CHECK(program == NULL && error != NULL && strlen(error) > 0);
    brain_free_string(error);
    error = NULL;

    program = brain_load(bytes, size, &error);
    CHECK(program != NULL && error == NULL);
    spare = brain_load(bytes, size, NULL);
    CHECK(spare != NULL);
    free(bytes);
    if (!program) {
        printf("brain_load: %s\n", error ? error : "(no reason)");
        brain_free_string(error);
        return 1;
    }

    /* The tables. */
    CHECK(brain_program_tick_rate(program) == 60.0);
    CHECK(brain_program_seed(program) == 42);
    CHECK(brain_program_channel_count(program) == 3);
    CHECK(brain_program_find_channel(program, "Move") == 0);
    CHECK(brain_program_find_channel(program, "Missing") == BRAIN_NONE);
    CHECK(strcmp(brain_program_channel_label(program, 1), "Jump") == 0);
    CHECK(brain_program_channel_label(program, 3) == NULL);
    CHECK(brain_program_channel_type(program, 0) == BRAIN_FLOAT2);
    CHECK(brain_program_channel_type(program, 1) == BRAIN_EVENT);
    CHECK(brain_program_channel_type(program, 2) == BRAIN_FLOAT);
    CHECK(brain_program_channel_is_out(program, 0) == 0);
    CHECK(brain_program_source_count(program) == 2);
    CHECK(brain_program_find_source(program, "Player") == 0);
    CHECK(brain_program_find_source(program, "Ai") == 1);
    CHECK(strcmp(brain_program_source_label(program, 0), "Player") == 0);
    CHECK(strcmp(brain_program_source_label(program, 1), "Ai") == 0);
    CHECK(brain_program_source_label(program, 2) == NULL);
    CHECK(brain_program_tap_count(program) == 3);
    CHECK(brain_program_tap_rig_output(program, 2) == 2);
    CHECK(brain_program_tap_rig_output(program, 3) == BRAIN_NONE);
    CHECK(brain_program_tap_type(program, 0) == BRAIN_BOOL);
    CHECK(brain_program_tap_type(program, 2) == BRAIN_FLOAT3);
    CHECK(brain_program_tap_slot(program, 0) ==
          brain_program_find_slot(program, "footL:contact"));
    CHECK(brain_program_tap_slot(program, 2) == 5);
    CHECK(brain_program_tap_slot(program, 3) == BRAIN_NONE);
    CHECK(strcmp(brain_program_tap_label(program, 1), "FootContactR") == 0);
    CHECK(brain_program_tap_label(program, 3) == NULL);
    CHECK(brain_program_output_count(program) == 4);
    CHECK(strcmp(brain_program_output_label(program, 0), "CrouchLayer") == 0);
    CHECK(brain_program_output_label(program, 4) == NULL);
    CHECK(brain_program_output_kind(program, 0) == BRAIN_OUTPUT_LAYER_DRIVE);
    CHECK(brain_program_output_kind(program, 1) == BRAIN_OUTPUT_RIG_BINDING);
    CHECK(brain_program_output_kind(program, 2) == BRAIN_OUTPUT_LOCOMOTION);
    CHECK(brain_program_output_kind(program, 3) == BRAIN_OUTPUT_EVENT);
    CHECK(brain_program_output_kind(program, 4) == 0xff);
    {
        /* An event bridge finds its events by walking the outputs. */
        uint32_t output, events = 0, last = BRAIN_NONE;
        for (output = 0; output < brain_program_output_count(program); ++output)
            if (brain_program_output_kind(program, output) == BRAIN_OUTPUT_EVENT) {
                ++events;
                last = output;
            }
        CHECK(events == 1);
        CHECK(last != BRAIN_NONE &&
              strcmp(brain_program_output_label(program, last), "Landed") == 0);
    }
    CHECK(brain_program_sensor_count(program) == 0);
    CHECK(brain_program_sensor_label(program, 0) == NULL);
    CHECK(brain_program_sensor_kind(program, 0) == 0xff);
    CHECK(brain_program_sensor_range(program, 0) == 0.0f);
    CHECK(brain_program_sensor_fov(program, 0) == 0.0f);
    CHECK(brain_program_sensor_origin_input(program, 0) == BRAIN_NONE);
    CHECK(brain_program_sensor_result_type(program, 0) == 0xff);
    CHECK(brain_program_sensor_period_ticks(program, 0) == 0);
    CHECK(brain_program_sensor_filter_tag_count(program, 0) == 0);
    CHECK(brain_program_sensor_filter_tag(program, 0, 0) == NULL);
    CHECK(brain_program_slot_count(program) == 6);
    CHECK(brain_program_find_slot(program, "move") == 0);
    CHECK(brain_program_find_slot(program, "nope") == BRAIN_NONE);
    CHECK(brain_program_slot_type(program, 0) == BRAIN_FLOAT2);
    CHECK(brain_program_slot_type(program, 1) == BRAIN_BOOL);
    CHECK(brain_program_slot_type(program, 5) == BRAIN_FLOAT3);
    CHECK(brain_program_slot_type(program, 6) == 0xff);
    CHECK(strcmp(brain_program_slot_label(program, 4), "verticalSpeed") == 0);
    CHECK(brain_program_slot_label(program, 6) == NULL);
    CHECK(brain_program_machine_count(program) == 1);
    CHECK(strcmp(brain_program_machine_label(program, 0), "Main") == 0);
    CHECK(brain_program_machine_label(program, 1) == NULL);
    CHECK(brain_program_state_count(program) == 3);
    CHECK(strcmp(brain_program_state_label(program, 0), "Ground") == 0);
    CHECK(strcmp(brain_program_state_label(program, 2), "Land") == 0);
    CHECK(brain_program_state_label(program, 3) == NULL);

    /* The rig pin. */
    {
        const char *const inputs[2] = {"a", "b"};
        const uint8_t kinds[2] = {0, 6};
        const char *const outputs[1] = {"contact"};
        const uint64_t hash = brain_program_rig_hash(program);
        const uint32_t format = brain_program_rigexec_format(program);
        const uint32_t abi = brain_program_registry_abi(program);
        CHECK(hash == 0x1234abcdu && format == 3 && abi == 7);
        CHECK(brain_program_check_rig(program, hash, format, abi, &error) == 1);
        CHECK(error == NULL);
        CHECK(brain_program_check_rig(program, hash + 1, format, abi, &error) == 0);
        CHECK(error != NULL && strstr(error, "recompile") != NULL);
        brain_free_string(error);
        error = NULL;
        CHECK(brain_program_check_rig(program, hash, format + 1, abi, NULL) == 0);
        CHECK(brain_program_check_rig(program, hash, format, abi + 1, NULL) == 0);
        CHECK(brain_program_check_rig(program, 0, format, abi, NULL) == 0);
        CHECK(brain_hash_rig_table(inputs, kinds, 2, outputs, 1) != 0);
        CHECK(brain_hash_rig_table(inputs, kinds, 2, outputs, 1) !=
              brain_hash_rig_table(inputs, kinds, 2, outputs, 0));
        CHECK(brain_hash_rig_table(inputs, kinds, 2, outputs, 1) ==
              brain_hash_rig_table(inputs, kinds, 2, outputs, 1));
    }

    /* An instance with every callback. */
    memset(&log, 0, sizeof(log));
    memset(&host, 0, sizeof(host));
    host.struct_size = sizeof(host);
    host.ctx = &log;
    host.set_rig_input = set_rig_input;
    host.reset_rig_input = reset_rig_input;
    host.commit_rig_inputs = commit_rig_inputs;
    host.query_sensor = query_sensor;
    host.emit_event = emit_event;
    host.move_capsule = move_capsule;
    brain = brain_create(program, &host, brain_program_seed(program), &error);
    CHECK(brain != NULL && error == NULL);
    if (!brain) {
        printf("brain_create: %s\n", error ? error : "(no reason)");
        brain_free_string(error);
        brain_program_free(program);
        return 1;
    }
    CHECK(brain_tick_count(brain) == 0);
    ground = brain_get_active_state(brain, 0);
    CHECK(ground == 0);

    /* Ground -> Jump on tick 5, -> Land on tick 16, -> Ground on 17. */
    snapshot = NULL;
    snapshot_size = 0;
    state_at_10 = BRAIN_NONE;
    events_at_10 = 0;
    for (tick = 1; tick <= 40; ++tick) {
        uint32_t want = 0;
        step(brain, program, tick);
        CHECK(brain_tick_count(brain) == tick);
        if (tick >= 5 && tick <= 15)
            want = 1;
        else if (tick == 16)
            want = 2;
        CHECK(brain_get_active_state(brain, 0) == want);
        CHECK(log.capsules == tick);
        if (tick == 10) {
            snapshot = take_snapshot(brain, &snapshot_size);
            state_at_10 = brain_get_active_state(brain, 0);
            events_at_10 = log.events;
        }
        if (tick == 16) {
            /* The Landed event, with the contact position and speed. It
             * has no window, so it fires. */
            CHECK(log.events == 1 && log.last_event == 3);
            CHECK(log.last_phase == BRAIN_PHASE_FIRE);
            CHECK(log.last_payload_count == 2);
            CHECK(log.last_payload[0].type == BRAIN_FLOAT3 &&
                  log.last_payload[0].f[2] == 2.0f);
            CHECK(log.last_payload[1].type == BRAIN_FLOAT &&
                  log.last_payload[1].f[0] == -2.0f);
            CHECK(log.sets == 0);
        }
        if (tick == 17) {
            /* Land's outputs: the crouch layer starts its fade, one fifth
             * of its 0.6, and the foot goal takes the contact position. */
            const float fifth = 0.6f * (1.0f / 5.0f);
            CHECK(log.sets == 2 && log.commits == 1);
            CHECK(log.crouch == (double)fifth);
            CHECK(log.foot_goal[0] == 0.25 && log.foot_goal[1] == 0.0 &&
                  log.foot_goal[2] == 17 * 0.125);
        }
        /* The foot goal is reset when Land's weight reaches 0; the
         * layer fades for four more ticks and is reset on the fifth. */
        if (tick == 32)
            CHECK(log.resets == 1 && log.sets == 31);
        if (tick == 36)
            CHECK(log.resets == 2);
    }
    CHECK(log.commits == 20 && log.commits_without_write == 0);
    CHECK(log.sets == 34 && log.resets == 2);
    CHECK(log.queries == 0);
    CHECK(log.last_dt == (float)(1.0 / 60.0));
    /* The capsule reached full speed along x. */
    CHECK(log.last_velocity[0] == 5.0f && log.last_velocity[1] == 0.0f &&
          log.last_velocity[2] == 0.0f);

    /* Slots and channels. */
    CHECK(brain_get_slot(brain, 0, &v) && v.type == BRAIN_FLOAT2 &&
          v.f[0] == 1.0f && v.f[1] == 0.0f);
    CHECK(brain_get_slot(brain, 5, &v) && v.type == BRAIN_FLOAT3 &&
          v.f[2] == 5.0f);
    CHECK(!brain_get_slot(brain, 6, &v));
    CHECK(!brain_get_out_channel(brain, 0, &v));
    CHECK(brain_get_active_state(brain, 1) == BRAIN_NONE);
    CHECK(!brain_set_upstream(brain, 1, NULL, &error));
    CHECK(error != NULL);
    brain_free_string(error);
    error = NULL;

    /* Refused inputs. */
    v = make_value(BRAIN_FLOAT, 0, 1.0f, 0.0f, 0.0f);
    CHECK(!brain_push_input(brain, 0, &v));
    v = make_value(9, 0, 0.0f, 0.0f, 0.0f);
    CHECK(!brain_push_input(brain, 0, &v));
    CHECK(!brain_feed_tap(brain, 7, &v));
    {
        /* A NaN or an infinity is refused and changes nothing. */
        size_t before_size = 0, after_size = 0;
        uint8_t *before = take_snapshot(brain, &before_size);
        uint8_t *after;
        v = make_value(BRAIN_FLOAT2, 0, NAN, 0.0f, 0.0f);
        CHECK(!brain_push_input(brain, 0, &v));
        CHECK(!brain_push_input_from(brain, 0, 1, &v));
        v = make_value(BRAIN_FLOAT2, 0, 0.0f, -INFINITY, 0.0f);
        CHECK(!brain_push_input(brain, 0, &v));
        v = make_value(BRAIN_FLOAT, 0, INFINITY, 0.0f, 0.0f);
        CHECK(!brain_push_input_from(brain, 2, 1, &v));
        v = make_value(BRAIN_FLOAT3, 0, 1.0f, 2.0f, NAN);
        CHECK(!brain_feed_tap(brain, 2, &v));
        CHECK(!brain_push_drag(brain, 1, &v, 1));
        v = make_value(BRAIN_FLOAT, 0, NAN, 0.0f, 0.0f);
        CHECK(!brain_push_drag(brain, 0, &v, 1));
        CHECK(!brain_push_drag(brain, 77, &v, 1));
        after = take_snapshot(brain, &after_size);
        CHECK(before && after && before_size == after_size &&
              memcmp(before, after, before_size) == 0);
        free(before);
        free(after);
        /* A component the type does not use is not looked at. */
        v = make_value(BRAIN_FLOAT2, 0, 1.0f, 0.0f, NAN);
        CHECK(brain_push_input(brain, 0, &v));
    }

    /* A source can be switched off and on again; pushes from it are
     * refused while it is off. */
    {
        const uint32_t ai = brain_program_find_source(program, "Ai");
        const uint32_t speed = brain_program_find_channel(program, "VerticalSpeed");
        v = make_value(BRAIN_FLOAT, 0, 1.0f, 0.0f, 0.0f);
        CHECK(brain_get_source_enabled(brain, ai) == 1);
        CHECK(brain_get_source_enabled(brain, 99) == 0);
        CHECK(!brain_set_source_enabled(brain, 99, 1));
        CHECK(brain_set_source_enabled(brain, ai, 0));
        CHECK(brain_get_source_enabled(brain, ai) == 0);
        CHECK(!brain_push_input_from(brain, speed, ai, &v));
        CHECK(brain_set_source_enabled(brain, ai, 1));
        CHECK(brain_get_source_enabled(brain, ai) == 1);
    }

    /* A drag on the foot goal: the dragged value reaches the rig, and the
     * input is listed as held from the tick that sampled the drag. */
    {
        uint32_t held[2] = {77, 77};
        CHECK(brain_held_rig_inputs(brain, held, 2) == 0);
        v = make_value(BRAIN_FLOAT3, 0, 7.0f, 8.0f, 9.0f);
        CHECK(brain_push_drag(brain, 1, &v, 1));
        step(brain, program, 41);
        CHECK(log.last_set_input == 1 && log.last_set_kind == 6);
        CHECK(log.foot_goal[0] == 7.0 && log.foot_goal[1] == 8.0 &&
              log.foot_goal[2] == 9.0);
        CHECK(brain_held_rig_inputs(brain, held, 2) == 1 && held[0] == 1 &&
              held[1] == 77);
        CHECK(brain_held_rig_inputs(brain, NULL, 0) == 1);
        CHECK(brain_push_drag(brain, 1, NULL, 0));
        step(brain, program, 42);
        CHECK(brain_held_rig_inputs(brain, held, 2) == 0);
    }

    /* Rollback: restore tick 10 and run to the same tick again. At tick
     * 42 the rig holds the released drag on input 1; at tick 10 the
     * brain had set nothing, so the restore queues input 1 and the next
     * tick hands it back to the rig. */
    later = take_snapshot(brain, &later_size);
    CHECK(brain_restore(brain, snapshot, snapshot_size));
    CHECK(brain_tick_count(brain) == 10);
    CHECK(brain_get_active_state(brain, 0) == state_at_10);
    log.events = events_at_10;
    {
        uint32_t pending[2] = {77, 77};
        const unsigned resets_before = log.resets;
        CHECK(brain_pending_rig_resets(brain, pending, 2) == 1 &&
              pending[0] == 1 && pending[1] == 77);
        CHECK(brain_pending_rig_resets(brain, NULL, 0) == 1);
        step(brain, program, 11);
        CHECK(log.resets == resets_before + 1);
        CHECK(brain_pending_rig_resets(brain, pending, 2) == 0);
    }
    for (tick = 12; tick <= 40; ++tick)
        step(brain, program, tick);
    CHECK(log.events == 1);
    v = make_value(BRAIN_FLOAT3, 0, 7.0f, 8.0f, 9.0f);
    CHECK(brain_push_drag(brain, 1, &v, 1));
    step(brain, program, 41);
    CHECK(brain_push_drag(brain, 1, NULL, 0));
    step(brain, program, 42);
    {
        size_t replayed_size = 0;
        uint8_t *replayed = take_snapshot(brain, &replayed_size);
        CHECK(replayed_size == later_size &&
              memcmp(replayed, later, later_size) == 0);
        free(replayed);
    }
    /* Damaged bytes are refused. */
    later[later_size / 2] ^= 0x10;
    CHECK(!brain_restore(brain, later, later_size));
    CHECK(!brain_restore(brain, snapshot, snapshot_size - 1));
    free(snapshot);
    free(later);

    /* A second instance with no host at all, and null handles. */
    {
        brain_instance *quiet = brain_create(program, NULL, 7, NULL);
        CHECK(quiet != NULL);
        step(quiet, program, 1);
        CHECK(brain_tick_count(quiet) == 1);
        brain_destroy(quiet);
    }
    /* The instance keeps the program alive: the handle may go first. */
    {
        brain_instance *orphan = brain_create(spare, &host, 42, NULL);
        const unsigned capsules_before = log.capsules;
        CHECK(orphan != NULL);
        brain_program_free(spare);
        spare = NULL;
        for (tick = 1; orphan && tick <= 20; ++tick) {
            v = make_value(BRAIN_FLOAT2, 0, 1.0f, 0.0f, 0.0f);
            CHECK(brain_push_input(orphan, 0, &v));
            v = make_value(BRAIN_BOOL, 1, 0.0f, 0.0f, 0.0f);
            CHECK(brain_feed_tap(orphan, 0, &v));
            brain_tick(orphan);
        }
        CHECK(brain_tick_count(orphan) == 20);
        CHECK(log.capsules == capsules_before + 20);
        CHECK(brain_get_slot(orphan, 0, &v) && v.type == BRAIN_FLOAT2 &&
              v.f[0] == 1.0f);
        CHECK(!brain_get_slot(orphan, 6, &v));
        {
            size_t orphan_size = 0;
            uint8_t *orphan_bytes = take_snapshot(orphan, &orphan_size);
            CHECK(orphan_bytes && brain_restore(orphan, orphan_bytes, orphan_size));
            free(orphan_bytes);
        }
        brain_destroy(orphan);
    }
    brain_program_free(spare);

    /* Nothing threw: the instance never failed. */
    CHECK(brain_is_failed(brain) == 0);
    CHECK(brain_last_error(brain) != NULL && brain_last_error(brain)[0] == 0);
    CHECK(brain_is_failed(NULL) == 0 && brain_last_error(NULL) == NULL);
    CHECK(brain_held_rig_inputs(NULL, NULL, 0) == 0);
    CHECK(brain_pending_rig_resets(NULL, NULL, 0) == 0);
    CHECK(brain_get_source_enabled(NULL, 0) == 0);
    CHECK(!brain_set_source_enabled(NULL, 0, 1));

    /* A host that did not say how large its struct is is refused. */
    {
        brain_host unsized = host;
        unsized.struct_size = 0;
        error = NULL;
        CHECK(brain_create(program, &unsized, 0, &error) == NULL);
        CHECK(error != NULL && strstr(error, "struct_size") != NULL);
        brain_free_string(error);
        error = NULL;
    }
    /* The layout a binding in another language relies on. */
    CHECK(sizeof(brain_value) == 24 && offsetof(brain_value, type) == 0 &&
          offsetof(brain_value, i) == 4 && offsetof(brain_value, f) == 8);

    brain_tick(NULL);
    brain_destroy(NULL);
    brain_program_free(NULL);
    brain_free_string(NULL);
    CHECK(brain_create(NULL, &host, 0, NULL) == NULL);
    CHECK(brain_load(NULL, 0, NULL) == NULL);
    CHECK(brain_tick_count(NULL) == 0);
    CHECK(brain_snapshot(NULL, NULL, 0) == 0);
    CHECK(brain_get_active_state(NULL, 0) == BRAIN_NONE);
    CHECK(brain_program_channel_count(NULL) == 0);
    CHECK(brain_program_source_label(NULL, 0) == NULL);
    CHECK(brain_program_tap_slot(NULL, 0) == BRAIN_NONE);
    CHECK(brain_program_tap_label(NULL, 0) == NULL);
    CHECK(brain_program_output_kind(NULL, 0) == 0xff);
    CHECK(brain_program_slot_type(NULL, 0) == 0xff);
    CHECK(brain_program_slot_label(NULL, 0) == NULL);
    CHECK(brain_program_machine_count(NULL) == 0);
    CHECK(brain_program_machine_label(NULL, 0) == NULL);
    CHECK(brain_program_state_count(NULL) == 0);
    CHECK(brain_program_state_label(NULL, 0) == NULL);

    brain_destroy(brain);
    brain_program_free(program);

    run_blend(argv[2]);
    run_v2(argv[1]);

    if (failures) {
        printf("brainE2ECApi: %d check(s) FAILED\n", failures);
        return 1;
    }
    printf("brainE2ECApi: ok\n");
    return 0;
}
