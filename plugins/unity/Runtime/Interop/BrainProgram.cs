#nullable enable
using System;
using System.Runtime.InteropServices;
using UsdBrain.Interop;

namespace UsdBrain
{
    /// <summary>An In or Out intent channel of a program.</summary>
    public readonly struct BrainChannelInfo
    {
        public BrainChannelInfo(string label, BrainValueType type, bool isOut)
        {
            Label = label;
            Type = type;
            IsOut = isOut;
        }

        public string Label { get; }
        public BrainValueType Type { get; }
        /// <summary>True for an Out channel (read with <see cref="BrainInstance.GetOutChannel"/>); false for an In channel (pushed).</summary>
        public bool IsOut { get; }
    }

    /// <summary>A tap: the rig op output it reads, the slot it fills and the value type it takes.</summary>
    public readonly struct BrainTapInfo
    {
        public BrainTapInfo(string label, uint rigOutput, uint slot, BrainValueType type)
        {
            Label = label;
            RigOutput = rigOutput;
            Slot = slot;
            Type = type;
        }

        public string Label { get; }
        public uint RigOutput { get; }
        public uint Slot { get; }
        public BrainValueType Type { get; }
    }

    /// <summary>A program output (rig binding, layer drive, event or locomotion).</summary>
    public readonly struct BrainOutputInfo
    {
        public BrainOutputInfo(string label, BrainOutputKind kind, double clipLength)
        {
            Label = label;
            Kind = kind;
            ClipLength = clipLength;
        }

        public string Label { get; }
        public BrainOutputKind Kind { get; }
        /// <summary>The length in seconds of the clip a layer drive plays; 0 without a clip (or with a library that does not report it).</summary>
        public double ClipLength { get; }
    }

    /// <summary>What a host needs to answer query_sensor for one sensor.</summary>
    public readonly struct BrainSensorInfo
    {
        public BrainSensorInfo(string label, BrainSensorKind kind, float range, float fov, uint originInput,
                               BrainValueType resultType, uint periodTicks, string[] filterTags)
        {
            Label = label;
            Kind = kind;
            Range = range;
            Fov = fov;
            OriginInput = originInput;
            ResultType = resultType;
            PeriodTicks = periodTicks;
            FilterTags = filterTags;
        }

        public string Label { get; }
        public BrainSensorKind Kind { get; }
        /// <summary>Metres.</summary>
        public float Range { get; }
        /// <summary>Degrees.</summary>
        public float Fov { get; }
        /// <summary>The rig host input of the sensor's origin, or <see cref="BrainC.None"/>.</summary>
        public uint OriginInput { get; }
        /// <summary>The type an answer must have; any other is dropped.</summary>
        public BrainValueType ResultType { get; }
        /// <summary>The brain asks every this many ticks.</summary>
        public uint PeriodTicks { get; }
        public string[] FilterTags { get; }
    }

    /// <summary>A blackboard slot.</summary>
    public readonly struct BrainSlotInfo
    {
        public BrainSlotInfo(string label, BrainValueType type)
        {
            Label = label;
            Type = type;
        }

        public string Label { get; }
        public BrainValueType Type { get; }
    }

    /// <summary>
    /// A loaded .brainexec (brain_program): immutable, shareable by any number of
    /// <see cref="BrainInstance"/>s and threads. Every table is read once, at load, into
    /// the arrays below; look labels up at bind time (the Find methods) and keep the
    /// indices, never per tick. Dispose frees the native handle; instances created from it
    /// stay usable.
    /// </summary>
    public sealed unsafe class BrainProgram : IDisposable
    {
        readonly BrainProgramHandle _handle;

