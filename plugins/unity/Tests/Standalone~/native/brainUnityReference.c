/* The shared script (script.h) through brain_c and brain_rig_c, as the
 * Unity plugin drives them, written as a record (record.h):
 *
 *     brainUnityReference <ball.rigexec> <ball.brainexec> <out.txt>
 *     brainUnityReference --layout    (sizeof / offsetof of brain_c.h's structs)
 *
 * The C# tests run the same script through P/Invoke and compare their
 * record with this one byte for byte. C99, test-only. */
#include "brain_rig_c.h"

#include "record.h"
#include "script.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct engine {
    record_log log;
    uint32_t queries;
} engine;

static int BRAIN_C_CALL
query_sensor(void *ctx, uint32_t sensor, brain_value *result, float *confidence)
{
    engine *e = (engine *)ctx;
    float value = 0.0f;
    const int answered = script_sensor_answer(++e->queries, &value);
    record_sensor(&e->log, sensor, answered);
    if (!answered)
        return 0;
    result->f[0] = value;
    *confidence = SCRIPT_SENSOR_CONFIDENCE;
    return 1;
}

static void BRAIN_C_CALL
emit_event(void *ctx, uint32_t event, uint8_t phase, const brain_value *payload,
           size_t count)
{
    engine *e = (engine *)ctx;
    uint8_t types[64];
    int32_t is[64];
    float fs[64 * 4];
    size_t k;
    if (count > 64)
        count = 64;
    for (k = 0; k < count; ++k) {
        types[k] = payload[k].type;
        is[k] = payload[k].i;
        memcpy(&fs[k * 4], payload[k].f, sizeof(payload[k].f));
    }
    record_event(&e->log, event, phase, count, types, is, fs);
}

static void BRAIN_C_CALL
move_capsule(void *ctx, const float velocity[3], float dt)
{
    record_move(&((engine *)ctx)->log, velocity, dt);
}

