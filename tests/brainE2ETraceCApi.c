/* The trace API from C99: records the example brain (its .brainexec is the
 * first argument) through brain_trace_c.h, saves the ring to memory and to
 * a file, streams it, reads it back, verifies it, resumes into a second
 * instance, and diffs two recordings. The second argument is a directory
 * for the files. Returns non-zero when a check fails. */
#include "brain_trace_c.h"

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

static uint8_t *
read_file(const char *path, size_t *size)
{
    FILE *file = fopen(path, "rb");
    uint8_t *bytes = NULL;
    long length = 0;
    *size = 0;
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

/* The example's inputs of tick `tick`; `bias` changes the run. */
static void
feed(brain_instance *brain, const brain_program *program, uint32_t tick,
     float bias)
{
    brain_value v;
    const int contact = !(tick >= 6 && tick <= 15);
    memset(&v, 0, sizeof(v));
    v.type = BRAIN_FLOAT2;
    v.f[0] = 1.0f + bias;
    brain_push_input(brain, brain_program_find_channel(program, "Move"), &v);
    if (tick == 5) {
        memset(&v, 0, sizeof(v));
        v.type = BRAIN_EVENT;
        v.i = 1;
        brain_push_input(brain, brain_program_find_channel(program, "Jump"), &v);
    }
    memset(&v, 0, sizeof(v));
    v.type = BRAIN_BOOL;
    v.i = contact;
    brain_feed_tap(brain, 0, &v);
    brain_feed_tap(brain, 1, &v);
}

static uint8_t *
snapshot(const brain_instance *brain, size_t *size)
{
    uint8_t *bytes;
    *size = brain_snapshot(brain, NULL, 0);
    bytes = (uint8_t *)malloc(*size ? *size : 1);
    brain_snapshot(brain, bytes, *size);
    return bytes;
}

/* Records `ticks` ticks of a traced instance; returns the saved ring and
 * the snapshot of tick 50. */
static uint8_t *
record(const brain_program *program, float bias, uint32_t ticks, size_t *size,
       uint8_t **at50, size_t *at50_size, const char *stream_path)
{
    brain_instance *brain;
    brain_trace *trace;
    brain_trace_options options;
    char *error = NULL;
    uint8_t *bytes = NULL;
    uint32_t tick;

    *size = 0;
    brain = brain_create_traced(program, NULL, 42, &error);
    CHECK(brain != NULL && error == NULL);
    if (!brain)
        return NULL;
    memset(&options, 0, sizeof(options));
    options.struct_size = sizeof(options);
    options.keyframe_interval = 7;
    options.ring_bytes = 1u << 20;
    options.embed_program = 1;
    trace = brain_trace_attach(brain, &options, &error);
    CHECK(trace != NULL && error == NULL);
    if (!trace) {
        brain_free_string(error);
        brain_destroy(brain);
        return NULL;
    }
    CHECK(brain_trace_attach(brain, &options, &error) == NULL && error != NULL);
    brain_free_string(error);
    error = NULL;
    CHECK(brain_set_recording(brain, 1) == 0); /* the trace's while attached */
    if (stream_path)
        CHECK(brain_trace_stream_start(trace, stream_path, &error) == 1);
    for (tick = 1; tick <= ticks; ++tick) {
        feed(brain, program, tick, bias);
        brain_tick(brain);
        brain_trace_capture(trace);
        if (tick == 50) {
            *at50 = snapshot(brain, at50_size);
            brain_trace_request_keyframe(trace);
        }
        if (stream_path && tick % 20 == 0)
            CHECK(brain_trace_stream_drain(trace, &error) == 1);
    }
    if (stream_path) {
        CHECK(brain_trace_stream_finish(trace, &error) == 1);
        CHECK(brain_trace_stream_finish(trace, &error) == 0 && error != NULL);
        brain_free_string(error);
        error = NULL;
    }
    /* A rollback of zero ticks: a restore to the last capture's state. */
    {
        size_t now_size;
        uint8_t *now = snapshot(brain, &now_size);
        CHECK(brain_restore(brain, now, now_size) == 1);
        brain_trace_note_restore(trace);
        free(now);
    }
    CHECK(brain_trace_ring_frame_count(trace) > 0);
    CHECK(brain_trace_ring_first_tick(trace) <= 1);
    CHECK(brain_trace_ring_last_tick(trace) == ticks);
    *size = brain_trace_save_ring_bytes(trace, NULL, 0);
    CHECK(*size > 0);
    bytes = (uint8_t *)malloc(*size);
    CHECK(brain_trace_save_ring_bytes(trace, bytes, *size - 1) == *size);
    CHECK(brain_trace_save_ring_bytes(trace, bytes, *size) == *size);
    brain_trace_detach(trace);
    CHECK(brain_set_recording(brain, 1) == 1); /* its own again */
    brain_destroy(brain);
    return bytes;
}

int
main(int argc, char **argv)
{
    uint8_t *program_bytes, *ring, *other_ring, *at50 = NULL, *other50 = NULL;
    uint8_t *file_bytes, *stream_bytes;
    size_t program_size, ring_size, other_size, at50_size = 0, other50_size = 0;
    size_t file_size, stream_size, resumed_size;
    char ring_path[4096], stream_path[4096];
    brain_program *program;
    brain_trace_reader *reader, *other, *from_file, *from_stream;
    brain_instance *resumed, *plain;
    char *error = NULL;
    uint64_t tick = 0;
    uint8_t *resumed_snapshot;

    if (argc != 3 || strlen(argv[2]) > 4000) {
        printf("usage: brainE2ETraceCApi <example.brainexec> <scratch dir>\n");
        return 2;
    }
    strcpy(ring_path, argv[2]);
    strcat(ring_path, "/capi_ring.braintrace");
    strcpy(stream_path, argv[2]);
    strcat(stream_path, "/capi_stream.braintrace");
    program_bytes = read_file(argv[1], &program_size);
    program = program_bytes ? brain_load(program_bytes, program_size, NULL) : NULL;
    free(program_bytes);
    CHECK(program != NULL);
    if (!program)
        return 1;

    CHECK(brain_api_has("brain_trace_verify") && brain_api_has("brain_create_traced"));
    ring = record(program, 0.0f, 120, &ring_size, &at50, &at50_size, stream_path);
    other_ring = record(program, 0.25f, 120, &other_size, &other50, &other50_size, NULL);
    CHECK(ring != NULL && other_ring != NULL && at50 != NULL);

    reader = brain_trace_open(ring, ring_size, program, &error);
    CHECK(reader != NULL && error == NULL);
    other = brain_trace_open(other_ring, other_size, NULL, &error); /* embedded */
    CHECK(other != NULL && error == NULL);
    CHECK(brain_trace_open(NULL, 0, program, &error) == NULL && error != NULL);
    brain_free_string(error);
    error = NULL;
    CHECK(brain_trace_first_tick(reader) <= 1 && brain_trace_last_tick(reader) == 120);
    CHECK(brain_trace_frame_count(reader) >= 120);

    /* The determinism check, with the reader's program and with this one. */
    CHECK(brain_trace_verify(reader, NULL, &tick, &error) == 1 && error == NULL);
    CHECK(brain_trace_verify(other, program, &tick, &error) == 1 && error == NULL);
    /* Two runs of other inputs differ from the first tick the bias shows. */
    CHECK(brain_trace_diff(reader, reader, &tick, &error) == 1);
    CHECK(brain_trace_diff(reader, other, &tick, &error) == 0 && error != NULL);
    CHECK(tick >= 1 && tick <= 2);
    brain_free_string(error);
    error = NULL;

    /* Resume at tick 50 into a fresh traced instance and into a plain one:
     * both are in the recorded state. */
    resumed = brain_create_traced(program, NULL, 42, NULL);
    plain = brain_create(program, NULL, 42, NULL);
    CHECK(brain_trace_resume(reader, 50, resumed, &error) == 1 && error == NULL);
    CHECK(brain_trace_resume(reader, 50, plain, &error) == 1 && error == NULL);
    CHECK(brain_tick_count(resumed) == 50);
    resumed_snapshot = snapshot(resumed, &resumed_size);
    CHECK(resumed_size == at50_size && memcmp(resumed_snapshot, at50, at50_size) == 0);
    free(resumed_snapshot);
    resumed_snapshot = snapshot(plain, &resumed_size);
    CHECK(resumed_size == at50_size && memcmp(resumed_snapshot, at50, at50_size) == 0);
    free(resumed_snapshot);
    CHECK(brain_trace_resume(reader, 50, NULL, &error) == 0 && error != NULL);
    brain_free_string(error);
    error = NULL;

    /* The ring saved to a file, and the stream, read back and verified. */
    {
        brain_instance *again = brain_create_traced(program, NULL, 42, NULL);
        brain_trace *trace = brain_trace_attach(again, NULL, NULL);
        uint32_t t;
        CHECK(trace != NULL);
        for (t = 1; t <= 30; ++t) {
            feed(again, program, t, 0.0f);
            brain_tick(again);
            brain_trace_capture(trace);
        }
        CHECK(brain_trace_save_ring(trace, ring_path, &error) == 1 && error == NULL);
        CHECK(brain_trace_save_ring(trace, NULL, &error) == 0 && error != NULL);
        brain_free_string(error);
        error = NULL;
        CHECK(brain_trace_stream_drain(trace, &error) == 0 && error != NULL);
        brain_free_string(error);
        error = NULL;
        brain_trace_detach(trace);
        brain_destroy(again);
    }
    file_bytes = read_file(ring_path, &file_size);
    from_file = file_bytes ? brain_trace_open(file_bytes, file_size, program, NULL) : NULL;
    CHECK(from_file != NULL && brain_trace_last_tick(from_file) == 30);
    CHECK(brain_trace_verify(from_file, program, NULL, NULL) == 1);
    stream_bytes = read_file(stream_path, &stream_size);
    from_stream = stream_bytes ? brain_trace_open(stream_bytes, stream_size, program, NULL)
                               : NULL;
    CHECK(from_stream != NULL && brain_trace_last_tick(from_stream) == 120);
    CHECK(brain_trace_verify(from_stream, program, NULL, NULL) == 1);

    /* NULL everywhere. */
    CHECK(brain_trace_attach(plain, NULL, &error) == NULL && error != NULL);
    brain_free_string(error);
    error = NULL;
    CHECK(brain_trace_attach(NULL, NULL, NULL) == NULL);
    CHECK(brain_create_traced(NULL, NULL, 0, NULL) == NULL);
    brain_trace_detach(NULL);
    brain_trace_capture(NULL);
    brain_trace_note_restore(NULL);
    brain_trace_request_keyframe(NULL);
    CHECK(brain_trace_ring_frame_count(NULL) == 0);
    CHECK(brain_trace_ring_first_tick(NULL) == 0 && brain_trace_ring_last_tick(NULL) == 0);
    CHECK(brain_trace_save_ring_bytes(NULL, NULL, 0) == 0);
    CHECK(brain_trace_stream_start(NULL, stream_path, NULL) == 0);
    CHECK(brain_trace_stream_drain(NULL, NULL) == 0);
    CHECK(brain_trace_stream_finish(NULL, NULL) == 0);
    CHECK(brain_trace_first_tick(NULL) == 0 && brain_trace_last_tick(NULL) == 0);
    CHECK(brain_trace_frame_count(NULL) == 0);
    CHECK(brain_trace_verify(NULL, program, NULL, NULL) == 0);
    CHECK(brain_trace_diff(NULL, reader, NULL, NULL) == 0);
    brain_trace_close(NULL);
    CHECK(sizeof(brain_trace_options) == 32);

    brain_trace_close(from_stream);
    brain_trace_close(from_file);
    brain_trace_close(other);
    brain_trace_close(reader);
    brain_destroy(plain);
    brain_destroy(resumed);
    free(stream_bytes);
    free(file_bytes);
    free(other50);
    free(at50);
    free(other_ring);
    free(ring);
    brain_program_free(program);
    if (failures) {
        printf("brainE2ETraceCApi: %d check(s) FAILED\n", failures);
        return 1;
    }
    printf("brainE2ETraceCApi: ok\n");
    return 0;
}