        BrainProgram(BrainProgramHandle handle)
        {
            _handle = handle;
            IntPtr p = handle.DangerousGetHandle();
            TickRate = BrainC.brain_program_tick_rate(p);
            Seed = BrainC.brain_program_seed(p);
            RigHash = BrainC.brain_program_rig_hash(p);
            RigexecFormat = BrainC.brain_program_rigexec_format(p);
            RegistryAbi = BrainC.brain_program_registry_abi(p);

            Channels = new BrainChannelInfo[BrainC.brain_program_channel_count(p)];
            for (uint i = 0; i < Channels.Length; ++i)
                Channels[i] = new BrainChannelInfo(Label(BrainC.brain_program_channel_label(p, i)),
                                                   (BrainValueType)BrainC.brain_program_channel_type(p, i),
                                                   BrainC.brain_program_channel_is_out(p, i) != 0);
            Sources = new string[BrainC.brain_program_source_count(p)];
            for (uint i = 0; i < Sources.Length; ++i)
                Sources[i] = Label(BrainC.brain_program_source_label(p, i));
            Taps = new BrainTapInfo[BrainC.brain_program_tap_count(p)];
            for (uint i = 0; i < Taps.Length; ++i)
                Taps[i] = new BrainTapInfo(Label(BrainC.brain_program_tap_label(p, i)),
                                           BrainC.brain_program_tap_rig_output(p, i),
                                           BrainC.brain_program_tap_slot(p, i),
                                           (BrainValueType)BrainC.brain_program_tap_type(p, i));
            Slots = new BrainSlotInfo[BrainC.brain_program_slot_count(p)];
            for (uint i = 0; i < Slots.Length; ++i)
                Slots[i] = new BrainSlotInfo(Label(BrainC.brain_program_slot_label(p, i)),
                                             (BrainValueType)BrainC.brain_program_slot_type(p, i));
            Machines = new string[BrainC.brain_program_machine_count(p)];
            for (uint i = 0; i < Machines.Length; ++i)
                Machines[i] = Label(BrainC.brain_program_machine_label(p, i));
            States = new string[BrainC.brain_program_state_count(p)];
            for (uint i = 0; i < States.Length; ++i)
                States[i] = Label(BrainC.brain_program_state_label(p, i));
            Sensors = new BrainSensorInfo[BrainC.brain_program_sensor_count(p)];
            for (uint i = 0; i < Sensors.Length; ++i)
            {
                var tags = new string[BrainC.brain_program_sensor_filter_tag_count(p, i)];
                for (uint t = 0; t < tags.Length; ++t)
                    tags[t] = Label(BrainC.brain_program_sensor_filter_tag(p, i, t));
                Sensors[i] = new BrainSensorInfo(Label(BrainC.brain_program_sensor_label(p, i)),
                                                 (BrainSensorKind)BrainC.brain_program_sensor_kind(p, i),
                                                 BrainC.brain_program_sensor_range(p, i),
                                                 BrainC.brain_program_sensor_fov(p, i),
                                                 BrainC.brain_program_sensor_origin_input(p, i),
                                                 (BrainValueType)BrainC.brain_program_sensor_result_type(p, i),
                                                 BrainC.brain_program_sensor_period_ticks(p, i),
                                                 tags);
            }

            // Appended to brain_c.h after its first release: a library built before them
            // lacks the exports, and the program then reports their "none" values.
            var clipLengths = new double[BrainC.brain_program_output_count(p)];
            ManipCommit = BrainManipCommit.None;
            ManipLayerInput = BrainC.None;
            try
            {
                ManipCommit = (BrainManipCommit)BrainC.brain_program_manip_commit(p);
                ManipLayerInput = BrainC.brain_program_manip_layer_input(p);
                ManipPauseWhileHeld = BrainC.brain_program_manip_pause_while_held(p) != 0;
                InnerRate = BrainC.brain_program_inner_rate(p);
                for (uint i = 0; i < clipLengths.Length; ++i)
                    clipLengths[i] = BrainC.brain_program_output_clip_length(p, i);
                HasManipulationApi = true;
            }
            catch (EntryPointNotFoundException)
            {
                HasManipulationApi = false;
            }
            Outputs = new BrainOutputInfo[clipLengths.Length];
            for (uint i = 0; i < Outputs.Length; ++i)
                Outputs[i] = new BrainOutputInfo(Label(BrainC.brain_program_output_label(p, i)),
                                                 (BrainOutputKind)BrainC.brain_program_output_kind(p, i),
                                                 clipLengths[i]);
        }

