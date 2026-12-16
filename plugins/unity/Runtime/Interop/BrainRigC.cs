#nullable enable
using System;
using System.Runtime.InteropServices;

namespace UsdBrain.Interop
{
    /// <summary>
    /// Every function of brain_rig_c.h, the package's C shim over rigExecRuntime and
    /// brainRig, declared as <see cref="BrainC"/> declares brain_c.h. The managed API over
    /// these is <see cref="RigProgram"/>.
    /// </summary>
    public static unsafe class BrainRigC
    {
        public const uint ApiVersion = 1;

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_api_version();
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_rigexec_format();
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_registry_abi();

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
        public static extern int brain_rig_bind_taps(IntPtr rig, byte* brainexec, UIntPtr size, out IntPtr error);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_tap_binding_count(IntPtr rig);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_feed_taps(IntPtr rig, IntPtr brain, uint* refused);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_rig_read_taps(IntPtr rig, uint* taps, BrainValue* values, uint cap);
    }
}
