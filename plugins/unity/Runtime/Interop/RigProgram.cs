#nullable enable
using System;
using UsdBrain.Interop;

namespace UsdBrain
{
    /// <summary>
    /// An opened .rigexec (brain_rig): rigExec's runtime reader with its evaluated state, so
    /// one per character. It takes a <see cref="BrainInstance"/>'s rig writes in native code,
    /// evaluates the rig, publishes joint matrices and feeds the rig's op outputs back to the
    /// brain as taps. Used from one thread at a time, the thread that ticks the brain writing
    /// into it. The tables are read once, at open; the per-step methods
    /// (<see cref="Execute()"/>, <see cref="FeedTaps"/>, <see cref="GetJointPoseMatrices(Span{float})"/>)
    /// allocate nothing in managed code.
    /// </summary>
    /// <remarks>
    /// Joint matrices are rigExec's: 16 floats per joint, row-major, row-vector convention
    /// (p' = p * M), translation in elements 12..14, in the rig's right-handed asset space
    /// and units. <see cref="RigSpaceConversion"/> turns them into an engine's space.
    /// </remarks>
    public sealed unsafe class RigProgram : IDisposable
    {
        readonly BrainRigHandle _handle;

        RigProgram(BrainRigHandle handle)
        {
            _handle = handle;
            IntPtr p = handle.DangerousGetHandle();
            HostInputNames = new string[BrainRigC.brain_rig_host_input_count(p)];
            HostInputKinds = new RigHostValueKind[HostInputNames.Length];
            for (uint i = 0; i < HostInputNames.Length; ++i)
            {
                HostInputNames[i] = NativeText.FromUtf8(BrainRigC.brain_rig_host_input_name(p, i)) ?? string.Empty;
                HostInputKinds[i] = (RigHostValueKind)BrainRigC.brain_rig_host_input_kind(p, i);
            }
            OpOutputNames = new string[BrainRigC.brain_rig_op_output_count(p)];
            for (uint i = 0; i < OpOutputNames.Length; ++i)
                OpOutputNames[i] = NativeText.FromUtf8(BrainRigC.brain_rig_op_output_name(p, i)) ?? string.Empty;
            JointPaths = new string[BrainRigC.brain_rig_joint_count(p)];
            JointParents = new int[JointPaths.Length];
            for (uint i = 0; i < JointPaths.Length; ++i)
            {
                JointPaths[i] = NativeText.FromUtf8(BrainRigC.brain_rig_joint_path(p, i)) ?? string.Empty;
                uint parent = BrainRigC.brain_rig_joint_parent(p, i);
                JointParents[i] = parent == BrainC.None ? -1 : (int)parent;
            }
            TableHash = BrainRigC.brain_rig_table_hash(p);
        }

        /// <summary>
        /// Opens a .rigexec image with rigExec's builtin ops and evaluates it once at its
        /// bake-time defaults. Throws <see cref="BrainException"/> with the reader's reason.
        /// </summary>
        public static RigProgram Open(ReadOnlySpan<byte> bytes)
        {
            IntPtr native;
            IntPtr error;
            fixed (byte* p = bytes)
                native = BrainRigC.brain_rig_open(p, (UIntPtr)bytes.Length, out error);
            if (native == IntPtr.Zero)
                throw new BrainException(NativeText.TakeError(error, "the .rigexec was refused"));
            if (error != IntPtr.Zero)
                BrainC.brain_free_string(error);
            return new RigProgram(new BrainRigHandle(native));
        }

        /// <summary>The .rigexec format version the embedded rigExec reads.</summary>
        public static uint RigexecFormat => BrainRigC.brain_rig_rigexec_format();
        /// <summary>The op registry ABI version of the embedded rigExec.</summary>
        public static uint RegistryAbi => BrainRigC.brain_rig_registry_abi();
        /// <summary>The brain_rig_c API version of the loaded library.</summary>
        public static uint LibraryApiVersion => BrainRigC.brain_rig_api_version();

        public BrainRigHandle Handle => _handle;

        /// <summary>The brain_rig pointer, for the raw <see cref="BrainRigC"/> functions.</summary>
        public IntPtr NativePtr
        {
            get
            {
                if (_handle.IsClosed)
                    throw new ObjectDisposedException(nameof(RigProgram));
                return _handle.DangerousGetHandle();
            }
        }

