using System;
using System.Runtime.InteropServices;
using UsdBrain.Interop;

namespace UsdBrain.Tests
{
    /// <summary>
    /// What brain_c API version 2 and the unified rig bridge added, through the raw
    /// P/Invoke layer against the ball fixture: the lookups, the per-output capsule
    /// callback, slot metadata, the snapshot bound, recording and replay, the driver, and
    /// the joint-angle calls (the fixture has no hardware bridge: their refusals).
    /// </summary>
    public static unsafe class ApiVersion2Tests
    {
        static byte* Utf8(string text)
        {
            byte[] bytes = NativeText.ToUtf8(text);
            GCHandle handle = GCHandle.Alloc(bytes, GCHandleType.Pinned);
            return (byte*)handle.AddrOfPinnedObject();
        }

        static int s_capsuleOutputs;
        static uint s_lastCapsuleOutput = BrainC.None;

        static void OnMoveCapsuleOutput(IntPtr ctx, uint output, float* velocity, float dt)
        {
            ++s_capsuleOutputs;
            s_lastCapsuleOutput = output;
        }

        static readonly MoveCapsuleOutputCallback s_moveCapsuleOutput = OnMoveCapsuleOutput;

        [Test]
        public static void ProgramLookups()
        {
            Check.True(BrainC.brain_api_version() >= BrainC.ApiVersion, "the library is not older than the bindings");
            Check.Equal(1, BrainC.brain_api_has(Utf8("brain_snapshot_max_size")), "brain_api_has(brain_snapshot_max_size)");
            Check.Equal(1, BrainC.brain_api_has(Utf8("brain_rig_driver_step")), "brain_api_has(brain_rig_driver_step)");
            Check.Equal(1, BrainC.brain_api_has(Utf8("brain_host.move_capsule_output")), "brain_api_has(callback)");
            Check.Equal(0, BrainC.brain_api_has(Utf8("brain_no_such_function")), "brain_api_has(unknown)");

            using var program = BrainProgram.Load(Env.Fixture("ball.brainexec"));
            IntPtr p = program.NativePtr;
            Check.Equal((byte)0, BrainC.brain_program_up_axis(p), "up axis Y (USD's fallback)");
            Check.Equal(0.01, BrainC.brain_program_meters_per_unit(p), "metersPerUnit 0.01 (USD's fallback)");
            Check.Equal((byte)1, BrainC.brain_program_channel_semantic(p, 0), "Move's semantic");
            float min = 0, max = 0;
            Check.Equal(0, BrainC.brain_program_channel_range(p, 0, &min, &max), "Move has no range");
            Check.Equal((byte)1, BrainC.brain_program_source_kind(p, 1), "Ai is an AI source");
            Check.Equal(10, BrainC.brain_program_source_priority(p, 0), "Player's priority");
            Check.Equal(1, BrainC.brain_program_source_enabled(p, 0), "Player starts enabled");
            Check.Equal(0, BrainC.brain_program_source_is_upstream(p, 0), "Player is not upstream");
            Check.Equal((byte)0, BrainC.brain_program_tap_reduce(p, 0), "BallPos keeps the latest");
            Check.Equal(1.0f, BrainC.brain_program_tap_confidence(p, 0), "BallPos's confidence");

            uint started = BrainC.brain_program_find_output(p, Utf8("StartedRolling"));
            uint walk = BrainC.brain_program_find_output(p, Utf8("Walk"));
            Check.Equal(2u, started, "StartedRolling's index");
            Check.Equal(3u, BrainC.brain_program_output_event_window(p, started), "its window, 0.05 s at 60 Hz");
            Check.Equal(2u, BrainC.brain_program_output_payload_count(p, started), "its payload count");
            Check.Equal("ball:roll", NativeText.FromUtf8(BrainC.brain_program_slot_label(p,
                BrainC.brain_program_output_payload_slot(p, started, 1))), "its second payload slot");
            Check.Equal((byte)1, BrainC.brain_program_output_locomotion_mode(p, walk), "Walk is a capsule");
            Check.True(BrainC.brain_program_output_rig_input(p, 0) != BrainC.None, "MoveTx writes a rig input");

            uint main = BrainC.brain_program_find_machine(p, Utf8("Main"));
            Check.Equal(main, BrainC.brain_program_entry_machine(p), "Main is the entry machine");
            Check.Equal(BrainC.None, BrainC.brain_program_machine_parent_state(p, main), "no parent state");
            uint rolling = BrainC.brain_program_find_state(p, main, Utf8("Rolling"));
            Check.Equal(BrainC.brain_program_machine_initial_state(p, main) + 1, rolling, "Idle, then Rolling");
            Check.Equal(main, BrainC.brain_program_state_machine(p, rolling), "Rolling is Main's");
            Check.Equal(BrainC.None, BrainC.brain_program_state_child_machine(p, rolling), "nothing nested");
            Check.Equal(2u, BrainC.brain_program_transition_count(p), "two transitions");
            Check.Equal("Start", NativeText.FromUtf8(BrainC.brain_program_transition_label(p, 0)), "Start");
            Check.Equal(rolling, BrainC.brain_program_transition_target(p, 0), "Start enters Rolling");
        }

