#ifndef USDBRAIN_CAPI_BRAIN_RIG_C_H
#define USDBRAIN_CAPI_BRAIN_RIG_C_H

/* brain_rig_c: the C API over rigExec's runtime and brainRig, for engine
 * plugins that drive a brain_c instance against a .rigexec rig and call C
 * only. It opens a rig (rigExec's RigExecRuntimeReader), routes a
 * brain_instance's rig writes into it, evaluates it, copies out its joint
 * matrices, feeds its published op outputs back to the brain as taps
 * (brainRig's TapReader), and reads a hardware bridge's joint angles
 * (brainRig's JointAngleReader) for brain_joint_loop_publish.
 *
 * It ships in one shared library with brain_c, the brain_rig_c library
 * (usdBrain::brain_rig_c), which is built only with USDBRAIN_WITH_RIGEXEC:
 * a plugin links that one library and calls every brain_* function of
 * brain_c.h and of this header through it. rigExec's own shared libraries
 * (rigExecBuiltins, rigExecOpCore) stay separate files and are loaded
 * from beside it; docs/c-api.md, "The rig bridge", lists what to ship.
 *
 * Conventions are brain_c.h's: every function is BRAIN_C_CALL; every entry
 * point tolerates NULL handles and pointers and out-of-range indices (a
 * count is 0, an index BRAIN_NONE, a kind 0xff, a string NULL, an int 0);
 * no C++ exception leaves the library; a function that takes `char
 * **error` sets it on failure to a message the caller frees with
 * brain_free_string (NULL on success; error may be NULL). Strings a
 * function returns live as long as the handle they came from.
 *
 * Threads. A brain_rig holds the rig's evaluated state: use it, and the
 * driver and joint-angle readers made from it, from one thread at a time,
 * the thread that ticks the brain_instance writing into it. Separate rigs
 * share nothing mutable but rigExec's process-wide op registry, which
 * brain_rig_init_registry or the first brain_rig_open builds under a lock.
 *
 * Matrices. Joint matrices are rigExec's: 16 values, row-major, in the
 * row-vector convention (a point p maps to p * M; translation in elements
 * 12 to 14), in the rig's asset space, right-handed, in the stage's units
 * and up axis (brain_program_up_axis, brain_program_meters_per_unit). The
 * _f functions give them as rigExec computed them (float); the _d
 * functions widen each element exactly. */

#include "brain_c.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The version of this header's API, raised as BRAIN_C_API_VERSION is:
 * once per release that appends to it. brain_api_has answers for these
 * functions too. */
#define BRAIN_RIG_C_API_VERSION 1

/* Op libraries brain_rig_init_registry can register besides rigExec's
 * built-in ones. BLEND is brainRigOps: the clip player, blend space, avar
 * mask and inertialize ops (docs/rigexec-additions.md). */
#define BRAIN_RIG_OPS_BLEND 0x1u

typedef struct brain_rig brain_rig;
typedef struct brain_rig_driver brain_rig_driver;
typedef struct brain_rig_joint_angles brain_rig_joint_angles;

/* BRAIN_RIG_C_API_VERSION of the library, and the .rigexec format version
 * and op registry ABI of the rigExec runtime built into it: what
 * brain_program_check_rig compares a program's pin against. */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_api_version(void);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_rigexec_format(void);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_registry_abi(void);

/* rigExec has one op registry per process, built once. When it is not
 * built yet, builds it with the built-in libraries and those of
 * op_libraries (BRAIN_RIG_OPS_* bits). Returns 1 when the registry is
 * built and holds every library op_libraries asks for; 0 with *error when
 * building fails, or when another library of the process built it without
 * one of them (rigExec cannot add a library later). brain_rig_open calls
 * it with BRAIN_RIG_OPS_BLEND, leniently: it opens a rig on a registry
 * built without the blend ops too. Call it first to require them. */
BRAIN_C_API int BRAIN_C_CALL brain_rig_init_registry(uint32_t op_libraries,
                                                     char **error);

/* Opens a .rigexec image (the bytes are not kept) and evaluates it once at
 * its bake-time defaults, so the joints, their matrices and the op
 * outputs are there at once. NULL with *error on a file the reader
 * refuses or an evaluation that fails. brain_rig_close takes NULL; close a
 * rig after every driver, joint-angle reader and brain_instance using it
 * is gone. */
