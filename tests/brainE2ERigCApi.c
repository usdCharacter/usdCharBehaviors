/* The rig bridge from C99: includes brain_rig_c.h (and through it
 * brain_c.h) as a C compiler sees it, links the brain_rig_c library alone,
 * and drives every brain_rig_* function against usdRig's rolling ball
 * with two published op outputs and a brain compiled against it, which
 * brainE2ERigFixtures writes into the directory given. brainE2ERigCApiCompare
 * holds the same loop bit for bit against the C++ libraries; this file
 * holds the C contract: results, NULL and out-of-range handling, and the
 * errors. Returns non-zero when a check fails. */
#include "brain_rig_c.h"

#include <math.h>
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

static const char kTx[] = "/BallAsset/Rig/Controls/Move.avars:tx";

static uint8_t *
read_file(const char *dir, const char *name, size_t *size)
{
    char path[4096];
    FILE *file;
    uint8_t *bytes = NULL;
    long length = 0;
    *size = 0;
    if (strlen(dir) + strlen(name) + 2 > sizeof(path))
        return NULL;
    strcpy(path, dir);
    strcat(path, "/");
    strcat(path, name);
    file = fopen(path, "rb");
    if (!file) {
        printf("cannot open %s\n", path);
        return NULL;
    }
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

static int
contains(const char *text, const char *part)
{
    return text && strstr(text, part) != NULL;
}

/* What the engine host saw, behind the rig's host. */
typedef struct engine_log {
    unsigned sets, resets, commits, queries, events, capsules, releases;
    uint32_t last_capsule_output;
    uint32_t last_event;
    size_t last_payload_count;
} engine_log;

static int
observe_set(void *ctx, uint32_t input, uint8_t host_kind, const void *value)
{
    (void)input;
    (void)host_kind;
    (void)value;
    ++((engine_log *)ctx)->sets;
    return 1;
}

static int
observe_reset(void *ctx, uint32_t input)
{
    (void)input;
    ++((engine_log *)ctx)->resets;
    return 1;
}

static void
observe_commit(void *ctx)
{
    ++((engine_log *)ctx)->commits;
}

static int
query_sensor(void *ctx, uint32_t sensor, brain_value *result, float *confidence)
{
    (void)sensor;
    (void)confidence;
    ++((engine_log *)ctx)->queries;
    result->f[0] = 2.5f;
    return 1;
}

static void
emit_event(void *ctx, uint32_t event, uint8_t phase, const brain_value *payload,
           size_t count)
{
    engine_log *log = (engine_log *)ctx;
    (void)phase;
    (void)payload;
    ++log->events;
    log->last_event = event;
    log->last_payload_count = count;
}

static void
move_capsule_output(void *ctx, uint32_t output, const float velocity[3], float dt)
{
    engine_log *log = (engine_log *)ctx;
    (void)velocity;
    (void)dt;
    ++log->capsules;
    log->last_capsule_output = output;
}

static void
drag_released(void *ctx, uint32_t input, const brain_value *value, uint8_t commit)
{
    (void)input;
    (void)value;
    (void)commit;
    ++((engine_log *)ctx)->releases;
}

static brain_host
engine_host(engine_log *log, int observe)
{
    brain_host host;
    memset(&host, 0, sizeof(host));
    host.struct_size = sizeof(host);
    host.ctx = log;
    if (observe) {
        host.set_rig_input = observe_set;
        host.reset_rig_input = observe_reset;
        host.commit_rig_inputs = observe_commit;
    }
    host.query_sensor = query_sensor;
    host.emit_event = emit_event;
    host.move_capsule_output = move_capsule_output;
    host.drag_released = drag_released;
    return host;
}

static brain_value
float2(float x, float y)
{
    brain_value v;
    memset(&v, 0, sizeof(v));
    v.type = BRAIN_FLOAT2;
    v.f[0] = x;
    v.f[1] = y;
    return v;
}

/* Versions, the registry, open and the tables. */
static void
check_tables(brain_rig *rig, brain_rig *other, const brain_program *program,
             const brain_program *example)
{
    char *error = NULL;
    const uint8_t junk[16] = {1, 2, 3};
    uint32_t tx, joints, j, root = BRAIN_NONE;
    double kind_value = 0.25;

    CHECK(brain_rig_api_version() == BRAIN_RIG_C_API_VERSION);
    CHECK(brain_api_version() == BRAIN_C_API_VERSION);
    CHECK(brain_api_has("brain_rig_open") && brain_api_has("brain_rig_joint_angles_publish"));
    CHECK(brain_rig_rigexec_format() == brain_program_rigexec_format(program));
    CHECK(brain_rig_registry_abi() == brain_program_registry_abi(program));
    /* The registry is built (brain_rig_open did it, with the blend ops). */
    CHECK(brain_rig_init_registry(0, &error) == 1 && error == NULL);
    CHECK(brain_rig_init_registry(BRAIN_RIG_OPS_BLEND, &error) == 1 && error == NULL);

    CHECK(brain_rig_open(NULL, 0, &error) == NULL && error != NULL);
    brain_free_string(error);
    CHECK(brain_rig_open(junk, sizeof(junk), &error) == NULL &&
          contains(error, "rigexec"));
    brain_free_string(error);
    error = NULL;
    brain_rig_close(NULL);

    CHECK(brain_rig_host_input_count(rig) > 2);
    tx = brain_rig_find_host_input(rig, kTx);
    CHECK(tx != BRAIN_NONE && strcmp(brain_rig_host_input_name(rig, tx), kTx) == 0);
    CHECK(brain_rig_host_input_kind(rig, tx) == 0); /* double */
    CHECK(brain_rig_find_host_input(rig, "/nope") == BRAIN_NONE);
    CHECK(brain_rig_find_host_input(rig, NULL) == BRAIN_NONE);
    CHECK(brain_rig_host_input_name(rig, 100000) == NULL);
    CHECK(brain_rig_host_input_kind(rig, 100000) == 0xff);
    CHECK(brain_rig_host_input_count(NULL) == 0);
    CHECK(brain_rig_op_output_count(rig) == 2 && brain_rig_op_output_count(other) == 1);
    CHECK(strcmp(brain_rig_op_output_name(rig, 0), "roll") == 0);
    CHECK(strcmp(brain_rig_op_output_name(rig, 1), "movePosed") == 0);
    CHECK(brain_rig_op_output_name(rig, 2) == NULL);
    CHECK(brain_rig_find_op_output(rig, "movePosed") == 1);
    CHECK(brain_rig_find_op_output(rig, "nope") == BRAIN_NONE);

    /* The hash is the one the program was pinned to; the other rig's is
     * another table. */
    CHECK(brain_rig_table_hash(rig) == brain_program_rig_hash(program));
    CHECK(brain_rig_table_hash(other) != brain_rig_table_hash(rig));
    CHECK(brain_rig_table_hash(NULL) == 0);
    CHECK(brain_rig_check_program(rig, program, &error) == 1 && error == NULL);
    CHECK(brain_rig_check_program(other, program, &error) == 0 &&
          contains(error, "recompile"));
    brain_free_string(error);
    CHECK(brain_rig_check_program(rig, example, &error) == 0 && error != NULL);
    brain_free_string(error);
    CHECK(brain_rig_check_program(NULL, program, &error) == 0 && error != NULL);
    brain_free_string(error);
    CHECK(brain_rig_check_program(rig, NULL, &error) == 0 && error != NULL);
    brain_free_string(error);
    error = NULL;

    /* Joints: Root, Squash, Roll, Spin, in path order. */
    joints = brain_rig_joint_count(rig);
    CHECK(joints == 4);
    for (j = 0; j < joints; ++j) {
        const char *path = brain_rig_joint_path(rig, j);
        const uint32_t parent = brain_rig_joint_parent(rig, j);
        CHECK(path != NULL);
        if (path && strcmp(path, "/BallAsset/Rig/Joints/Root") == 0) {
            root = j;
            CHECK(parent == BRAIN_NONE);
        } else if (path) {
            const char *parent_path = brain_rig_joint_path(rig, parent);
            CHECK(parent_path != NULL &&
                  strncmp(path, parent_path, strlen(parent_path)) == 0 &&
                  path[strlen(parent_path)] == '/');
        }
    }
    CHECK(root == 0);
    CHECK(brain_rig_joint_path(rig, joints) == NULL);
    CHECK(brain_rig_joint_parent(rig, joints) == BRAIN_NONE);
    CHECK(brain_rig_joint_count(NULL) == 0);
    {
        float pose_f[4 * 16], rest_f[4 * 16];
        double pose_d[4 * 16], rest_d[4 * 16];
        int k, same = 1;
        CHECK(brain_rig_joint_pose_matrices_f(rig, pose_f, 4) == 4);
        CHECK(brain_rig_joint_pose_matrices_d(rig, pose_d, 4) == 4);
        CHECK(brain_rig_joint_rest_matrices_f(rig, rest_f, 4) == 4);
        CHECK(brain_rig_joint_rest_matrices_d(rig, rest_d, 4) == 4);
        for (k = 0; k < 4 * 16; ++k)
            same &= (double)pose_f[k] == pose_d[k] && (double)rest_f[k] == rest_d[k];
        CHECK(same);
        /* At rest after open: a rigid row-vector matrix ends 0, 0, 0, 1. */
        CHECK(pose_d[3] == 0.0 && pose_d[15] == 1.0);
        CHECK(brain_rig_joint_pose_matrices_d(rig, NULL, 4) == 4);
        CHECK(brain_rig_joint_pose_matrices_f(rig, pose_f, 0) == 4);
        CHECK(brain_rig_joint_rest_matrices_d(NULL, rest_d, 4) == 0);
        CHECK(brain_rig_joint_rest_matrices_f(NULL, rest_f, 4) == 0);
        CHECK(brain_rig_joint_pose_matrices_f(NULL, pose_f, 4) == 0);
    }

    /* Inputs outside a tick, refusals counted. */
    brain_rig_clear_errors(rig);
    CHECK(brain_rig_set_input(rig, tx, 0, &kind_value) == 1);
    CHECK(brain_rig_set_input(rig, 100000, 0, &kind_value) == 0);
    CHECK(brain_rig_set_input(rig, tx, 0, NULL) == 0);
    CHECK(brain_rig_failure_count(rig) == 2);
    CHECK(strlen(brain_rig_last_error(rig)) > 0);
    CHECK(brain_rig_reset_input(rig, tx) == 1);
    CHECK(brain_rig_reset_input(rig, 100000) == 0);
    CHECK(brain_rig_commit_count(rig) == 0);
    brain_rig_set_time_moved(rig, 1);
    brain_rig_commit_inputs(rig);
    brain_rig_set_time_moved(rig, 0);
    CHECK(brain_rig_commit_count(rig) == 1);
    brain_rig_clear_errors(rig);
    CHECK(brain_rig_failure_count(rig) == 0 && strcmp(brain_rig_last_error(rig), "") == 0);
    CHECK(brain_rig_set_input(NULL, tx, 0, &kind_value) == 0);
    CHECK(brain_rig_reset_input(NULL, tx) == 0);
    brain_rig_commit_inputs(NULL);
    brain_rig_set_time_moved(NULL, 1);
    brain_rig_clear_errors(NULL);
    CHECK(brain_rig_failure_count(NULL) == 0 && brain_rig_commit_count(NULL) == 0);
    CHECK(brain_rig_last_error(NULL) == NULL);

    CHECK(brain_rig_execute(rig, &error) == 1 && error == NULL);
    CHECK(brain_rig_is_valid(rig) == 1 && brain_rig_is_valid(NULL) == 0);
    CHECK(brain_rig_execute(NULL, &error) == 0 && error != NULL);
    brain_free_string(error);
    CHECK(brain_rig_windowed_operation_count(rig) == 0);
    CHECK(brain_rig_windowed_operation_count(NULL) == 0);
    brain_rig_push_history(rig); /* nothing to push */
    brain_rig_push_history(NULL);
}

/* The make_host path: a brain_create of the caller's own, the taps bound
 * and fed by hand, and the rollback resets. */
static void
check_host(brain_rig *rig, const brain_program *program)
{
    engine_log log;
    brain_host inner, host, small;
    brain_instance *brain;
    char *error = NULL;
    uint32_t refused = 99, fed, taps[8], k;
    brain_value values[8];
    const uint32_t move = brain_program_find_channel(program, "Move");
    const uint32_t tx = brain_rig_find_host_input(rig, kTx);
    brain_value v;
    uint8_t *saved;
    size_t saved_size;
    const uint64_t commits = brain_rig_commit_count(rig);

    memset(&log, 0, sizeof(log));
    inner = engine_host(&log, 1);
    memset(&host, 0, sizeof(host));
    host.struct_size = sizeof(host);
    CHECK(brain_rig_make_host(rig, &inner, &host) == 1);
    CHECK(host.ctx == (void *)rig && host.set_rig_input && host.drag_released &&
          host.move_capsule_output);
    memset(&small, 0, sizeof(small));
    CHECK(brain_rig_make_host(rig, &inner, &small) == 0); /* struct_size 0 */
    CHECK(brain_rig_make_host(NULL, &inner, &host) == 0);
    CHECK(brain_rig_make_host(rig, &inner, NULL) == 0);
    brain = brain_create(program, &host, brain_program_seed(program), &error);
    CHECK(brain != NULL && error == NULL);
    if (!brain)
        return;

    CHECK(brain_rig_tap_binding_count(NULL) == 0);
    CHECK(brain_rig_bind_taps(rig, program, &error) == 1 && error == NULL);
    CHECK(brain_rig_tap_binding_count(rig) == 2);
    CHECK(brain_rig_bind_taps(rig, NULL, &error) == 0 && error != NULL);
    brain_free_string(error);
    CHECK(brain_rig_bind_taps(NULL, program, &error) == 0 && error != NULL);
    brain_free_string(error);
    error = NULL;

    /* Taps: one value each (roll is a double, movePosed a matrix). */
    fed = brain_rig_feed_taps(rig, brain, &refused);
    CHECK(fed == 2 && refused == 0);
    CHECK(brain_rig_read_taps(rig, taps, values, 8) == 2);
    CHECK(taps[0] == 0 && values[0].type == BRAIN_FLOAT3);
    CHECK(taps[1] == 1 && values[1].type == BRAIN_FLOAT);
    CHECK(brain_rig_read_taps(rig, NULL, NULL, 0) == 2);
    CHECK(brain_rig_feed_taps(NULL, brain, &refused) == 0 && refused == 0);
    CHECK(brain_rig_feed_taps(rig, NULL, NULL) == 0);
    CHECK(brain_rig_read_taps(NULL, taps, values, 8) == 0);

    /* Ticks through the made host write the rig, which the observer and
     * the counters see. */
    for (k = 1; k <= 5; ++k) {
        v = float2(0.5f * (float)k, 0.25f);
        CHECK(brain_push_input(brain, move, &v));
        brain_tick(brain);
        CHECK(brain_rig_execute(rig, NULL) == 1);
        brain_rig_feed_taps(rig, brain, NULL);
    }
    CHECK(brain_rig_commit_count(rig) == commits + 5 &&
          brain_rig_failure_count(rig) == 0);
    CHECK(log.commits == 5 && log.sets >= 10);
    CHECK(log.capsules == 5 && log.last_capsule_output ==
                                   brain_program_find_output(program, "Capsule"));
    /* The Root joint follows tx, which the brain set to 2.5. */
    {
        double pose[4 * 16];
        CHECK(brain_get_last_rig_write(brain, tx, &v) && v.f[0] == 2.5f);
        brain_rig_joint_pose_matrices_d(rig, pose, 4);
        CHECK(fabs(pose[12] - 2.5) < 1e-5);
    }

    /* A drag on an input no output writes, then a rollback past it: the
     * reset is queued, and applying it before the next tick resets it. */
    saved = (uint8_t *)malloc(brain_snapshot_max_size(brain, 1));
    saved_size = brain_snapshot(brain, saved, brain_snapshot_max_size(brain, 1));
    CHECK(saved_size > 0);
    {
        uint32_t spare = BRAIN_NONE;
        const uint32_t ty = brain_rig_find_host_input(rig, "/BallAsset/Rig/Controls/Move.avars:ty");
        for (k = 0; k < brain_rig_host_input_count(rig) && spare == BRAIN_NONE; ++k)
            if (k != tx && k != ty && brain_rig_host_input_kind(rig, k) == 0)
                spare = k;
        CHECK(spare != BRAIN_NONE);
        memset(&v, 0, sizeof(v));
        v.type = BRAIN_FLOAT;
        v.f[0] = 0.5f;
        CHECK(brain_push_drag(brain, spare, &v, 1));
        brain_tick(brain);
        CHECK(brain_restore(brain, saved, saved_size));
        CHECK(brain_pending_rig_resets(brain, NULL, 0) == 1);
        log.resets = 0;
        CHECK(brain_rig_apply_pending_resets(rig, brain) == 1);
        CHECK(brain_rig_commit_count(rig) == commits + 7);
        CHECK(brain_rig_apply_pending_resets(NULL, brain) == 0);
        CHECK(brain_rig_apply_pending_resets(rig, NULL) == 0);
    }
    free(saved);
    brain_destroy(brain);
}

/* The driver and the joint angles. */
static void
check_driver(brain_rig *rig, brain_rig *other, const brain_program *program,
             const brain_program *example)
{
    engine_log log;
    brain_host host, zero;
    brain_rig_driver *driver;
    brain_rig_joint_angles *angles;
    brain_joint_loop *loop;
    brain_instance *brain;
    char *error = NULL;
    uint32_t tick;
    double out[3] = {9, 9, 9};
    const uint32_t move = brain_program_find_channel(program, "Move");
    const uint32_t tx = brain_rig_find_host_input(rig, kTx);

    memset(&log, 0, sizeof(log));
    host = engine_host(&log, 0);
    memset(&zero, 0, sizeof(zero));

    CHECK(brain_rig_driver_create(other, program, &host, 0, &error) == NULL &&
          contains(error, "recompile"));
    brain_free_string(error);
    CHECK(brain_rig_driver_create(rig, example, &host, 0, &error) == NULL && error);
    brain_free_string(error);
    CHECK(brain_rig_driver_create(rig, program, &zero, 0, &error) == NULL &&
          contains(error, "struct_size"));
    brain_free_string(error);
    CHECK(brain_rig_driver_create(NULL, program, &host, 0, &error) == NULL && error);
    brain_free_string(error);
    error = NULL;

    driver = brain_rig_driver_create(rig, program, &host, brain_program_seed(program),
                                     &error);
    CHECK(driver != NULL && error == NULL);
    if (!driver)
        return;
    brain = brain_rig_driver_brain(driver);
    CHECK(brain != NULL && brain_rig_driver_brain(NULL) == NULL);
    CHECK(brain_rig_driver_evaluate(driver, &error) == 1 && error == NULL);
    CHECK(brain_rig_driver_taps_fed(driver) == 2);
    CHECK(brain_rig_driver_taps_fed(NULL) == 0);
    CHECK(brain_rig_driver_step(NULL, &error) == 0 && error);
    brain_free_string(error);
    CHECK(brain_rig_driver_evaluate(NULL, &error) == 0 && error);
    brain_free_string(error);
    error = NULL;

    /* Joint angles of the program's bridge. */
    CHECK(brain_rig_joint_angles_create(rig, program, 1, &error) == NULL && error);
    brain_free_string(error);
    CHECK(brain_rig_joint_angles_create(NULL, program, 0, &error) == NULL && error);
    brain_free_string(error);
    error = NULL;
    angles = brain_rig_joint_angles_create(rig, program, 0, &error);
    CHECK(angles != NULL && error == NULL);
    loop = brain_joint_loop_create(program, 0, NULL);
    CHECK(loop != NULL);
    CHECK(brain_rig_joint_angles_count(angles) == 3);
    CHECK(brain_rig_joint_angles_count(NULL) == 0);
    /* Nothing written to tx yet: the RigInput joint has no target. */
    CHECK(brain_rig_joint_angles_read(angles, rig, brain, out, 3) == 0 && out[0] == 9);
    CHECK(brain_rig_joint_angles_publish(angles, rig, brain, loop) == 0);

    for (tick = 1; tick <= 20; ++tick) {
        const brain_value v = float2(0.05f * (float)tick, 0.0f);
        CHECK(brain_push_input(brain, move, &v));
        CHECK(brain_rig_driver_step(driver, &error) == 1 && error == NULL);
        CHECK(brain_rig_driver_taps_fed(driver) == 2);
    }
    CHECK(log.capsules == 20 && log.queries >= 9);
    CHECK(brain_rig_failure_count(rig) == 0);
    /* tx is 1.0 now: the ball rolled one radian about -z. */
    CHECK(brain_rig_joint_angles_read(angles, rig, brain, out, 3) == 1);
    CHECK(fabs(out[0] + 1.0) < 1e-4);     /* the Roll joint's hinge */
    CHECK(fabs(out[1] + 57.2957795) < 1e-2); /* roll, in the rig's degrees */
    CHECK(out[2] == 1.0);                 /* what the brain wrote to tx */
    CHECK(brain_rig_joint_angles_read(angles, rig, brain, out, 2) == 0);
    CHECK(brain_rig_joint_angles_read(NULL, rig, brain, out, 3) == 0);
    CHECK(brain_rig_joint_angles_read(angles, NULL, brain, out, 3) == 0);
    CHECK(brain_rig_joint_angles_publish(angles, rig, brain, loop) == 1);
    CHECK(brain_rig_joint_angles_publish(angles, rig, brain, NULL) == 0);
    {
        brain_value w;
        CHECK(brain_get_last_rig_write(brain, tx, &w) && w.f[0] == 1.0f);
    }
    brain_rig_joint_angles_destroy(angles);
    brain_rig_joint_angles_destroy(NULL);
    brain_joint_loop_destroy(loop);
    brain_rig_driver_destroy(driver);
    brain_rig_driver_destroy(NULL);
}

int
main(int argc, char **argv)
{
    uint8_t *rig_bytes, *other_bytes, *brain_bytes, *example_bytes;
    size_t rig_size, other_size, brain_size, example_size;
    brain_rig *rig, *other;
    brain_program *program, *example;
    char *error = NULL;

    if (argc != 2) {
        printf("usage: brainE2ERigCApi <fixture dir>\n");
        return 2;
    }
    rig_bytes = read_file(argv[1], "ball.rigexec", &rig_size);
    other_bytes = read_file(argv[1], "ball_one.rigexec", &other_size);
    brain_bytes = read_file(argv[1], "ball.brainexec", &brain_size);
    example_bytes = read_file(argv[1], "example.brainexec", &example_size);
    if (!rig_bytes || !other_bytes || !brain_bytes || !example_bytes)
        return 1;
    rig = brain_rig_open(rig_bytes, rig_size, &error);
    if (error)
        printf("brain_rig_open: %s\n", error);
    other = brain_rig_open(other_bytes, other_size, NULL);
    program = brain_load(brain_bytes, brain_size, NULL);
    example = brain_load(example_bytes, example_size, NULL);
    free(rig_bytes);
    free(other_bytes);
    free(brain_bytes);
    free(example_bytes);
    CHECK(rig && other && program && example);
    if (rig && other && program && example) {
        check_tables(rig, other, program, example);
        check_host(rig, program);
        check_driver(rig, other, program, example);
    }
    brain_program_free(example);
    brain_program_free(program);
    brain_rig_close(other);
    brain_rig_close(rig);
    if (failures) {
        printf("brainE2ERigCApi: %d check(s) FAILED\n", failures);
        return 1;
    }
    printf("brainE2ERigCApi: ok\n");
    return 0;
}