        [Test]
        public static void InstanceAndRecording()
        {
            using var program = BrainProgram.Load(Env.Fixture("ball.brainexec"));
            IntPtr p = program.NativePtr;
            BrainHost host = default;
            host.StructSize = BrainHost.CurrentSize;
            host.MoveCapsuleOutput = Marshal.GetFunctionPointerForDelegate(s_moveCapsuleOutput);
            IntPtr brain = BrainC.brain_create(p, &host, 7, out IntPtr error);
            IntPtr replica = BrainC.brain_create(p, null, 7, out IntPtr replicaError);
            Check.True(brain != IntPtr.Zero && replica != IntPtr.Zero, "brain_create");
            BrainC.brain_free_string(error);
            BrainC.brain_free_string(replicaError);

            Check.Equal((float)(1.0 / 60.0), BrainC.brain_get_dt(brain), "brain_get_dt");
            // One hold-only input (900) is held over ticks 3 to 7.
            UIntPtr bound = BrainC.brain_snapshot_max_size(brain, 1);
            Check.Equal(1, BrainC.brain_set_recording(brain, 1), "brain_set_recording");
            Check.Equal(1, BrainC.brain_is_recording(brain), "brain_is_recording");
            s_capsuleOutputs = 0;
            for (int tick = 1; tick <= 12; ++tick)
            {
                BrainValue move = BrainValue.Float2(0.5f, 0.25f);
                BrainC.brain_push_input(brain, 0, &move);
                BrainValue pos = BrainValue.Float3(tick > 6 ? 1.0f : 0.0f, 0, 0);
                BrainC.brain_feed_tap(brain, 0, &pos);
                if (tick == 3)
                    Check.Equal(1, BrainC.brain_set_held(brain, 900, 1), "brain_set_held");
                if (tick == 8)
                    Check.Equal(1, BrainC.brain_set_held(brain, 900, 0), "brain_set_held release");
                BrainC.brain_tick(brain);
                Check.Equal(tick >= 3 && tick < 8 ? 1u : 0u, BrainC.brain_held_rig_inputs(brain, null, 0),
                            "a hold from outside is listed while it lasts");
                Check.True((ulong)BrainC.brain_snapshot(brain, null, UIntPtr.Zero) <= (ulong)bound,
                           "no snapshot exceeds brain_snapshot_max_size");
            }
            Check.Equal(12, s_capsuleOutputs, "move_capsule_output once per tick");
            Check.Equal(4u, s_lastCapsuleOutput, "for the Walk output");
            uint* fired = stackalloc uint[4];
            Check.True(BrainC.brain_get_fired_transitions(brain, fired, 4) <= 1, "brain_get_fired_transitions");
            Check.Equal(0, BrainC.brain_is_blending(brain, 0), "no cross-fade authored");
            ulong written = 0;
            float confidence = 0;
            uint source = 0;
            Check.Equal(1, BrainC.brain_get_slot_meta(brain, 0, &written, &confidence, &source), "brain_get_slot_meta");
            Check.Equal(12UL, written, "Move's slot was written on tick 12");

            ulong count = (ulong)BrainC.brain_recording_count(brain);
            Check.True(count >= 24, "two inputs a tick recorded");
            var events = new BrainInputEvent[count];
            fixed (BrainInputEvent* e = events)
            {
                Check.Equal(count, (ulong)BrainC.brain_read_recording(brain, UIntPtr.Zero, e, (UIntPtr)count),
                            "brain_read_recording");
                for (int tick = 1; tick <= 12; ++tick)
                {
                    Check.Equal(1, BrainC.brain_replay_next_tick(replica, e, (UIntPtr)count), "brain_replay_next_tick");
                    BrainC.brain_tick(replica);
                }
            }
            Check.Equal(48, Marshal.SizeOf<BrainInputEvent>(), "sizeof(brain_input_event)");
            byte[] a = new byte[(ulong)bound], b = new byte[(ulong)bound];
            fixed (byte* pa = a)
            fixed (byte* pb = b)
            {
                ulong na = (ulong)BrainC.brain_snapshot(brain, pa, (UIntPtr)a.Length);
                ulong nb = (ulong)BrainC.brain_snapshot(replica, pb, (UIntPtr)b.Length);
                Check.True(na == nb && a.AsSpan(0, (int)na).SequenceEqual(b.AsSpan(0, (int)nb)),
                           "the replayed instance is in the recorded one's state");
            }
            BrainC.brain_clear_recording(brain);
            Check.Equal(0UL, (ulong)BrainC.brain_recording_count(brain), "brain_clear_recording");
            BrainC.brain_destroy(replica);
            BrainC.brain_destroy(brain);
        }

