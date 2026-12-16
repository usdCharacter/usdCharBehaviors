/* The C API from C99: includes brain_c.h as a C compiler sees it and
 * drives every function against the example brain's .brainexec, whose
 * path is the one argument (brainE2EWriteExample writes it). Returns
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

    if (argc != 2) {
        printf("expected the example .brainexec\n");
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

    if (failures) {
        printf("brainE2ECApi: %d check(s) FAILED\n", failures);
        return 1;
    }
    printf("brainE2ECApi: ok\n");
    return 0;
}