static uint8_t *
read_file(const char *path, size_t *size)
{
    FILE *file = fopen(path, "rb");
    uint8_t *bytes = NULL;
    long length;
    if (!file)
        return NULL;
    if (fseek(file, 0, SEEK_END) == 0 && (length = ftell(file)) > 0 &&
        fseek(file, 0, SEEK_SET) == 0) {
        bytes = (uint8_t *)malloc((size_t)length);
        if (bytes && fread(bytes, 1, (size_t)length, file) != (size_t)length) {
            free(bytes);
            bytes = NULL;
        }
        *size = (size_t)length;
    }
    fclose(file);
    return bytes;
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

int
main(int argc, char **argv)
{
    size_t rig_size = 0, brain_size = 0;
    uint8_t *rig_bytes, *brain_bytes;
    brain_rig *rig;
    brain_program *program;
    brain_instance *brain;
    brain_host inner, host;
    engine e;
    char *error = NULL;
    FILE *out;
    uint32_t ch_move, player, ai, tx, joint_count;
    uint64_t tick;
    float *joints;
    uint8_t *snapshot = NULL;
    size_t snapshot_cap = 0;

    if (argc == 2 && strcmp(argv[1], "--layout") == 0) {
        /* What the C compiler makes of brain_c.h, for the C# layout test. */
        printf("sizeof_brain_value %u\n", (unsigned)sizeof(brain_value));
        printf("offsetof_type %u\n", (unsigned)offsetof(brain_value, type));
        printf("offsetof_i %u\n", (unsigned)offsetof(brain_value, i));
        printf("offsetof_f %u\n", (unsigned)offsetof(brain_value, f));
        printf("sizeof_brain_host %u\n", (unsigned)sizeof(brain_host));
        printf("offsetof_ctx %u\n", (unsigned)offsetof(brain_host, ctx));
        printf("offsetof_query_sensor %u\n", (unsigned)offsetof(brain_host, query_sensor));
        printf("offsetof_move_capsule %u\n", (unsigned)offsetof(brain_host, move_capsule));
        return 0;
    }
    if (argc != 4) {
        printf("usage: brainUnityReference <ball.rigexec> <ball.brainexec> "
               "<out.txt>\n");
        return 2;
    }
    rig_bytes = read_file(argv[1], &rig_size);
    brain_bytes = read_file(argv[2], &brain_size);
    if (!rig_bytes || !brain_bytes) {
        printf("cannot read the fixtures\n");
        return 1;
    }
    rig = brain_rig_open(rig_bytes, rig_size, &error);
    if (!rig) {
        printf("brain_rig_open: %s\n", error ? error : "?");
        return 1;
    }
    program = brain_load(brain_bytes, brain_size, &error);
    if (!program || !brain_rig_check_program(rig, program, &error) ||
        !brain_rig_bind_taps(rig, brain_bytes, brain_size, &error)) {
        printf("program: %s\n", error ? error : "?");
        return 1;
    }

    memset(&e, 0, sizeof(e));
    memset(&inner, 0, sizeof(inner));
    inner.struct_size = sizeof(inner);
    inner.ctx = &e;
    inner.query_sensor = query_sensor;
    inner.emit_event = emit_event;
    inner.move_capsule = move_capsule;
    memset(&host, 0, sizeof(host));
    host.struct_size = sizeof(host);
    if (!brain_rig_make_host(rig, &inner, &host)) {
        printf("brain_rig_make_host failed\n");
        return 1;
    }
    brain = brain_create(program, &host, brain_program_seed(program), &error);
    if (!brain) {
        printf("brain_create: %s\n", error ? error : "?");
        return 1;
    }
    ch_move = brain_program_find_channel(program, "Move");
    player = brain_program_find_source(program, "Player");
    ai = brain_program_find_source(program, "Ai");
    tx = brain_rig_find_host_input(rig, "/BallAsset/Rig/Controls/Move.avars:tx");
    joint_count = brain_rig_joint_count(rig);
    joints = (float *)malloc((size_t)joint_count * 16 * sizeof(float) + 1);

    brain_rig_feed_taps(rig, brain, NULL);

    out = fopen(argv[3], "wb");
    if (!out || !joints)
        return 1;
    for (tick = 1; tick <= SCRIPT_LAST_TICK; ++tick) {
        float m[2];
        size_t need;
        if (tick == SCRIPT_AI_OFF_TICK)
            brain_set_source_enabled(brain, ai, 0);
        if (tick == SCRIPT_AI_ON_TICK)
            brain_set_source_enabled(brain, ai, 1);
        if (script_player_move(tick, m)) {
            const brain_value v = float2(m[0], m[1]);
            brain_push_input_from(brain, ch_move, player, &v);
        }
        if (script_ai_move(tick, m)) {
            const brain_value v = float2(m[0], m[1]);
            brain_push_input_from(brain, ch_move, ai, &v);
        }
        if (tick >= SCRIPT_DRAG_FIRST && tick <= SCRIPT_DRAG_LAST) {
            brain_value v;
            memset(&v, 0, sizeof(v));
            v.type = BRAIN_FLOAT;
            v.f[0] = SCRIPT_DRAG_VALUE;
            brain_push_drag(brain, tx, &v, 1);
        }
        if (tick == SCRIPT_DRAG_LAST + 1)
            brain_push_drag(brain, tx, NULL, 0);

        e.log.size = 0;
        e.log.text[0] = '\0';
        brain_tick(brain);
        if (brain_rig_failure_count(rig) != 0) {
            printf("rig write refused: %s\n", brain_rig_last_error(rig));
            return 1;
        }
        if (!brain_rig_execute(rig, &error)) {
            printf("execute: %s\n", error ? error : "?");
            return 1;
        }
        brain_rig_feed_taps(rig, brain, NULL);

        need = brain_snapshot(brain, NULL, 0);
        if (need > snapshot_cap) {
            free(snapshot);
            snapshot = (uint8_t *)malloc(need);
            snapshot_cap = snapshot ? need : 0;
        }
        if (!snapshot || brain_snapshot(brain, snapshot, snapshot_cap) != need)
            return 1;
        brain_rig_joint_pose_matrices_f(rig, joints, joint_count);
        fprintf(out, "tick %llu\n", (unsigned long long)tick);
        record_hex(out, "snap", snapshot, need);
        record_hex(out, "joints", joints, (size_t)joint_count * 16 * sizeof(float));
        fputs(e.log.text, out);
        fputs("end\n", out);
    }
    fclose(out);
    brain_destroy(brain);
    brain_program_free(program);
    brain_rig_close(rig);
    free(snapshot);
    free(joints);
    free(rig_bytes);
    free(brain_bytes);
    printf("ran %u ticks\n", (unsigned)SCRIPT_LAST_TICK);
    return 0;
}
