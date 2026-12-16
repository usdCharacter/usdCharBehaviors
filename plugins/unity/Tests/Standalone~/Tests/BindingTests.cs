using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using UsdBrain.Interop;

namespace UsdBrain.Tests
{
    /// <summary>The raw P/Invoke layer: layout, versions, and every function called directly.</summary>
    public static unsafe class BindingTests
    {
        /// <summary>brain_value and brain_host as C lays them out, checked against the C compiler's own sizeof / offsetof.</summary>
        [Test]
        public static void StructLayoutsMatchC()
        {
            Check.Equal(24, Marshal.SizeOf<BrainValue>(), "sizeof(brain_value)");
            Check.Equal(24, sizeof(BrainValue), "unmanaged sizeof(brain_value)");
            Check.Equal(0, (int)Marshal.OffsetOf<BrainValue>(nameof(BrainValue.Type)), "offsetof(type)");
            Check.Equal(4, (int)Marshal.OffsetOf<BrainValue>(nameof(BrainValue.I)), "offsetof(i)");
            Check.Equal(8, (int)Marshal.OffsetOf<BrainValue>(nameof(BrainValue.F0)), "offsetof(f[0])");
            Check.Equal(12, (int)Marshal.OffsetOf<BrainValue>(nameof(BrainValue.F1)), "offsetof(f[1])");
            Check.Equal(16, (int)Marshal.OffsetOf<BrainValue>(nameof(BrainValue.F2)), "offsetof(f[2])");
            Check.Equal(20, (int)Marshal.OffsetOf<BrainValue>(nameof(BrainValue.F3)), "offsetof(f[3])");
            Check.Equal(40, Marshal.SizeOf<RigTrs>(), "sizeof(RigTrs)");

            int p = IntPtr.Size;
            Check.Equal(0, (int)Marshal.OffsetOf<BrainHost>(nameof(BrainHost.StructSize)), "offsetof(struct_size)");
            Check.Equal(p, (int)Marshal.OffsetOf<BrainHost>(nameof(BrainHost.Ctx)), "offsetof(ctx)");
            string[] callbacks = { nameof(BrainHost.SetRigInput), nameof(BrainHost.ResetRigInput), nameof(BrainHost.CommitRigInputs),
                                   nameof(BrainHost.QuerySensor), nameof(BrainHost.EmitEvent), nameof(BrainHost.MoveCapsule),
                                   nameof(BrainHost.DragReleased) };
            for (int i = 0; i < callbacks.Length; ++i)
                Check.Equal(2 * p + i * p, (int)Marshal.OffsetOf<BrainHost>(callbacks[i]), "offsetof(" + callbacks[i] + ")");
            Check.Equal((uint)(9 * p), BrainHost.CurrentSize, "sizeof(brain_host) with drag_released");
            Check.Equal((uint)(8 * p), BrainHost.FirstVersionSize, "the first version's size");

            // The C compiler's numbers for the brain_c.h the library was built with.
            string layout = RunReference("--layout");
            foreach (string line in layout.Split('\n', StringSplitOptions.RemoveEmptyEntries))
            {
                string[] f = line.Split(' ');
                int value = int.Parse(f[1], System.Globalization.CultureInfo.InvariantCulture);
                switch (f[0])
                {
                    case "sizeof_brain_value": Check.Equal(24, value, "C sizeof(brain_value)"); break;
                    case "offsetof_type": Check.Equal(0, value, "C offsetof(type)"); break;
                    case "offsetof_i": Check.Equal(4, value, "C offsetof(i)"); break;
                    case "offsetof_f": Check.Equal(8, value, "C offsetof(f)"); break;
                    case "offsetof_ctx": Check.Equal((int)Marshal.OffsetOf<BrainHost>("Ctx"), value, "C offsetof(ctx)"); break;
                    case "offsetof_query_sensor": Check.Equal((int)Marshal.OffsetOf<BrainHost>("QuerySensor"), value, "C offsetof(query_sensor)"); break;
                    case "offsetof_move_capsule": Check.Equal((int)Marshal.OffsetOf<BrainHost>("MoveCapsule"), value, "C offsetof(move_capsule)"); break;
                    case "offsetof_drag_released": Check.Equal((int)Marshal.OffsetOf<BrainHost>("DragReleased"), value, "C offsetof(drag_released)"); break;
                    case "sizeof_brain_host":
                        Check.True(value == (int)BrainHost.CurrentSize || value == (int)BrainHost.FirstVersionSize,
                                   "C sizeof(brain_host) is this binding's or the first version's");
                        if (value != (int)BrainHost.CurrentSize)
                            Env.Notes.Add($"the library's brain_c.h has no drag_released (sizeof(brain_host) {value}); the binding's {BrainHost.CurrentSize}-byte host is accepted and drag_released is never called");
                        break;
                }
            }
        }

