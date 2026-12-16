#ifndef USDBRAIN_CAPI_BRAIN_TRACE_C_H
#define USDBRAIN_CAPI_BRAIN_TRACE_C_H

/* brain_trace_c: debugger recordings (.braintrace, docs/trace.md) from C,
 * over brainTrace's TraceHost, TraceRecorder and TraceReader. In the same
 * libraries as brain_c.h (brain_c, brain_c_static, brain_rig_c and its
 * static twin), with brain_c.h's conventions: BRAIN_C_CALL, NULL
 * tolerance, no C++ exception across, `char **error` set to a message
 * freed with brain_free_string, explicit struct sizes. Its functions are
 * part of BRAIN_C_API_VERSION 2 and brain_api_has answers for them.
 *
 * Recording. A brain cannot change its host after it is created, so an
 * instance that may be recorded is made with brain_create_traced: its
 * host is wrapped in a TraceHost, which only forwards while no trace is
 * attached. brain_trace_attach starts recording it into a rewind ring;
 * after each brain_tick the host calls brain_trace_capture, which
 * allocates nothing once warm. Saving the ring and streaming are off the
 * tick path: they allocate and do I/O.
 *
 * Threads: a brain_trace is used on its instance's thread. A
 * brain_trace_reader may be read from several threads at once once open.
 */

#include "brain_c.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct brain_trace brain_trace;
typedef struct brain_trace_reader brain_trace_reader;

/* What brain_trace_attach takes. struct_size is sizeof(brain_trace_options);
 * a member past it takes its default. keyframe_interval: a keyframe every
 * this many ticks (default 60; at least 1). ring_bytes: the rewind
 * buffer's size (default 8 MiB). ring_seconds: above 0, the ring also
 * keeps no more than about this many seconds (0: as much as ring_bytes
 * holds). embed_program: non-zero writes the program's .brainexec bytes
 * into saved files, so they open without it. 32 bytes: struct_size at 0,
 * keyframe_interval at 4, ring_bytes at 8, ring_seconds at 16,
 * embed_program at 24. */
typedef struct brain_trace_options {
    uint32_t struct_size;
    uint32_t keyframe_interval;
    uint64_t ring_bytes;
    double ring_seconds;
    int32_t embed_program;
} brain_trace_options;

#if defined(__cplusplus)
static_assert(sizeof(brain_trace_options) == 32, "brain_trace_options is 32 bytes");
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(brain_trace_options) == 32, "brain_trace_options is 32 bytes");
#endif

/* brain_create with the host wrapped for recording. The instance behaves
 * exactly as one brain_create makes while no trace is attached (one more
 * indirect call per host call). */
BRAIN_C_API brain_instance *BRAIN_C_CALL brain_create_traced(
    const brain_program *program, const brain_host *host, uint64_t seed,
    char **error);

/* Starts recording `brain` (made with brain_create_traced) with `options`
 * (NULL: the defaults) and captures its current state as the first
 * keyframe; allocates the ring. NULL with *error for an instance not made
 * with brain_create_traced, one that already has a trace, a failed
 * instance, or options out of range. While attached, the instance's
 * recording is the trace's (brain_set_recording returns 0).
 * brain_trace_detach stops recording and frees the trace; detach before
 * brain_destroy. */
BRAIN_C_API brain_trace *BRAIN_C_CALL brain_trace_attach(
    brain_instance *brain, const brain_trace_options *options, char **error);
BRAIN_C_API void BRAIN_C_CALL brain_trace_detach(brain_trace *trace);
/* After each brain_tick: captures the frame of the tick that ran. Does
 * nothing for a failed instance. */
BRAIN_C_API void BRAIN_C_CALL brain_trace_capture(brain_trace *trace);
/* After a brain_restore to the state of the last capture (a rollback of
 * zero ticks, which the tick number does not show); a restore to an
 * earlier tick is noticed without it. */
BRAIN_C_API void BRAIN_C_CALL brain_trace_note_restore(brain_trace *trace);
/* Makes the next captured frame a keyframe. */
BRAIN_C_API void BRAIN_C_CALL brain_trace_request_keyframe(brain_trace *trace);
/* The ring: frames held, and the ticks of the first and last (0 when
 * empty or for NULL). */