        static string Label(IntPtr text) => NativeText.FromUtf8(text) ?? string.Empty;

        /// <summary>Loads a .brainexec image; the bytes are not kept. Throws <see cref="BrainException"/> with the library's reason for a refused file.</summary>
        public static BrainProgram Load(ReadOnlySpan<byte> bytes)
        {
            if (!TryLoad(bytes, out BrainProgram? program, out string error))
                throw new BrainException(error);
            return program!;
        }

        /// <summary>Loads a .brainexec image; false with the library's reason for a refused file.</summary>
        public static bool TryLoad(ReadOnlySpan<byte> bytes, out BrainProgram? program, out string error)
        {
            program = null;
            IntPtr native;
            IntPtr nativeError;
            fixed (byte* p = bytes)
                native = BrainC.brain_load(p, (UIntPtr)bytes.Length, out nativeError);
            if (native == IntPtr.Zero)
            {
                error = NativeText.TakeError(nativeError, "the .brainexec was refused");
                return false;
            }
            if (nativeError != IntPtr.Zero)
                BrainC.brain_free_string(nativeError);
            program = new BrainProgram(new BrainProgramHandle(native));
            error = string.Empty;
            return true;
        }

        /// <summary>The native handle. Valid until <see cref="Dispose"/>.</summary>
        public BrainProgramHandle Handle => _handle;

        /// <summary>The brain_program pointer, for the raw <see cref="BrainC"/> functions.</summary>
        public IntPtr NativePtr
        {
            get
            {
                if (_handle.IsClosed)
                    throw new ObjectDisposedException(nameof(BrainProgram));
                return _handle.DangerousGetHandle();
            }
        }

        /// <summary>Ticks per second.</summary>
        public double TickRate { get; }
        /// <summary>Seconds per tick: 1 / <see cref="TickRate"/>.</summary>
        public double TickPeriod => TickRate > 0 ? 1.0 / TickRate : 0;
        /// <summary>The authored seed (BrainRoot brain:seed).</summary>
        public ulong Seed { get; }
        /// <summary>The rig pin: table hash (0 when compiled against no rig), .rigexec format version and op registry ABI.</summary>
        public ulong RigHash { get; }
        public uint RigexecFormat { get; }
        public uint RegistryAbi { get; }

        public BrainChannelInfo[] Channels { get; }
        public string[] Sources { get; }
        public BrainTapInfo[] Taps { get; }
        public BrainOutputInfo[] Outputs { get; }
        public BrainSensorInfo[] Sensors { get; }
        public BrainSlotInfo[] Slots { get; }
        public string[] Machines { get; }
        /// <summary>States, numbered program-wide as <see cref="BrainInstance.GetActiveState"/> returns them.</summary>
        public string[] States { get; }

        /// <summary>True when the library reports direct manipulation, the inner rate and clip lengths (brain_program_manip_* and the rest).</summary>
        public bool HasManipulationApi { get; }
        public BrainManipCommit ManipCommit { get; }
        public uint ManipLayerInput { get; }
        public bool ManipPauseWhileHeld { get; }
        /// <summary>BrainRoot brain:innerRate in Hz; 0 for none.</summary>
        public double InnerRate { get; }

        /// <summary>The index of the first channel labelled <paramref name="label"/>, or <see cref="BrainC.None"/>.</summary>
        public uint FindChannel(string label) => Find(label, 0);
        /// <summary>The index of the first source labelled <paramref name="label"/>, or <see cref="BrainC.None"/>.</summary>
        public uint FindSource(string label) => Find(label, 1);
        /// <summary>The index of the first slot labelled <paramref name="label"/>, or <see cref="BrainC.None"/>.</summary>
        public uint FindSlot(string label) => Find(label, 2);