        /// <summary>sizeof(brain_host) as the C compiler saw the library's brain_c.h.</summary>
        public static int LibraryHostSize()
        {
            foreach (string line in RunReference("--layout").Split('\n', StringSplitOptions.RemoveEmptyEntries))
                if (line.StartsWith("sizeof_brain_host ", StringComparison.Ordinal))
                    return int.Parse(line.Substring(18), System.Globalization.CultureInfo.InvariantCulture);
            throw new AssertionException("brainUnityReference --layout gave no sizeof_brain_host");
        }

        /// <summary>Runs brainUnityReference beside the fixtures with <paramref name="argument"/>; returns its output.</summary>
        public static string RunReference(string argument)
        {
            string exe = Path.Combine(Env.FixtureDir, "..", "brainUnityReference");
            var start = new ProcessStartInfo(exe, argument) { RedirectStandardOutput = true, UseShellExecute = false };
            using Process process = Process.Start(start)!;
            string output = process.StandardOutput.ReadToEnd();
            process.WaitForExit();
            Check.Equal(0, process.ExitCode, "brainUnityReference " + argument);
            return output;
        }

        [Test]
        public static void VersionsAreTheOnesBuiltFor()
        {
            Check.Equal(BrainC.ApiVersion, BrainC.brain_api_version(), "brain_api_version");
            Check.Equal(BrainRigC.ApiVersion, BrainRigC.brain_rig_api_version(), "brain_rig_api_version");
            Check.True(BrainC.brain_format_version() >= 1, "brain_format_version");
            Check.Equal(BrainProgram.LibraryApiVersion, BrainC.brain_api_version(), "managed api version");
            Check.Equal(BrainProgram.LibraryFormatVersion, BrainC.brain_format_version(), "managed format version");
            Check.Equal(RigProgram.LibraryApiVersion, BrainRigC.brain_rig_api_version(), "managed rig api version");
            Check.Equal(77u, BrainRigC.brain_rig_rigexec_format(), "the SDK's .rigexec format");
            Check.Equal(16u, BrainRigC.brain_rig_registry_abi(), "the SDK's registry ABI");
            Check.Equal(RigProgram.RigexecFormat, BrainRigC.brain_rig_rigexec_format(), "managed rigexec format");
            Check.Equal(RigProgram.RegistryAbi, BrainRigC.brain_rig_registry_abi(), "managed registry ABI");
        }

        /// <summary>Refused files come back with the library's message, freed with brain_free_string.</summary>
        [Test]
        public static void RefusalsCarryTheLibrarysMessage()
        {
            byte[] garbage = { 1, 2, 3, 4, 5, 6, 7, 8 };
            var e = Check.Throws<BrainException>(() => BrainProgram.Load(garbage), "garbage .brainexec");
            Check.True(e.Message.Length > 0, "a message");
            Check.True(!BrainProgram.TryLoad(ReadOnlySpan<byte>.Empty, out var none, out string why) && none == null && why.Length > 0,
                       "no bytes");
            var r = Check.Throws<BrainException>(() => RigProgram.Open(garbage), "garbage .rigexec");
            Check.True(r.Message.Length > 0, "a rig message");

            fixed (byte* p = garbage)
            {
                IntPtr program = BrainC.brain_load(p, (UIntPtr)garbage.Length, out IntPtr error);
                Check.True(program == IntPtr.Zero && error != IntPtr.Zero, "brain_load sets *error");
                string? text = NativeText.FromUtf8(error);
                BrainC.brain_free_string(error);
                Check.True(!string.IsNullOrEmpty(text), "error text");
            }
            BrainC.brain_free_string(IntPtr.Zero);
        }