BRAIN_C_API brain_rig *BRAIN_C_CALL brain_rig_open(const uint8_t *bytes,
                                                   size_t size, char **error);
BRAIN_C_API void BRAIN_C_CALL brain_rig_close(brain_rig *rig);

/* The rig's tables, in index order, for the importer, the rig hash and a
 * debugger; read them at bind time. A host input kind is numbered as
 * rigExec::RigExecHostValueKind, as brain_host's host_kind is. Rig input
 * names live here, not in the program: brain_program_output_rig_input,
 * brain_held_rig_inputs and brain_pending_rig_resets give indices into
 * this table. */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_host_input_count(
    const brain_rig *rig);
BRAIN_C_API const char *BRAIN_C_CALL brain_rig_host_input_name(
    const brain_rig *rig, uint32_t input);
BRAIN_C_API uint8_t BRAIN_C_CALL brain_rig_host_input_kind(
    const brain_rig *rig, uint32_t input);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_find_host_input(
    const brain_rig *rig, const char *name);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_op_output_count(
    const brain_rig *rig);
BRAIN_C_API const char *BRAIN_C_CALL brain_rig_op_output_name(
    const brain_rig *rig, uint32_t output);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_find_op_output(
    const brain_rig *rig, const char *name);
/* brain_hash_rig_table over this rig's host inputs and published op
 * outputs: the hash a program compiled against it is pinned to. 0 for a
 * NULL rig. */
BRAIN_C_API uint64_t BRAIN_C_CALL brain_rig_table_hash(const brain_rig *rig);
/* brain_program_check_rig with this rig's table hash and this library's
 * .rigexec format and registry ABI: 1 when the program may run against
 * the rig, else 0 with *error. A NULL rig checks against "no rig". */
BRAIN_C_API int BRAIN_C_CALL brain_rig_check_program(
    const brain_rig *rig, const brain_program *program, char **error);

/* Fills *out with a brain_host for brain_create whose set_rig_input,
 * reset_rig_input and commit_rig_inputs write into this rig (rigExec's
 * SetHostInput, ResetHostInput, CommitHostInputs, through brainRig's
 * RigHost) and whose other callbacks (query_sensor, emit_event,
 * move_capsule, drag_released, move_capsule_output) go to `inner` with
 * inner's ctx. inner is copied (its first struct_size bytes; a callback
 * past them is NULL) and may be NULL; a later call replaces the copy, so
 * one rig forwards to one inner host. inner's own rig callbacks, when not
 * NULL, are called after the rig took each write, as observers. The caller
 * sets out->struct_size to its sizeof(brain_host) first; this fills at
 * most that many bytes. out->ctx is the rig: create instances with the
 * host while the rig is open and destroy them before closing it. Returns
 * 1, or 0 for a NULL argument or an out->struct_size smaller than the
 * first brain_host. */
BRAIN_C_API int BRAIN_C_CALL brain_rig_make_host(brain_rig *rig,
                                                 const brain_host *inner,
                                                 brain_host *out);
/* What commit tells the rig about time (RigHost::SetTimeMoved): non-zero
 * says the source moved to another time, so the rig recomputes what a time
 * change recomputes. 0 by default; it stays as set. */
BRAIN_C_API void BRAIN_C_CALL brain_rig_set_time_moved(brain_rig *rig,
                                                      int time_moved);

/* Writes to the rig's host inputs outside a tick, by the host callbacks'
 * rules (value points at one element of host_kind). 1 on success, 0 when
 * refused (the reason is brain_rig_last_error). brain_rig_commit_inputs
 * ends a push. */
BRAIN_C_API int BRAIN_C_CALL brain_rig_set_input(brain_rig *rig,
                                                 uint32_t input,
                                                 uint8_t host_kind,
                                                 const void *value);
BRAIN_C_API int BRAIN_C_CALL brain_rig_reset_input(brain_rig *rig,
                                                   uint32_t input);
BRAIN_C_API void BRAIN_C_CALL brain_rig_commit_inputs(brain_rig *rig);
/* After a brain_restore, for a host that evaluates the rig before the next
 * brain_tick: resets every input brain_pending_rig_resets lists and
 * commits once if there was any. Returns how many it reset. The brain's
 * queue stays; its next tick resets them again, which is harmless.
 * Allocates nothing for a queue of up to 64 inputs. */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_apply_pending_resets(
    brain_rig *rig, const brain_instance *brain);

