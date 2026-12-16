#ifndef BRAIN_RIG_C_H
#define BRAIN_RIG_C_H

/* brain_rig_c: a C API over rigExecRuntime's .rigexec reader and brainRig,
 * for engine plugins that can only call C (Unity through P/Invoke). It
 * opens a rig, wires a brain_instance's rig writes into it, evaluates it,
 * publishes its joint poses and feeds its op outputs back to the brain as
 * taps. It follows brain_c.h's conventions: every function and callback is
 * BRAIN_C_CALL (cdecl), every entry point tolerates NULL handles, NULL
 * pointers and out-of-range indices, no C++ exception leaves the library,
 * and functions that take `char **error` set it on failure to a message
 * the caller frees with brain_free_string (error may be NULL).
 *
 * Threads. A brain_rig holds the rig's evaluated state: one rig per
 * character, used from one thread at a time, which must also be the thread
 * that ticks the brain_instance writing into it. Separate rigs share
 * nothing mutable apart from rigExec's process-wide op registry, which the
 * first brain_rig_open fills with rigExec's builtin types and ops.
 *
 * Matrices. Joint matrices are rigExec's: 16 values, row-major,
 * row-vector convention (a point p maps to p * M), translation in elements
 * 12-14, in the rig's asset space (right-handed, the units and up axis the
 * rig was authored in). The _f functions give them as rigExec computed
 * them (float); the _d functions widen each element exactly to double. */

#include "brain_c.h"

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#  if defined(BRAIN_RIG_C_STATIC)
#    define BRAIN_RIG_C_API
#  elif defined(BRAIN_RIG_C_BUILD)
#    define BRAIN_RIG_C_API __declspec(dllexport)
#  else
#    define BRAIN_RIG_C_API __declspec(dllimport)
#  endif
#else
#  define BRAIN_RIG_C_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define BRAIN_RIG_C_API_VERSION 1

typedef struct brain_rig brain_rig;

BRAIN_RIG_C_API uint32_t BRAIN_C_CALL brain_rig_api_version(void);
/* The .rigexec format version and op registry ABI version of the rigExec
 * runtime this library embeds: what brain_program_check_rig compares a
 * program's pin against. */
BRAIN_RIG_C_API uint32_t BRAIN_C_CALL brain_rig_rigexec_format(void);
BRAIN_RIG_C_API uint32_t BRAIN_C_CALL brain_rig_registry_abi(void);

/* Opens a .rigexec image with rigExec's builtin type and op registrations,
 * then evaluates it once at its bake-time defaults, so the joint table,
 * the joint poses and the op outputs are available at once. The bytes are
 * not kept. NULL with *error on a file the reader refuses or an
 * evaluation that fails. */
BRAIN_RIG_C_API brain_rig *BRAIN_C_CALL brain_rig_open(
    const uint8_t *bytes, size_t size, char **error);
BRAIN_RIG_C_API void BRAIN_C_CALL brain_rig_close(brain_rig *rig);

/* Tables, for the importer, the rig table hash and debuggers; read them at
 * bind time, never per tick. Out of range or a NULL rig: a count is 0, an
 * index (a find, a parent) is BRAIN_NONE, a kind is 0xff, a string is
 * NULL. Strings live as long as the rig. A host input kind is numbered as
 * rigExec::RigExecHostValueKind, as brain_host's host_kind is. */
BRAIN_RIG_C_API uint32_t BRAIN_C_CALL brain_rig_host_input_count(
    const brain_rig *rig);
BRAIN_RIG_C_API const char *BRAIN_C_CALL brain_rig_host_input_name(
    const brain_rig *rig, uint32_t input);
BRAIN_RIG_C_API uint8_t BRAIN_C_CALL brain_rig_host_input_kind(
    const brain_rig *rig, uint32_t input);
BRAIN_RIG_C_API uint32_t BRAIN_C_CALL brain_rig_find_host_input(
    const brain_rig *rig, const char *name);