        /// <summary>Host input names (attribute paths) in index order.</summary>
        public string[] HostInputNames { get; }
        public RigHostValueKind[] HostInputKinds { get; }
        /// <summary>Published op output names in index order.</summary>
        public string[] OpOutputNames { get; }
        /// <summary>Joint paths in rigExec's order.</summary>
        public string[] JointPaths { get; }
        /// <summary>Each joint's parent joint (the nearest proper path prefix), or -1.</summary>
        public int[] JointParents { get; }
        public int JointCount => JointPaths.Length;
        /// <summary>brain_hash_rig_table of this rig's tables.</summary>
        public ulong TableHash { get; }

        /// <summary>The index of host input <paramref name="name"/>, or <see cref="BrainC.None"/>.</summary>
        public uint FindHostInput(string name)
        {
            byte[] utf8 = NativeText.ToUtf8(name);
            fixed (byte* p = utf8)
                return BrainRigC.brain_rig_find_host_input(NativePtr, p);
        }

        /// <summary>The index of published op output <paramref name="name"/>, or <see cref="BrainC.None"/>.</summary>
        public uint FindOpOutput(string name)
        {
            byte[] utf8 = NativeText.ToUtf8(name);
            fixed (byte* p = utf8)
                return BrainRigC.brain_rig_find_op_output(NativePtr, p);
        }

        /// <summary>True when <paramref name="program"/> was compiled against this rig and the embedded rigExec; false with the library's reason.</summary>
        public bool CheckProgram(BrainProgram program, out string error)
        {
            int ok = BrainRigC.brain_rig_check_program(NativePtr, program.NativePtr, out IntPtr nativeError);
            error = ok != 0 ? string.Empty : NativeText.TakeError(nativeError, "the program does not fit this rig");
            if (ok != 0 && nativeError != IntPtr.Zero)
                BrainC.brain_free_string(nativeError);
            return ok != 0;
        }

        /// <summary>
        /// Resolves the taps of <paramref name="program"/> against this rig's published op
        /// outputs, once. The loaded program is shared, not reparsed. Throws
        /// <see cref="BrainException"/> with the reason when a tap does not fit.
        /// </summary>
        public void BindTaps(BrainProgram program)
        {
            if (program == null)
                throw new ArgumentNullException(nameof(program));
            int ok = BrainRigC.brain_rig_bind_taps(NativePtr, program.NativePtr, out IntPtr error);
            if (ok == 0)
                throw new BrainException(NativeText.TakeError(error, "the taps do not fit this rig"));
            if (error != IntPtr.Zero)
                BrainC.brain_free_string(error);
        }

        /// <summary>The bound program's tap count; 0 before <see cref="BindTaps"/>.</summary>
        public int TapBindingCount => (int)BrainRigC.brain_rig_tap_binding_count(NativePtr);

        /// <summary>Says whether commit_rig_inputs tells the rig that time moved (false by default).</summary>
        public void SetTimeMoved(bool timeMoved) => BrainRigC.brain_rig_set_time_moved(NativePtr, timeMoved ? 1 : 0);

        /// <summary>Evaluates the rig. False after a failed evaluation; the joint poses keep the last good one. Allocates nothing.</summary>
        public bool Execute()
        {
            int ok = BrainRigC.brain_rig_execute(NativePtr, out IntPtr error);
            if (error != IntPtr.Zero)
                BrainC.brain_free_string(error);
            return ok != 0;
        }

        /// <summary>Evaluates the rig; false with the failing step's reason.</summary>
        public bool Execute(out string error)
        {
            int ok = BrainRigC.brain_rig_execute(NativePtr, out IntPtr nativeError);
            error = ok != 0 ? string.Empty : NativeText.TakeError(nativeError, "the evaluation failed");
            if (ok != 0 && nativeError != IntPtr.Zero)
                BrainC.brain_free_string(nativeError);
            return ok != 0;
        }

        /// <summary>False after a failed evaluation, until one succeeds.</summary>
        public bool IsValid => BrainRigC.brain_rig_is_valid(NativePtr) != 0;