        /// <summary>The program's tables as the fixture brain was authored.</summary>
        [Test]
        public static void ProgramTables()
        {
            using var program = BrainProgram.Load(Env.Fixture("ball.brainexec"));
            Check.Near(60, program.TickRate, 0, "tick rate");
            Check.Equal(7UL, program.Seed, "seed");
            Check.Equal(2, program.Channels.Length, "channels");
            Check.Equal("Move", program.Channels[0].Label, "channel 0");
            Check.Equal(BrainValueType.Float2, program.Channels[0].Type, "Move type");
            Check.True(!program.Channels[0].IsOut && program.Channels[1].IsOut, "Move in, Roll out");
            Check.Equal("Player,Ai", string.Join(",", program.Sources), "sources");
            Check.Equal("BallPos,BallRoll", string.Join(",", program.Taps.Select(t => t.Label)), "taps");
            Check.Equal(BrainValueType.Float3, program.Taps[0].Type, "BallPos type");
            Check.Equal("Main", string.Join(",", program.Machines), "machines");
            Check.Equal("Idle,Rolling", string.Join(",", program.States), "states");
            Check.Equal(0u, program.FindMachine("Main"), "find machine");
            Check.Equal(BrainC.None, program.FindChannel("NoSuchChannel"), "find a missing channel");
            Check.Equal(1u, program.FindSource("Ai"), "find source");
            Check.Equal(program.Slots.ToList().FindIndex(s => s.Label == "ground:dist"), (int)program.FindSlot("ground:dist"), "find slot");
            Check.Equal(1, program.Sensors.Length, "sensors");
            BrainSensorInfo sensor = program.Sensors[0];
            Check.Equal("GroundProbe", sensor.Label, "sensor label");
            Check.Equal(BrainSensorKind.Raycast, sensor.Kind, "sensor kind");
            Check.Near(20, sensor.Range, 0, "range");
            Check.Near(30, sensor.Fov, 0, "fov");
            Check.Equal(BrainValueType.Float, sensor.ResultType, "result type");
            Check.Equal(2u, sensor.PeriodTicks, "period");
            Check.Equal("Ground,Walkable", string.Join(",", sensor.FilterTags), "filter tags");
            Check.Equal(0u, program.FindSensor("GroundProbe"), "find sensor");
            string kinds = string.Join(",", program.Outputs.Select(o => o.Label + ":" + o.Kind));
            Check.Equal("MoveTx:RigBinding,MoveTy:RigBinding,StartedRolling:Event,Stopped:Event,Walk:Locomotion", kinds, "outputs");
            if (!program.HasManipulationApi)
                Env.Notes.Add("the library predates brain_program_manip_*, brain_program_inner_rate and the clip functions; BrainProgram reports their none values");
        }

        /// <summary>The rig's tables, its hash three ways, and the pin check both ways.</summary>
        [Test]
        public static void RigTablesAndThePin()
        {
            using var program = BrainProgram.Load(Env.Fixture("ball.brainexec"));
            using var rig = RigProgram.Open(Env.Fixture("ball.rigexec"));
            Check.Equal("roll,movePosed", string.Join(",", rig.OpOutputNames), "published op outputs");
            Check.True(rig.HostInputNames.Contains(Script.TxInput), "tx is a host input");
            Check.Equal(RigHostValueKind.Double, rig.HostInputKinds[rig.FindHostInput(Script.TxInput)], "tx kind");
            Check.Equal(1u, rig.FindOpOutput("movePosed"), "find op output");
            Check.Equal(BrainC.None, rig.FindOpOutput("nothing"), "find a missing op output");
            Check.True(rig.JointCount > 0, "joints");
            Check.True(rig.JointParents.Count(p => p < 0) >= 1, "a root joint");
            for (int j = 0; j < rig.JointCount; ++j)
                if (rig.JointParents[j] >= 0)
                    Check.True(rig.JointPaths[j].StartsWith(rig.JointPaths[rig.JointParents[j]] + "/", StringComparison.Ordinal),
                               "a parent is a path prefix");

            ulong managed = BrainProgram.HashRigTable(rig.HostInputNames, rig.HostInputKinds.Select(k => (byte)k).ToArray(),
                                                      rig.OpOutputNames);
            Check.Equal(rig.TableHash, managed, "brain_hash_rig_table from C# equals the shim's");
            Check.Equal(program.RigHash, managed, "and the program's pin");
            Check.True(rig.CheckProgram(program, out string error), "the shim's check: " + error);
            Check.True(program.CheckRig(managed, RigProgram.RigexecFormat, RigProgram.RegistryAbi, out error), "the program's check: " + error);
            ulong other = BrainProgram.HashRigTable(rig.HostInputNames, rig.HostInputKinds.Select(k => (byte)k).ToArray(),
                                                    rig.OpOutputNames.Take(1).ToArray());
            Check.True(!program.CheckRig(other, RigProgram.RigexecFormat, RigProgram.RegistryAbi, out error), "another rig is refused");
            Check.True(error.Contains("recompile", StringComparison.Ordinal), "the message says to recompile: " + error);
            Check.True(!program.CheckRig(0, 0, 0, out error) && error.Length > 0, "a rig-pinned program refuses no rig");
            Check.True(!program.CheckRig(managed, RigProgram.RigexecFormat + 1, RigProgram.RegistryAbi, out error), "another format is refused");
        }