BRAIN_RIG_C_API uint32_t BRAIN_C_CALL brain_rig_op_output_count(
    const brain_rig *rig);
BRAIN_RIG_C_API const char *BRAIN_C_CALL brain_rig_op_output_name(
    const brain_rig *rig, uint32_t output);
BRAIN_RIG_C_API uint32_t BRAIN_C_CALL brain_rig_find_op_output(
    const brain_rig *rig, const char *name);
/* brain_hash_rig_table over this rig's tables (host inputs, then published
 * op outputs); 0 for a NULL rig. */
BRAIN_RIG_C_API uint64_t BRAIN_C_CALL brain_rig_table_hash(
    const brain_rig *rig);
/* brain_program_check_rig with this rig's table hash and the embedded
 * rigExec's format and registry ABI versions: 1 when the program may run
 * against this rig, else 0 with *error. */
BRAIN_RIG_C_API int BRAIN_C_CALL brain_rig_check_program(
    const brain_rig *rig, const brain_program *program, char **error);

/* Fills *out with a brain_host for brain_create whose set_rig_input,
 * reset_rig_input and commit_rig_inputs write into this rig (rigExec's
 * SetHostInput, ResetHostInput and CommitHostInputs) and whose other
 * callbacks forward to `inner` with inner's ctx. inner is copied (its
 * first struct_size bytes; callbacks past them are NULL) and may be NULL;
 * a later call replaces the copy. inner's own rig callbacks, when not
 * NULL, are called after the rig has taken each write, as observers. The
 * caller sets out->struct_size to its sizeof(brain_host) first; this
 * fills at most that many bytes and sets struct_size to what it filled.
 * out->ctx is the rig: the host is valid while the rig is open, so close
 * the rig only after brain_destroy of every instance created with it.
 * Returns 1, or 0 for a NULL argument or an out->struct_size smaller than
 * the first version of brain_host. */
BRAIN_RIG_C_API int BRAIN_C_CALL brain_rig_make_host(
    brain_rig *rig, const brain_host *inner, brain_host *out);
/* What commit_rig_inputs tells the rig about time (brainRig's
 * RigHost::SetTimeMoved): non-zero says the source moved to another time.
 * 0 by default. */
BRAIN_RIG_C_API void BRAIN_C_CALL brain_rig_set_time_moved(
    brain_rig *rig, int time_moved);

/* Writes to the rig's host inputs outside a tick, with the same rules as
 * the host's callbacks (value points at one element of host_kind).
 * brain_rig_commit_inputs ends a push. 1 on success, 0 when refused (the
 * reason is brain_rig_last_error). */
BRAIN_RIG_C_API int BRAIN_C_CALL brain_rig_set_input(
    brain_rig *rig, uint32_t input, uint8_t host_kind, const void *value);
BRAIN_RIG_C_API int BRAIN_C_CALL brain_rig_reset_input(
    brain_rig *rig, uint32_t input);
BRAIN_RIG_C_API void BRAIN_C_CALL brain_rig_commit_inputs(brain_rig *rig);
/* After a brain_restore, for a host that evaluates the rig before the next
 * brain_tick: resets every input brain_pending_rig_resets lists and
 * commits once if there was any. Returns how many inputs it reset. The
 * brain's queue is left as it is; the next brain_tick resets them again,
 * which is harmless. */
BRAIN_RIG_C_API uint32_t BRAIN_C_CALL brain_rig_apply_pending_resets(
    brain_rig *rig, const brain_instance *brain);

/* Refused rig writes: how many since open or brain_rig_clear_errors, and
 * the last reason (owned by the rig, valid until the next call on it;
 * empty when none; NULL for a NULL rig). brain_rig_commit_count counts the
 * commits that reached the rig. */
BRAIN_RIG_C_API uint64_t BRAIN_C_CALL brain_rig_failure_count(
    const brain_rig *rig);
