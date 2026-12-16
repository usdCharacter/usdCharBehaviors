#ifndef BRAIN_RIG_H
#define BRAIN_RIG_H

/* brain_rig: a C shim over rigExecRuntime and brainRig, for engine plugins
 * that drive a brain_c instance against a .rigexec rig without linking any
 * C++ library themselves. It is built into one shared library together
 * with brain_c (the Unreal plugin's usdbrain_unreal), so a host includes
 * brain_c.h and this header and calls C only.
 *
 * Two handles:
 *
 *   brain_rig          an opened .rigexec: a live rigExec runtime reader
 *                      (inputs, Execute, joint matrices) with the built-in
 *                      op libraries registered.
 *   brain_rig_driver   one brain_instance bound to one brain_rig: the
 *                      instance's rig writes go to the reader, every other
 *                      callback to the engine's brain_host, and a step is
 *                      brain_tick, Execute, then the taps fed back.
 *
 * Threads. A brain_rig and the drivers bound to it are used from one
 * thread at a time (rigExec's reader holds no locks). Separate brain_rig
 * handles share nothing mutable except the process-wide rigExec op
 * registry, which the first brain_rig_open initialises and which locks
 * itself. Engine callbacks arrive only inside brain_rig_driver_step (and
 * brain_tick), on the calling thread.
 *
 * Errors. Functions taking `char **error` set it on failure to a message
 * the caller frees with brain_free_string (NULL on success; error may be
 * NULL). No C++ exception leaves this library.
 *
 * Calling convention and export macros follow brain_c.h. */

#include "brain_c.h"

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#  if defined(BRAIN_RIG_BUILD)
#    define BRAIN_RIG_API __declspec(dllexport)
#  else
#    define BRAIN_RIG_API __declspec(dllimport)
#  endif
#else
#  define BRAIN_RIG_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define BRAIN_RIG_API_VERSION 1

typedef struct brain_rig brain_rig;
typedef struct brain_rig_driver brain_rig_driver;

/* BRAIN_RIG_API_VERSION of the library, and the .rigexec format version
 * and op registry ABI version of the rigExec runtime built into it: the
 * values brain_program_check_rig compares against a program's pin. */
BRAIN_RIG_API uint32_t BRAIN_C_CALL brain_rig_api_version(void);
BRAIN_RIG_API uint32_t BRAIN_C_CALL brain_rig_rigexec_format(void);
BRAIN_RIG_API uint32_t BRAIN_C_CALL brain_rig_registry_abi(void);

/* Opens a .rigexec image with the built-in op libraries and runs its first
 * Execute, so joint matrices are available at once. The bytes are copied
 * where the reader needs them; the caller may free them afterwards. NULL
 * with *error on a refused file. */
BRAIN_RIG_API brain_rig *BRAIN_C_CALL brain_rig_open(
    const uint8_t *bytes, size_t size, char **error);
/* Frees the rig. Every driver bound to it must be freed first. */
BRAIN_RIG_API void BRAIN_C_CALL brain_rig_free(brain_rig *rig);

/* The rig's tables, in index order. Strings live as long as the handle.
 * Out of range or NULL rig: 0, NULL, 0xff, BRAIN_NONE as for brain_c. The
 * host kind is numbered as rigExec::RigExecHostValueKind. */
BRAIN_RIG_API uint32_t BRAIN_C_CALL brain_rig_host_input_count(
    const brain_rig *rig);
BRAIN_RIG_API const char *BRAIN_C_CALL brain_rig_host_input_name(
    const brain_rig *rig, uint32_t input);
BRAIN_RIG_API uint8_t BRAIN_C_CALL brain_rig_host_input_kind(
    const brain_rig *rig, uint32_t input);
BRAIN_RIG_API uint32_t BRAIN_C_CALL brain_rig_find_host_input(
    const brain_rig *rig, const char *name);
BRAIN_RIG_API uint32_t BRAIN_C_CALL brain_rig_op_output_count(
    const brain_rig *rig);
BRAIN_RIG_API const char *BRAIN_C_CALL brain_rig_op_output_name(
    const brain_rig *rig, uint32_t output);

/* brain_hash_rig_table over this rig's host inputs and op outputs: the
 * hash a program compiled against it is pinned to. 0 for a NULL rig. */
BRAIN_RIG_API uint64_t BRAIN_C_CALL brain_rig_table_hash(const brain_rig *rig);
/* brain_program_check_rig with this rig's hash and this library's
 * .rigexec format and registry ABI. A NULL rig checks against "no rig"
 * (hash 0). 1 when the program may run against the rig, else 0 with
 * *error, the C API's message. */
BRAIN_RIG_API int BRAIN_C_CALL brain_rig_check_program(
    const brain_rig *rig, const brain_program *program, char **error);

/* Runs the rig with the inputs it holds. 1 on success; 0 with *error, the
 * reader keeping its last good outputs. */
BRAIN_RIG_API int BRAIN_C_CALL brain_rig_execute(brain_rig *rig, char **error);

/* Joints, in the reader's order (path order), fixed for the handle's
 * life. The path is the joint's prim path as baked; the parent is the
 * index of the nearest joint whose path is an ancestor of this one, or
 * BRAIN_NONE for a root. */