/* Refused rig writes and resets since open or brain_rig_clear_errors (the
 * brain ignores what its callbacks return, so this is where they show),
 * the commits that reached the rig, and the reason of the last refusal
 * (owned by the rig, valid until the next call on it; empty when none). */
BRAIN_C_API uint64_t BRAIN_C_CALL brain_rig_failure_count(const brain_rig *rig);
BRAIN_C_API uint64_t BRAIN_C_CALL brain_rig_commit_count(const brain_rig *rig);
BRAIN_C_API const char *BRAIN_C_CALL brain_rig_last_error(const brain_rig *rig);
BRAIN_C_API void BRAIN_C_CALL brain_rig_clear_errors(brain_rig *rig);

/* Evaluates the rig over its inputs and copies its joint pose matrices
 * into the rig's own storage. 1 on success; 0 with *error naming the
 * failing step, after which brain_rig_is_valid is 0, the joint matrices
 * keep the last good evaluation and taps feed nothing until an
 * evaluation succeeds. rigExec's Execute and its joint matrix accessor
 * allocate inside rigExec (a vector and one path string per joint per
 * call); nothing a host calls afterwards to read the result does. */
BRAIN_C_API int BRAIN_C_CALL brain_rig_execute(brain_rig *rig, char **error);
BRAIN_C_API int BRAIN_C_CALL brain_rig_is_valid(const brain_rig *rig);
/* Windowed operations (secondary motion, cloth) solve from inputs they
 * captured at earlier frames. A game loop that advanced one frame calls
 * brain_rig_push_history after the execute; brain_rig_driver_step does.
 * Nothing to do for a rig whose count is 0. */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_windowed_operation_count(
    const brain_rig *rig);
BRAIN_C_API void BRAIN_C_CALL brain_rig_push_history(brain_rig *rig);

/* Joints, in rigExec's order (path order), fixed at open. The path is the
 * joint's prim path as baked; the parent is the joint whose path is the
 * nearest proper prefix of this one's, or BRAIN_NONE. The matrix
 * functions write 16 values per joint for at most cap_joints joints
 * (nothing when out is NULL) and return the joint count; they copy from
 * the rig's storage and allocate nothing. The pose is the last successful
 * evaluation's. The rest matrices are rigExec's live rest frames (an
 * input that recomposes the ladder moves them): the first call after an
 * evaluation copies them from rigExec, which allocates inside rigExec as
 * the pose copy does; later calls until the next evaluation do not. */
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_joint_count(const brain_rig *rig);
BRAIN_C_API const char *BRAIN_C_CALL brain_rig_joint_path(const brain_rig *rig,
                                                          uint32_t joint);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_joint_parent(const brain_rig *rig,
                                                         uint32_t joint);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_joint_pose_matrices_f(
    const brain_rig *rig, float *out, uint32_t cap_joints);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_joint_pose_matrices_d(
    const brain_rig *rig, double *out, uint32_t cap_joints);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_joint_rest_matrices_f(
    brain_rig *rig, float *out, uint32_t cap_joints);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_joint_rest_matrices_d(
    brain_rig *rig, double *out, uint32_t cap_joints);

/* Taps. brain_rig_bind_taps resolves `program`'s taps against this rig's
 * published op outputs once, with brainRig's TapReader and its type
 * conversions (libs/brainRig/rigBinding.h); a later call replaces the
 * binding. 0 with *error when a tap's op output or type does not fit.
 * brain_rig_tap_binding_count is the bound program's tap count (0 when
 * none is bound).
 *
 * brain_rig_feed_taps, after each successful brain_rig_execute, calls
 * brain_feed_tap on `brain` for every value the bound op outputs hold
 * (taps in index order, one value per element of an array output) and
 * returns how many it fed; *refused, when not NULL, is how many of those
 * brain_feed_tap refused. brain_rig_read_taps writes the same values to
 * taps and values (each may be NULL; at most cap) and returns how many
 * there are. Neither allocates. */
BRAIN_C_API int BRAIN_C_CALL brain_rig_bind_taps(brain_rig *rig,
                                                 const brain_program *program,
                                                 char **error);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_tap_binding_count(
    const brain_rig *rig);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_feed_taps(brain_rig *rig,
                                                      brain_instance *brain,
                                                      uint32_t *refused);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_read_taps(brain_rig *rig,
                                                      uint32_t *taps,
                                                      brain_value *values,
                                                      uint32_t cap);