BRAIN_RIG_C_API uint64_t BRAIN_C_CALL brain_rig_commit_count(
    const brain_rig *rig);
BRAIN_RIG_C_API const char *BRAIN_C_CALL brain_rig_last_error(
    const brain_rig *rig);
BRAIN_RIG_C_API void BRAIN_C_CALL brain_rig_clear_errors(brain_rig *rig);

/* Evaluates the rig over its inputs. 1 on success; 0 with *error naming
 * the failing step, after which the joint poses keep the last good
 * evaluation and brain_rig_feed_taps feeds nothing until an evaluation
 * succeeds. brain_rig_is_valid is 0 after a failed evaluation until one
 * succeeds. */
BRAIN_RIG_C_API int BRAIN_C_CALL brain_rig_execute(brain_rig *rig, char **error);
BRAIN_RIG_C_API int BRAIN_C_CALL brain_rig_is_valid(const brain_rig *rig);

/* Joints in rigExec's order (path order), as of brain_rig_open. A joint's
 * parent is the joint whose path is the nearest proper prefix of its own,
 * or BRAIN_NONE. The matrix functions write 16 values per joint for at
 * most cap_joints joints and return the joint count (write nothing when
 * out is NULL). The pose is the last successful evaluation's; the rest
 * matrices are rigExec's live rest frames (an input that recomposes the
 * ladder moves them). */
BRAIN_RIG_C_API uint32_t BRAIN_C_CALL brain_rig_joint_count(
    const brain_rig *rig);
BRAIN_RIG_C_API const char *BRAIN_C_CALL brain_rig_joint_path(
    const brain_rig *rig, uint32_t joint);
BRAIN_RIG_C_API uint32_t BRAIN_C_CALL brain_rig_joint_parent(
    const brain_rig *rig, uint32_t joint);
BRAIN_RIG_C_API uint32_t BRAIN_C_CALL brain_rig_joint_pose_matrices_f(
    const brain_rig *rig, float *out, uint32_t cap_joints);
BRAIN_RIG_C_API uint32_t BRAIN_C_CALL brain_rig_joint_pose_matrices_d(
    const brain_rig *rig, double *out, uint32_t cap_joints);
BRAIN_RIG_C_API uint32_t BRAIN_C_CALL brain_rig_joint_rest_matrices_f(
    const brain_rig *rig, float *out, uint32_t cap_joints);

/* Taps. brain_rig_bind_taps resolves the taps of the program in
 * `brainexec` (the bytes brain_load took) against this rig's published op
 * outputs once, with brainRig's TapReader and its type conversions; a
 * later call replaces the binding. 0 with *error when the bytes are not a
 * program, or a tap's op output or type does not fit the rig.
 * brain_rig_tap_binding_count is the bound program's tap count (0 when
 * none is bound).
 *
 * brain_rig_feed_taps, after each successful brain_rig_execute, calls
 * brain_feed_tap for every value the rig's op outputs hold (taps in index
 * order, one value per element of an array output) and returns how many it
 * fed; *refused, when not NULL, receives how many brain_feed_tap refused.
 * It allocates nothing. brain_rig_read_taps writes the same values to taps
 * and values (at most cap of them) and returns how many there are. */
BRAIN_RIG_C_API int BRAIN_C_CALL brain_rig_bind_taps(
    brain_rig *rig, const uint8_t *brainexec, size_t size, char **error);
BRAIN_RIG_C_API uint32_t BRAIN_C_CALL brain_rig_tap_binding_count(
    const brain_rig *rig);
BRAIN_RIG_C_API uint32_t BRAIN_C_CALL brain_rig_feed_taps(
    brain_rig *rig, brain_instance *brain, uint32_t *refused);
BRAIN_RIG_C_API uint32_t BRAIN_C_CALL brain_rig_read_taps(
    brain_rig *rig, uint32_t *taps, brain_value *values, uint32_t cap);

#ifdef __cplusplus
}
#endif

#endif