BRAIN_C_API uint64_t BRAIN_C_CALL brain_trace_ring_frame_count(
    const brain_trace *trace);
BRAIN_C_API uint64_t BRAIN_C_CALL brain_trace_ring_first_tick(
    const brain_trace *trace);
BRAIN_C_API uint64_t BRAIN_C_CALL brain_trace_ring_last_tick(
    const brain_trace *trace);

/* Off the tick path. brain_trace_save_ring writes the ring as a complete
 * .braintrace file at `path` (UTF-8); 1, or 0 with *error.
 * brain_trace_save_ring_bytes encodes it in memory and returns the size
 * needed, writing only when cap is enough (as brain_snapshot does); 0 on
 * failure. A stream writes the recording as it goes:
 * brain_trace_stream_start writes the header and opens the file,
 * brain_trace_stream_drain writes every completed keyframe group,
 * brain_trace_stream_finish writes the rest and the index and closes it. */
BRAIN_C_API int BRAIN_C_CALL brain_trace_save_ring(const brain_trace *trace,
                                                   const char *path,
                                                   char **error);
BRAIN_C_API size_t BRAIN_C_CALL brain_trace_save_ring_bytes(
    const brain_trace *trace, uint8_t *out, size_t cap);
BRAIN_C_API int BRAIN_C_CALL brain_trace_stream_start(brain_trace *trace,
                                                      const char *path,
                                                      char **error);
BRAIN_C_API int BRAIN_C_CALL brain_trace_stream_drain(brain_trace *trace,
                                                      char **error);
BRAIN_C_API int BRAIN_C_CALL brain_trace_stream_finish(brain_trace *trace,
                                                       char **error);

/* Reading. brain_trace_open copies `bytes` (a saved ring or a finished
 * stream). `program` is the program the trace was recorded with; NULL
 * takes the one embedded in the file, or none (resume and labels are
 * unavailable then). A program of other content than the trace's is
 * refused. NULL with *error for a header that cannot be read. */
BRAIN_C_API brain_trace_reader *BRAIN_C_CALL brain_trace_open(
    const uint8_t *bytes, size_t size, const brain_program *program,
    char **error);
BRAIN_C_API void BRAIN_C_CALL brain_trace_close(brain_trace_reader *reader);
/* The ticks of the first and last frame; the frame count. */
BRAIN_C_API uint64_t BRAIN_C_CALL brain_trace_first_tick(
    const brain_trace_reader *reader);
BRAIN_C_API uint64_t BRAIN_C_CALL brain_trace_last_tick(
    const brain_trace_reader *reader);
BRAIN_C_API uint64_t BRAIN_C_CALL brain_trace_frame_count(
    const brain_trace_reader *reader);
/* Puts `brain` (of the trace's program and seed) in the recorded state of
 * `tick`: restores the nearest keyframe and replays the recorded inputs,
 * ticking it, sensor answers from the recording. The replayed ticks call
 * its host; an instance made with brain_create_traced is asked no sensor
 * meanwhile. 1, or 0 with *error. */
BRAIN_C_API int BRAIN_C_CALL brain_trace_resume(
    const brain_trace_reader *reader, uint64_t tick, brain_instance *brain,
    char **error);
/* The determinism check: re-simulates the whole trace with `program`
 * (NULL: the reader's) and compares every tick. 1 when it reproduces bit
 * for bit; 0 with the first divergence's tick in *tick and a one-line
 * *message (brain_free_string); both may be NULL. */
BRAIN_C_API int BRAIN_C_CALL brain_trace_verify(
    const brain_trace_reader *reader, const brain_program *program,
    uint64_t *tick, char **message);
/* Two recordings compared tick by tick over the ticks both hold: 1 when
 * identical, else 0 with the first differing tick and a message. */
BRAIN_C_API int BRAIN_C_CALL brain_trace_diff(const brain_trace_reader *a,
                                              const brain_trace_reader *b,
                                              uint64_t *tick, char **message);

#ifdef __cplusplus
}
#endif

#endif