        /// <summary>The index of the first output labelled <paramref name="label"/>, or <see cref="BrainC.None"/>.</summary>
        public uint FindOutput(string label)
        {
            for (uint i = 0; i < Outputs.Length; ++i)
                if (Outputs[i].Label == label)
                    return i;
            return BrainC.None;
        }

        /// <summary>The index of the first sensor labelled <paramref name="label"/>, or <see cref="BrainC.None"/>.</summary>
        public uint FindSensor(string label)
        {
            for (uint i = 0; i < Sensors.Length; ++i)
                if (Sensors[i].Label == label)
                    return i;
            return BrainC.None;
        }

        /// <summary>The index of the first machine labelled <paramref name="label"/>, or <see cref="BrainC.None"/>.</summary>
        public uint FindMachine(string label) => Array.IndexOf(Machines, label) is int i && i >= 0 ? (uint)i : BrainC.None;

        uint Find(string label, int table)
        {
            byte[] utf8 = NativeText.ToUtf8(label);
            fixed (byte* p = utf8)
            {
                switch (table)
                {
                    case 0: return BrainC.brain_program_find_channel(NativePtr, p);
                    case 1: return BrainC.brain_program_find_source(NativePtr, p);
                    default: return BrainC.brain_program_find_slot(NativePtr, p);
                }
            }
        }

        /// <summary>
        /// brain_program_check_rig: true when this program may run against a rig with that
        /// table hash, .rigexec format and registry ABI. A hash of 0 says no rig is bound.
        /// </summary>
        public bool CheckRig(ulong rigHash, uint rigexecFormat, uint registryAbi, out string error)
        {
            int ok = BrainC.brain_program_check_rig(NativePtr, rigHash, rigexecFormat, registryAbi, out IntPtr nativeError);
            error = ok != 0 ? string.Empty : NativeText.TakeError(nativeError, "the program does not fit that rig");
            if (ok != 0 && nativeError != IntPtr.Zero)
                BrainC.brain_free_string(nativeError);
            return ok != 0;
        }

        /// <summary>
        /// brain_hash_rig_table over a rig's host inputs (names and RigExecHostValueKind numbers,
        /// in index order) and its published op output names (in index order).
        /// </summary>
        public static ulong HashRigTable(string[] inputNames, byte[] inputKinds, string[] opOutputNames)
        {
            if (inputNames.Length != inputKinds.Length)
                throw new ArgumentException("one kind per input name is needed", nameof(inputKinds));
            int total = inputNames.Length + opOutputNames.Length;
            var pins = new GCHandle[total];
            var pointers = new IntPtr[Math.Max(total, 1)];
            try
            {
                for (int i = 0; i < total; ++i)
                {
                    string name = i < inputNames.Length ? inputNames[i] : opOutputNames[i - inputNames.Length];
                    pins[i] = GCHandle.Alloc(NativeText.ToUtf8(name), GCHandleType.Pinned);
                    pointers[i] = pins[i].AddrOfPinnedObject();
                }
                fixed (IntPtr* names = pointers)
                fixed (byte* kinds = inputKinds)
                {
                    return BrainC.brain_hash_rig_table(names, kinds, (UIntPtr)inputNames.Length,
                                                       names + inputNames.Length, (UIntPtr)opOutputNames.Length);
                }
            }
            finally
            {
                for (int i = 0; i < total; ++i)
                    if (pins[i].IsAllocated)
                        pins[i].Free();
            }
        }

        /// <summary>The C API version of the loaded library (brain_api_version).</summary>
        public static uint LibraryApiVersion => BrainC.brain_api_version();
        /// <summary>The .brainexec format version the loaded library reads (brain_format_version).</summary>
        public static uint LibraryFormatVersion => BrainC.brain_format_version();

        /// <summary>Frees the native handle. Instances created from this program stay usable.</summary>
        public void Dispose() => _handle.Dispose();
    }
}