        [Test]
        public static void RigBridgeAdditions()
        {
            IntPtr error;
            Check.Equal(1, BrainRigC.brain_rig_init_registry(0, out error), "brain_rig_init_registry");
            BrainC.brain_free_string(error);
            using var program = BrainProgram.Load(Env.Fixture("ball.brainexec"));
            using var rig = RigProgram.Open(Env.Fixture("ball.rigexec"));
            IntPtr r = rig.NativePtr;
            Check.Equal(0u, BrainRigC.brain_rig_windowed_operation_count(r), "no windowed operations");
            BrainRigC.brain_rig_push_history(r);
            uint joints = BrainRigC.brain_rig_joint_count(r);
            double* rest = stackalloc double[(int)joints * 16];
            Check.Equal(joints, BrainRigC.brain_rig_joint_rest_matrices_d(r, rest, joints), "brain_rig_joint_rest_matrices_d");

            BrainHost engine = default;
            engine.StructSize = BrainHost.CurrentSize;
            IntPtr driver = BrainRigC.brain_rig_driver_create(r, program.NativePtr, &engine, 7, out error);
            Check.True(driver != IntPtr.Zero && error == IntPtr.Zero, "brain_rig_driver_create");
            IntPtr brain = BrainRigC.brain_rig_driver_brain(driver);
            Check.True(brain != IntPtr.Zero, "brain_rig_driver_brain");
            Check.Equal(1, BrainRigC.brain_rig_driver_evaluate(driver, out error), "brain_rig_driver_evaluate");
            Check.Equal(2u, BrainRigC.brain_rig_driver_taps_fed(driver), "both taps fed");
            BrainValue move = BrainValue.Float2(1.0f, 0.0f);
            BrainC.brain_push_input(brain, 0, &move);
            Check.Equal(1, BrainRigC.brain_rig_driver_step(driver, out error), "brain_rig_driver_step");
            Check.Equal(1UL, BrainC.brain_tick_count(brain), "one tick");

            // The fixture has no hardware bridge: the reader is refused, and the calls on
            // a NULL reader answer their failure values.
            IntPtr angles = BrainRigC.brain_rig_joint_angles_create(r, program.NativePtr, 0, out error);
            Check.True(angles == IntPtr.Zero && error != IntPtr.Zero, "no bridge 0");
            BrainC.brain_free_string(error);
            double* out3 = stackalloc double[3];
            Check.Equal(0u, BrainRigC.brain_rig_joint_angles_count(IntPtr.Zero), "brain_rig_joint_angles_count(NULL)");
            Check.Equal(0, BrainRigC.brain_rig_joint_angles_read(IntPtr.Zero, r, brain, out3, 3), "read(NULL)");
            Check.Equal(0, BrainRigC.brain_rig_joint_angles_publish(IntPtr.Zero, r, brain, IntPtr.Zero), "publish(NULL)");
            BrainRigC.brain_rig_joint_angles_destroy(IntPtr.Zero);
            BrainRigC.brain_rig_driver_destroy(driver);
        }
    }
}