BRAIN_RIG_API uint32_t BRAIN_C_CALL brain_rig_joint_count(const brain_rig *rig);
BRAIN_RIG_API const char *BRAIN_C_CALL brain_rig_joint_path(
    const brain_rig *rig, uint32_t joint);
BRAIN_RIG_API uint32_t BRAIN_C_CALL brain_rig_joint_parent(
    const brain_rig *rig, uint32_t joint);
/* The asset-space posed (or rest) matrix of every joint as the last
 * successful Execute computed it: 16 doubles per joint, row-major,
 * row-vector convention (translation in elements 12-14), in the stage's
 * units and up axis. Writes min(count, cap) joints to out (NULL allowed
 * when cap is 0) and returns the joint count. */
BRAIN_RIG_API uint32_t BRAIN_C_CALL brain_rig_joint_pose_matrices(
    const brain_rig *rig, double *out, uint32_t cap);
BRAIN_RIG_API uint32_t BRAIN_C_CALL brain_rig_joint_rest_matrices(
    const brain_rig *rig, double *out, uint32_t cap);

/* Creates a brain instance from .brainexec bytes and binds it to rig,
 * which is borrowed and must outlive the driver. Loads the program,
 * checks its rig pin against the rig (refusing a mismatch with the C
 * API's message), resolves its taps against the rig's op outputs, and
 * creates the instance with seed (or, with use_program_seed non-zero, the
 * program's authored seed).
 *
 * engine is copied (its first struct_size bytes, as brain_create does)
 * and may be NULL. Its query_sensor, emit_event and move_capsule callbacks
 * (and any appended later that this library's brain_c.h knows) receive
 * the instance's calls; its set_rig_input, reset_rig_input and
 * commit_rig_inputs are ignored, because the driver owns the rig. At most
 * one driver should be bound to a rig: two would write the same inputs. */
BRAIN_RIG_API brain_rig_driver *BRAIN_C_CALL brain_rig_driver_create(
    brain_rig *rig, const uint8_t *brainexec, size_t size,
    const brain_host *engine, uint64_t seed, int use_program_seed,
    char **error);
BRAIN_RIG_API void BRAIN_C_CALL brain_rig_driver_free(brain_rig_driver *driver);

/* The instance and program the driver owns, for every brain_c call
 * (push, snapshot, reads, lookups). Valid until brain_rig_driver_free; do
 * not destroy or free them. */
BRAIN_RIG_API brain_instance *BRAIN_C_CALL brain_rig_driver_brain(
    brain_rig_driver *driver);
BRAIN_RIG_API const brain_program *BRAIN_C_CALL brain_rig_driver_program(
    const brain_rig_driver *driver);

/* One fixed step: brain_tick (engine callbacks arrive inside it), the
 * rig's Execute, then every tap fed with the rig's new values for the
 * next tick. 1 on success. 0 with *error when the instance is failed
 * (brain_last_error's reason) or the Execute failed; taps are not fed
 * then. Pushes for the step are made before the call. */
BRAIN_RIG_API int BRAIN_C_CALL brain_rig_driver_step(
    brain_rig_driver *driver, char **error);
/* Execute and feed taps without a tick: the first evaluation before the
 * first step, or an evaluation after brain_rig_driver_apply_pending_resets. */
BRAIN_RIG_API int BRAIN_C_CALL brain_rig_driver_evaluate(
    brain_rig_driver *driver, char **error);
/* Values fed to taps by the last step or evaluate (an array output feeds
 * one value per element). */
BRAIN_RIG_API uint32_t BRAIN_C_CALL brain_rig_driver_taps_fed(
    const brain_rig_driver *driver);

/* After a brain_restore: resets on the rig every input
 * brain_pending_rig_resets lists and commits once if there was any, so
 * the host may evaluate the rig before the next step. The next step still
 * does its own resets (resetting twice is harmless). Returns how many
 * inputs were reset. */
BRAIN_RIG_API uint32_t BRAIN_C_CALL brain_rig_driver_apply_pending_resets(
    brain_rig_driver *driver);

/* The value the brain last set on rig host input `input`, as sent (its
 * host kind in *kind, the elements widened to double in out[0..15]: one
 * for a scalar, 3 for a vector, 16 for a matrix). 1 with both filled; 0
 * when the input was never set or its last action was a reset (including
 * the resets brain_rig_driver_apply_pending_resets made). For a host that
 * needs a sensor origin the brain writes (brain_program_sensor_origin_input). */
BRAIN_RIG_API int BRAIN_C_CALL brain_rig_driver_last_input(
    const brain_rig_driver *driver, uint32_t input, uint8_t *kind,
    double out[16]);

/* Rig writes the reader refused since creation, and the reason of the
 * last one (empty when none; owned by the driver, valid until the next
 * step). */
BRAIN_RIG_API uint32_t BRAIN_C_CALL brain_rig_driver_rig_write_failures(
    const brain_rig_driver *driver);
BRAIN_RIG_API const char *BRAIN_C_CALL brain_rig_driver_last_rig_error(
    const brain_rig_driver *driver);

#ifdef __cplusplus
}
#endif

#endif