        /// <summary>
        /// Feeds every tap value of the last evaluation to <paramref name="brain"/>
        /// (brain_feed_tap); returns how many were fed, and how many the brain refused.
        /// </summary>
        public int FeedTaps(BrainInstance brain, out int refused)
        {
            uint r = 0;
            uint fed = BrainRigC.brain_rig_feed_taps(NativePtr, brain.NativePtr, &r);
            refused = (int)r;
            return (int)fed;
        }

        /// <summary>The tap values of the last evaluation: returns how many there are and writes at most the shorter span's length.</summary>
        public int ReadTaps(Span<uint> taps, Span<BrainValue> values)
        {
            int cap = Math.Min(taps.Length, values.Length);
            fixed (uint* t = taps)
            fixed (BrainValue* v = values)
                return (int)BrainRigC.brain_rig_read_taps(NativePtr, t, v, (uint)cap);
        }

        /// <summary>The joint pose matrices (16 floats per joint) of the last good evaluation; returns the joint count.</summary>
        public int GetJointPoseMatrices(Span<float> matrices)
        {
            fixed (float* p = matrices)
                return (int)BrainRigC.brain_rig_joint_pose_matrices_f(NativePtr, p, (uint)(matrices.Length / 16));
        }

        /// <summary>The joint pose matrices widened to double; returns the joint count.</summary>
        public int GetJointPoseMatrices(Span<double> matrices)
        {
            fixed (double* p = matrices)
                return (int)BrainRigC.brain_rig_joint_pose_matrices_d(NativePtr, p, (uint)(matrices.Length / 16));
        }

        /// <summary>The joints' rest matrices (16 floats per joint); returns the joint count. Allocates in native code.</summary>
        public int GetJointRestMatrices(Span<float> matrices)
        {
            fixed (float* p = matrices)
                return (int)BrainRigC.brain_rig_joint_rest_matrices_f(NativePtr, p, (uint)(matrices.Length / 16));
        }

        /// <summary>Writes one element of <paramref name="kind"/> at <paramref name="value"/> to host input <paramref name="input"/> outside a tick.</summary>
        public bool SetInput(uint input, RigHostValueKind kind, void* value) =>
            BrainRigC.brain_rig_set_input(NativePtr, input, (byte)kind, value) != 0;

        /// <summary>Writes a double host input.</summary>
        public bool SetInput(uint input, double value) => SetInput(input, RigHostValueKind.Double, &value);

        /// <summary>Hands host input <paramref name="input"/> back to the value the rig holds without a push.</summary>
        public bool ResetInput(uint input) => BrainRigC.brain_rig_reset_input(NativePtr, input) != 0;

        /// <summary>Ends a push of <see cref="SetInput(uint, RigHostValueKind, void*)"/> and <see cref="ResetInput"/> calls.</summary>
        public void CommitInputs() => BrainRigC.brain_rig_commit_inputs(NativePtr);

        /// <summary>
        /// After <see cref="BrainInstance.Restore(ReadOnlySpan{byte})"/>, for a host that
        /// evaluates the rig before the next tick: resets the inputs the restore queued and
        /// commits. Returns how many it reset.
        /// </summary>
        public int ApplyPendingResets(BrainInstance brain) =>
            (int)BrainRigC.brain_rig_apply_pending_resets(NativePtr, brain.NativePtr);

        /// <summary>Rig writes refused since open or <see cref="ClearErrors"/>.</summary>
        public ulong FailureCount => BrainRigC.brain_rig_failure_count(NativePtr);
        /// <summary>Commits that reached the rig.</summary>
        public ulong CommitCount => BrainRigC.brain_rig_commit_count(NativePtr);
        /// <summary>The reason of the last refused write; empty when none. Allocates a string.</summary>
        public string LastError => NativeText.FromUtf8(BrainRigC.brain_rig_last_error(NativePtr)) ?? string.Empty;
        public void ClearErrors() => BrainRigC.brain_rig_clear_errors(NativePtr);

        /// <summary>Closes the rig once every <see cref="BrainInstance"/> created with it is disposed.</summary>
        public void Dispose() => _handle.Dispose();
    }
}