/* The driver: one brain_instance of `program` bound to `rig`, which is
 * borrowed and must outlive it. Create checks the program's rig pin
 * against the rig (refusing a mismatch with brain_program_check_rig's
 * message), binds its taps, makes the rig's host with `engine` as the
 * inner host (brain_rig_make_host: engine's sensor, event, capsule and
 * release callbacks get the instance's calls; its rig callbacks observe),
 * and creates the instance with `seed` (brain_program_seed(program) for
 * the authored one). The program is shared, not copied: any number of
 * drivers and instances may use one brain_program, which may be freed
 * after create. At most one driver per rig: two would write the same
 * inputs.
 *
 * brain_rig_driver_brain is the instance, for every brain_c call (push,
 * snapshot, restore, reads); do not destroy it. brain_rig_driver_step is
 * one fixed step: brain_tick (engine callbacks arrive inside it),
 * brain_rig_execute, brain_rig_push_history when the rig has windowed
 * operations, and the taps fed for the next tick. 1 on success; 0 with
 * *error when the instance is failed (brain_last_error) or the execute
 * failed, the taps not fed. brain_rig_driver_evaluate is the execute and
 * the feed without a tick or a history push: the first evaluation, or
 * one after brain_rig_apply_pending_resets. brain_rig_driver_taps_fed is
 * how many tap values the last step or evaluate fed. */
BRAIN_C_API brain_rig_driver *BRAIN_C_CALL brain_rig_driver_create(
    brain_rig *rig, const brain_program *program, const brain_host *engine,
    uint64_t seed, char **error);
BRAIN_C_API void BRAIN_C_CALL brain_rig_driver_destroy(
    brain_rig_driver *driver);
BRAIN_C_API brain_instance *BRAIN_C_CALL brain_rig_driver_brain(
    brain_rig_driver *driver);
BRAIN_C_API int BRAIN_C_CALL brain_rig_driver_step(brain_rig_driver *driver,
                                                   char **error);
BRAIN_C_API int BRAIN_C_CALL brain_rig_driver_evaluate(
    brain_rig_driver *driver, char **error);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_driver_taps_fed(
    const brain_rig_driver *driver);

/* The robot path's read side: hardware bridge `bridge` of `program` bound
 * to the rig's joints and op outputs (brainRig's JointAngleReader). NULL
 * with *error for a bridge out of range, or a joint the rig does not have
 * (recompile against this rig). The reader keeps nothing of the program.
 *
 * brain_rig_joint_angles_read writes the bridge's joint target angles in
 * radians, in hardware order, after the rig's last brain_rig_execute: a
 * PoseMatrix joint's hinge angle from the rig's copied matrices, an
 * OpOutput joint's published value, a RigInput joint's
 * brain_get_last_rig_write on `brain` (brain may be NULL when the bridge
 * has no RigInput joint). 1 with angles filled; 0, angles untouched, for a
 * count other than the joint count, a failed evaluation, or a value
 * missing or not finite: no target this tick. brain_rig_joint_angles_publish
 * reads them into the reader's own storage and calls
 * brain_joint_loop_publish(loop, brain_tick_count(brain), ...): 1 when
 * published. After the rest matrices' first copy per evaluation (see the
 * joint functions), neither allocates. */
BRAIN_C_API brain_rig_joint_angles *BRAIN_C_CALL brain_rig_joint_angles_create(
    const brain_rig *rig, const brain_program *program, uint32_t bridge,
    char **error);
BRAIN_C_API void BRAIN_C_CALL brain_rig_joint_angles_destroy(
    brain_rig_joint_angles *angles);
BRAIN_C_API uint32_t BRAIN_C_CALL brain_rig_joint_angles_count(
    const brain_rig_joint_angles *angles);
BRAIN_C_API int BRAIN_C_CALL brain_rig_joint_angles_read(
    brain_rig_joint_angles *angles, brain_rig *rig,
    const brain_instance *brain, double *out, uint32_t count);
BRAIN_C_API int BRAIN_C_CALL brain_rig_joint_angles_publish(
    brain_rig_joint_angles *angles, brain_rig *rig,
    const brain_instance *brain, brain_joint_loop *loop);

#ifdef __cplusplus
}
#endif

#endif
