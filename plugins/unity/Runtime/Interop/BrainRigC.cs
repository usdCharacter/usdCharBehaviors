#nullable enable
using System;
using System.Runtime.InteropServices;

namespace UsdBrain.Interop
{
    /// <summary>
    /// Every function of brain_rig_c.h, the usdBrain package's rig bridge over rigExec's
    /// runtime and brainRig (in the brain_rig_c library with brain_c.h), declared as
    /// <see cref="BrainC"/> declares brain_c.h. The managed API over these is
    /// <see cref="RigProgram"/>; the driver and joint-angle functions are bound for
    /// completeness.
    /// </summary>
    public static unsafe class BrainRigC
    {
        /// <summary>BRAIN_RIG_C_API_VERSION of the brain_rig_c.h these bindings follow.</summary>
        public const uint ApiVersion = 1;
        /// <summary>BRAIN_RIG_OPS_BLEND: brainRigOps' blend ops, for brain_rig_init_registry.</summary>
        public const uint OpsBlend = 0x1u;

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_api_version();
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_rigexec_format();
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_registry_abi();
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_rig_init_registry(uint opLibraries, out IntPtr error);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_rig_open(byte* bytes, UIntPtr size, out IntPtr error);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern void brain_rig_close(IntPtr rig);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_host_input_count(IntPtr rig);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_rig_host_input_name(IntPtr rig, uint input);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern byte brain_rig_host_input_kind(IntPtr rig, uint input);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_find_host_input(IntPtr rig, byte* name);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_op_output_count(IntPtr rig);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_rig_op_output_name(IntPtr rig, uint output);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_find_op_output(IntPtr rig, byte* name);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern ulong brain_rig_table_hash(IntPtr rig);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_rig_check_program(IntPtr rig, IntPtr program, out IntPtr error);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_rig_make_host(IntPtr rig, BrainHost* inner, BrainHost* output);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern void brain_rig_set_time_moved(IntPtr rig, int timeMoved);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_rig_set_input(IntPtr rig, uint input, byte hostKind, void* value);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_rig_reset_input(IntPtr rig, uint input);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern void brain_rig_commit_inputs(IntPtr rig);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_apply_pending_resets(IntPtr rig, IntPtr brain);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern ulong brain_rig_failure_count(IntPtr rig);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern ulong brain_rig_commit_count(IntPtr rig);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_rig_last_error(IntPtr rig);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern void brain_rig_clear_errors(IntPtr rig);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_rig_execute(IntPtr rig, out IntPtr error);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_rig_is_valid(IntPtr rig);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_windowed_operation_count(IntPtr rig);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern void brain_rig_push_history(IntPtr rig);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_joint_count(IntPtr rig);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_rig_joint_path(IntPtr rig, uint joint);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_joint_parent(IntPtr rig, uint joint);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_joint_pose_matrices_f(IntPtr rig, float* output, uint capJoints);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_joint_pose_matrices_d(IntPtr rig, double* output, uint capJoints);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_joint_rest_matrices_f(IntPtr rig, float* output, uint capJoints);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_joint_rest_matrices_d(IntPtr rig, double* output, uint capJoints);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_rig_bind_taps(IntPtr rig, IntPtr program, out IntPtr error);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_tap_binding_count(IntPtr rig);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_feed_taps(IntPtr rig, IntPtr brain, uint* refused);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_read_taps(IntPtr rig, uint* taps, BrainValue* values, uint cap);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_rig_driver_create(IntPtr rig, IntPtr program, BrainHost* engine, ulong seed,
                                                            out IntPtr error);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern void brain_rig_driver_destroy(IntPtr driver);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_rig_driver_brain(IntPtr driver);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_rig_driver_step(IntPtr driver, out IntPtr error);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_rig_driver_evaluate(IntPtr driver, out IntPtr error);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_driver_taps_fed(IntPtr driver);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_rig_joint_angles_create(IntPtr rig, IntPtr program, uint bridge, out IntPtr error);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern void brain_rig_joint_angles_destroy(IntPtr angles);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_joint_angles_count(IntPtr angles);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_rig_joint_angles_read(IntPtr angles, IntPtr rig, IntPtr brain, double* output,
                                                             uint count);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_rig_joint_angles_publish(IntPtr angles, IntPtr rig, IntPtr brain, IntPtr loop);
    }
}