        /// <summary>
        /// Every P/Invoke of BrainC and BrainRigC called directly, with live handles and with
        /// NULL ones (the library tolerates NULL everywhere). Functions the loaded library
        /// does not export are listed as notes.
        /// </summary>
        [Test]
        public static void EveryFunctionAnswersDirectly()
        {
            byte[] brainBytes = Env.Fixture("ball.brainexec");
            byte[] rigBytes = Env.Fixture("ball.rigexec");
            IntPtr program, rig, brain, error;
            fixed (byte* b = brainBytes)
                program = BrainC.brain_load(b, (UIntPtr)brainBytes.Length, out error);
            Check.True(program != IntPtr.Zero && error == IntPtr.Zero, "brain_load");
            fixed (byte* r = rigBytes)
                rig = BrainRigC.brain_rig_open(r, (UIntPtr)rigBytes.Length, out error);
            Check.True(rig != IntPtr.Zero && error == IntPtr.Zero, "brain_rig_open");
            Check.Equal(1, BrainRigC.brain_rig_check_program(rig, program, out error), "brain_rig_check_program");
            fixed (byte* b = brainBytes)
                Check.Equal(1, BrainRigC.brain_rig_bind_taps(rig, b, (UIntPtr)brainBytes.Length, out error), "brain_rig_bind_taps");
            Check.Equal(2u, BrainRigC.brain_rig_tap_binding_count(rig), "brain_rig_tap_binding_count");

            BrainHost inner = default, host = default;
            inner.StructSize = BrainHost.CurrentSize;
            host.StructSize = BrainHost.FirstVersionSize - 1;
            Check.Equal(0, BrainRigC.brain_rig_make_host(rig, &inner, &host), "a host smaller than the first version is refused");
            host.StructSize = BrainHost.CurrentSize;
            Check.Equal(1, BrainRigC.brain_rig_make_host(rig, &inner, &host), "brain_rig_make_host");
            Check.True(host.Ctx == rig && host.SetRigInput != IntPtr.Zero && host.MoveCapsule != IntPtr.Zero, "the made host");
            brain = BrainC.brain_create(program, &host, BrainC.brain_program_seed(program), out error);
            Check.True(brain != IntPtr.Zero, "brain_create");
            BrainHost tooSmall = default;
            tooSmall.StructSize = 4;
            IntPtr refused = BrainC.brain_create(program, &tooSmall, 1, out error);
            Check.True(refused == IntPtr.Zero && error != IntPtr.Zero, "brain_create refuses a tiny host");
            BrainC.brain_free_string(error);

            // Program lookups.
            Check.True(BrainC.brain_program_tick_rate(program) == 60, "brain_program_tick_rate");
            Check.True(BrainC.brain_program_rig_hash(program) == BrainRigC.brain_rig_table_hash(rig), "brain_program_rig_hash");
            Check.Equal(77u, BrainC.brain_program_rigexec_format(program), "brain_program_rigexec_format");
            Check.Equal(16u, BrainC.brain_program_registry_abi(program), "brain_program_registry_abi");
            Check.Equal(1, BrainC.brain_program_check_rig(program, BrainRigC.brain_rig_table_hash(rig), 77, 16, out error), "brain_program_check_rig");
            Check.Equal(2u, BrainC.brain_program_channel_count(program), "brain_program_channel_count");
            Check.Equal(BrainC.None, BrainC.brain_program_find_channel(program, null), "brain_program_find_channel(NULL)");
            Check.Equal("Move", NativeText.FromUtf8(BrainC.brain_program_channel_label(program, 0)), "brain_program_channel_label");
            Check.Equal((byte)BrainValueType.Float2, BrainC.brain_program_channel_type(program, 0), "brain_program_channel_type");
            Check.Equal(1, BrainC.brain_program_channel_is_out(program, 1), "brain_program_channel_is_out");
            Check.Equal(2u, BrainC.brain_program_source_count(program), "brain_program_source_count");
            Check.Equal(BrainC.None, BrainC.brain_program_find_source(program, null), "brain_program_find_source(NULL)");
            Check.Equal("Ai", NativeText.FromUtf8(BrainC.brain_program_source_label(program, 1)), "brain_program_source_label");
            Check.Equal(2u, BrainC.brain_program_tap_count(program), "brain_program_tap_count");
            Check.Equal(1u, BrainC.brain_program_tap_rig_output(program, 0), "brain_program_tap_rig_output");
            Check.True(BrainC.brain_program_tap_slot(program, 0) != BrainC.None, "brain_program_tap_slot");
            Check.Equal("BallPos", NativeText.FromUtf8(BrainC.brain_program_tap_label(program, 0)), "brain_program_tap_label");
            Check.Equal((byte)BrainValueType.Float, BrainC.brain_program_tap_type(program, 1), "brain_program_tap_type");
            Check.Equal(5u, BrainC.brain_program_output_count(program), "brain_program_output_count");
            Check.Equal("Walk", NativeText.FromUtf8(BrainC.brain_program_output_label(program, 4)), "brain_program_output_label");
            Check.Equal((byte)BrainOutputKind.Locomotion, BrainC.brain_program_output_kind(program, 4), "brain_program_output_kind");
            Check.Equal(1u, BrainC.brain_program_sensor_count(program), "brain_program_sensor_count");
            uint slots = BrainC.brain_program_slot_count(program);
            Check.True(slots >= 5, "brain_program_slot_count");
            Check.Equal(BrainC.None, BrainC.brain_program_find_slot(program, null), "brain_program_find_slot(NULL)");
            Check.True(NativeText.FromUtf8(BrainC.brain_program_slot_label(program, 0)) == "move", "brain_program_slot_label");
            Check.Equal((byte)BrainValueType.Float2, BrainC.brain_program_slot_type(program, 0), "brain_program_slot_type");
            Check.Equal(1u, BrainC.brain_program_machine_count(program), "brain_program_machine_count");
            Check.Equal("Main", NativeText.FromUtf8(BrainC.brain_program_machine_label(program, 0)), "brain_program_machine_label");
            Check.Equal(2u, BrainC.brain_program_state_count(program), "brain_program_state_count");
            Check.Equal("Rolling", NativeText.FromUtf8(BrainC.brain_program_state_label(program, 1)), "brain_program_state_label");
            Check.Equal(7UL, BrainC.brain_program_seed(program), "brain_program_seed");
            Check.Equal("GroundProbe", NativeText.FromUtf8(BrainC.brain_program_sensor_label(program, 0)), "brain_program_sensor_label");
            Check.Equal((byte)BrainSensorKind.Raycast, BrainC.brain_program_sensor_kind(program, 0), "brain_program_sensor_kind");
            Check.True(BrainC.brain_program_sensor_range(program, 0) == 20, "brain_program_sensor_range");
            Check.True(BrainC.brain_program_sensor_fov(program, 0) == 30, "brain_program_sensor_fov");
            Check.Equal(BrainRigC.brain_rig_find_host_input(rig, Utf8(Script.TxInput)), BrainC.brain_program_sensor_origin_input(program, 0),
                        "brain_program_sensor_origin_input");
            Check.Equal((byte)BrainValueType.Float, BrainC.brain_program_sensor_result_type(program, 0), "brain_program_sensor_result_type");
            Check.Equal(2u, BrainC.brain_program_sensor_period_ticks(program, 0), "brain_program_sensor_period_ticks");
            Check.Equal(2u, BrainC.brain_program_sensor_filter_tag_count(program, 0), "brain_program_sensor_filter_tag_count");
            Check.Equal("Walkable", NativeText.FromUtf8(BrainC.brain_program_sensor_filter_tag(program, 0, 1)), "brain_program_sensor_filter_tag");

            // Instance calls.
            BrainValue move = BrainValue.Float2(2, 0.5f), drag = BrainValue.Float(3), value;
            Check.Equal(1, BrainC.brain_push_input(brain, 0, &move), "brain_push_input");
            Check.Equal(1, BrainC.brain_push_input_from(brain, 0, 1, &move), "brain_push_input_from");
            BrainValue nan = BrainValue.Float2(float.NaN, 0);
            Check.Equal(0, BrainC.brain_push_input(brain, 0, &nan), "a NaN push is refused");
            uint tx = BrainRigC.brain_rig_find_host_input(rig, Utf8(Script.TxInput));
            Check.Equal(1, BrainC.brain_push_drag(brain, tx, &drag, 1), "brain_push_drag");
            BrainValue tap = BrainValue.Float3(0.25f, 0, 0);
            Check.Equal(1, BrainC.brain_feed_tap(brain, 0, &tap), "brain_feed_tap");
            Check.Equal(1, BrainC.brain_set_source_enabled(brain, 1, 1), "brain_set_source_enabled");
            Check.Equal(1, BrainC.brain_get_source_enabled(brain, 1), "brain_get_source_enabled");
            BrainC.brain_set_upstream(brain, 1, IntPtr.Zero, out error);
            if (error != IntPtr.Zero)
                BrainC.brain_free_string(error);
            BrainC.brain_tick(brain);
            Check.Equal(1UL, BrainC.brain_tick_count(brain), "brain_tick_count");
            Check.Equal(0, BrainC.brain_is_failed(brain), "brain_is_failed");
            Check.Equal(string.Empty, NativeText.FromUtf8(BrainC.brain_last_error(brain)), "brain_last_error");
            uint* held = stackalloc uint[4];
            Check.Equal(1u, BrainC.brain_held_rig_inputs(brain, held, 4), "brain_held_rig_inputs");
            Check.Equal(tx, held[0], "the held input");
            Check.Equal(1, BrainC.brain_get_slot(brain, 0, &value), "brain_get_slot");
            Check.True(value.BitwiseEquals(move), "the move slot holds the push");
            Check.Equal(1, BrainC.brain_get_out_channel(brain, 1, &value), "brain_get_out_channel");
            Check.Equal(0u, BrainC.brain_get_active_state(brain, 0), "brain_get_active_state");
            Check.Equal(1u, BrainRigC.brain_rig_commit_count(rig), "brain_rig_commit_count");
            Check.Equal(0UL, BrainRigC.brain_rig_failure_count(rig), "brain_rig_failure_count");
            Check.Equal(1, BrainRigC.brain_rig_execute(rig, out error), "brain_rig_execute");
            Check.Equal(1, BrainRigC.brain_rig_is_valid(rig), "brain_rig_is_valid");
            uint refusedTaps = 99;
            Check.Equal(2u, BrainRigC.brain_rig_feed_taps(rig, brain, &refusedTaps), "brain_rig_feed_taps");
            Check.Equal(0u, refusedTaps, "no tap refused");
            uint* taps = stackalloc uint[4];
            BrainValue* tapValues = stackalloc BrainValue[4];
            Check.Equal(2u, BrainRigC.brain_rig_read_taps(rig, taps, tapValues, 4), "brain_rig_read_taps");
            Check.True(tapValues[0].ValueType == BrainValueType.Float3 && tapValues[0].F0 == 3, "BallPos follows the drag (tx = 3)");

            uint joints = BrainRigC.brain_rig_joint_count(rig);
            var f = new float[joints * 16];
            var d = new double[joints * 16];
            var rest = new float[joints * 16];
            fixed (float* pf = f)
                Check.Equal(joints, BrainRigC.brain_rig_joint_pose_matrices_f(rig, pf, joints), "brain_rig_joint_pose_matrices_f");
            fixed (double* pd = d)
                Check.Equal(joints, BrainRigC.brain_rig_joint_pose_matrices_d(rig, pd, joints), "brain_rig_joint_pose_matrices_d");
            for (int k = 0; k < f.Length; ++k)
                Check.True((double)f[k] == d[k], "the double matrices widen the float ones exactly");
            fixed (float* pr = rest)
                Check.Equal(joints, BrainRigC.brain_rig_joint_rest_matrices_f(rig, pr, joints), "brain_rig_joint_rest_matrices_f");
            Check.True(NativeText.FromUtf8(BrainRigC.brain_rig_joint_path(rig, 0))!.Length > 0, "brain_rig_joint_path");
            Check.True(BrainRigC.brain_rig_joint_parent(rig, 0) == BrainC.None || BrainRigC.brain_rig_joint_parent(rig, 0) < joints,
                       "brain_rig_joint_parent");
            Check.True(BrainRigC.brain_rig_host_input_count(rig) > tx, "brain_rig_host_input_count");
            Check.Equal(Script.TxInput, NativeText.FromUtf8(BrainRigC.brain_rig_host_input_name(rig, tx)), "brain_rig_host_input_name");
            Check.Equal((byte)RigHostValueKind.Double, BrainRigC.brain_rig_host_input_kind(rig, tx), "brain_rig_host_input_kind");
            Check.Equal(2u, BrainRigC.brain_rig_op_output_count(rig), "brain_rig_op_output_count");
            Check.Equal("roll", NativeText.FromUtf8(BrainRigC.brain_rig_op_output_name(rig, 0)), "brain_rig_op_output_name");
            Check.Equal(0u, BrainRigC.brain_rig_find_op_output(rig, Utf8("roll")), "brain_rig_find_op_output");

            // Direct rig writes outside a tick, a refused one, and the error reporting.
            double x = 1.5;
            Check.Equal(1, BrainRigC.brain_rig_set_input(rig, tx, (byte)RigHostValueKind.Double, &x), "brain_rig_set_input");
            Check.Equal(1, BrainRigC.brain_rig_reset_input(rig, tx), "brain_rig_reset_input");
            Check.Equal(0, BrainRigC.brain_rig_set_input(rig, 100000, (byte)RigHostValueKind.Double, &x), "a write past the inputs is refused");
            Check.Equal(1UL, BrainRigC.brain_rig_failure_count(rig), "one refused write counted");
            Check.True(NativeText.FromUtf8(BrainRigC.brain_rig_last_error(rig))!.Contains("host inputs", StringComparison.Ordinal),
                       "brain_rig_last_error says why");
            BrainRigC.brain_rig_clear_errors(rig);
            Check.Equal(0UL, BrainRigC.brain_rig_failure_count(rig), "brain_rig_clear_errors");
            BrainRigC.brain_rig_set_time_moved(rig, 0);
            BrainRigC.brain_rig_commit_inputs(rig);

            // Snapshot, restore and the pending resets.
            UIntPtr need = BrainC.brain_snapshot(brain, null, UIntPtr.Zero);
            var snapshot = new byte[(int)(ulong)need];
            fixed (byte* s = snapshot)
            {
                Check.Equal(need, BrainC.brain_snapshot(brain, s, need), "brain_snapshot");
                BrainValue release = default;
                BrainC.brain_push_drag(brain, tx, &release, 0);
                BrainC.brain_tick(brain);
                Check.Equal(1, BrainC.brain_restore(brain, s, need), "brain_restore");
            }
            uint* pending = stackalloc uint[4];
            BrainC.brain_pending_rig_resets(brain, pending, 4);
            BrainRigC.brain_rig_apply_pending_resets(rig, brain);

            Optional("brain_get_last_rig_write", () =>
            {
                BrainValue last;
                Check.Equal(1, BrainC.brain_get_last_rig_write(brain, tx, &last), "brain_get_last_rig_write");
            });
            Optional("brain_get_clip_time", () =>
            {
                double seconds = -1;
                Check.Equal(0, BrainC.brain_get_clip_time(brain, 0, &seconds), "brain_get_clip_time on a binding without a clip");
            });
            Optional("brain_program_manip_commit", () =>
                Check.Equal((byte)BrainManipCommit.None, BrainC.brain_program_manip_commit(program), "brain_program_manip_commit"));
            Optional("brain_program_manip_layer_input", () =>
                Check.Equal(BrainC.None, BrainC.brain_program_manip_layer_input(program), "brain_program_manip_layer_input"));
            Optional("brain_program_manip_pause_while_held", () =>
                BrainC.brain_program_manip_pause_while_held(program));
            Optional("brain_program_inner_rate", () =>
                Check.True(BrainC.brain_program_inner_rate(program) == 0, "brain_program_inner_rate"));
            Optional("brain_program_output_clip_length", () =>
                Check.True(BrainC.brain_program_output_clip_length(program, 0) == 0, "brain_program_output_clip_length"));

            // The robot path: the fixture has no hardware bridge, so each answers "none".
            Optional("brain_program_bridge_count", () =>
            {
                Check.Equal(0u, BrainC.brain_program_bridge_count(program), "brain_program_bridge_count");
                Check.True(BrainC.brain_program_bridge_label(program, 0) == IntPtr.Zero, "brain_program_bridge_label");
                Check.True(BrainC.brain_program_bridge_rate(program, 0) == 0, "brain_program_bridge_rate");
                Check.Equal(0u, BrainC.brain_program_bridge_joint_count(program, 0), "brain_program_bridge_joint_count");
                Check.True(BrainC.brain_program_bridge_hardware_joint(program, 0, 0) == IntPtr.Zero, "brain_program_bridge_hardware_joint");
                Check.Equal((byte)BrainJointSource.None, BrainC.brain_program_bridge_joint_source(program, 0, 0), "brain_program_bridge_joint_source");
                Check.Equal(BrainC.None, BrainC.brain_program_bridge_joint_index(program, 0, 0), "brain_program_bridge_joint_index");
            });
            Optional("brain_joint_loop_create", () =>
            {
                IntPtr loop = BrainC.brain_joint_loop_create(program, 0, out IntPtr loopError);
                Check.True(loop == IntPtr.Zero && loopError != IntPtr.Zero, "brain_joint_loop_create refuses a bridge out of range");
                BrainC.brain_free_string(loopError);
                double* d4 = stackalloc double[4];
                byte* modes = stackalloc byte[4];
                Check.Equal(0u, BrainC.brain_joint_loop_joint_count(IntPtr.Zero), "brain_joint_loop_joint_count(NULL)");
                Check.Equal(0, BrainC.brain_joint_loop_publish(IntPtr.Zero, 1, d4, 1), "brain_joint_loop_publish(NULL)");
                Check.Equal((byte)BrainTripReason.BadInput,
                            BrainC.brain_joint_loop_step(IntPtr.Zero, 0.001, d4, null, null, d4, d4, d4, modes, 1),
                            "brain_joint_loop_step(NULL)");
                BrainC.brain_joint_loop_set_estop(IntPtr.Zero, 1);
                Check.Equal(0, BrainC.brain_joint_loop_reset(IntPtr.Zero, d4, null, 1), "brain_joint_loop_reset(NULL)");
                Check.Equal((byte)BrainTripReason.None, BrainC.brain_joint_loop_trip(IntPtr.Zero), "brain_joint_loop_trip(NULL)");
                BrainC.brain_joint_loop_destroy(IntPtr.Zero);
            });

            // NULL handles everywhere answer their documented failure values.
            Check.Equal(0u, BrainC.brain_program_channel_count(IntPtr.Zero), "NULL program count");
            Check.Equal((byte)0xff, BrainC.brain_program_channel_type(IntPtr.Zero, 0), "NULL program type");
            Check.True(BrainC.brain_program_channel_label(IntPtr.Zero, 0) == IntPtr.Zero, "NULL program label");
            Check.Equal(0, BrainC.brain_push_input(IntPtr.Zero, 0, &move), "NULL brain push");
            BrainC.brain_tick(IntPtr.Zero);
            Check.Equal(0UL, BrainC.brain_tick_count(IntPtr.Zero), "NULL brain tick count");
            Check.Equal(UIntPtr.Zero, BrainC.brain_snapshot(IntPtr.Zero, null, UIntPtr.Zero), "NULL brain snapshot");
            Check.Equal(0u, BrainRigC.brain_rig_joint_count(IntPtr.Zero), "NULL rig joints");
            Check.Equal(0u, BrainRigC.brain_rig_feed_taps(IntPtr.Zero, brain, null), "NULL rig feed");
            Check.Equal(0, BrainRigC.brain_rig_execute(IntPtr.Zero, out error), "NULL rig execute");
            BrainC.brain_free_string(error);
            Check.True(BrainRigC.brain_rig_open(null, UIntPtr.Zero, out error) == IntPtr.Zero && error != IntPtr.Zero, "brain_rig_open(NULL)");
            BrainC.brain_free_string(error);
            BrainRigC.brain_rig_close(IntPtr.Zero);
            BrainC.brain_destroy(IntPtr.Zero);
            BrainC.brain_program_free(IntPtr.Zero);

            BrainC.brain_destroy(brain);
            BrainC.brain_program_free(program);
            BrainRigC.brain_rig_close(rig);
        }

        static void Optional(string symbol, Action call)
        {
            if (Env.Exports(symbol))
                call();
            else
                Env.Notes.Add(symbol + " is bound but the loaded library does not export it (a brain_c.h newer than the build); not called");
        }

        static byte* Utf8(string text)
        {
            byte[] bytes = NativeText.ToUtf8(text);
            // Pinned for the test's lifetime.
            GCHandle handle = GCHandle.Alloc(bytes, GCHandleType.Pinned);
            return (byte*)handle.AddrOfPinnedObject();
        }
    }
}
