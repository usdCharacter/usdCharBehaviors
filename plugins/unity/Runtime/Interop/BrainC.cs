#nullable enable
using System;
using System.Runtime.InteropServices;

namespace UsdBrain.Interop
{
    /// <summary>The name P/Invoke loads: the package's single native library.</summary>
    public static class BrainLibrary
    {
#if (UNITY_IOS || UNITY_TVOS || UNITY_WEBGL) && !UNITY_EDITOR
        /// <summary>Statically linked into the player on iOS, tvOS and WebGL.</summary>
        public const string Name = "__Internal";
#else
        /// <summary>
        /// The usdBrain package's brain_rig_c library (brain_c.h and the rig bridge
        /// brain_rig_c.h): brain_rig_c.dll, libbrain_rig_c.so or libbrain_rig_c.dylib.
        /// </summary>
        public const string Name = "brain_rig_c";
#endif
    }

    /// <summary>
    /// Every function of brain_c.h, declared as C declares it: cdecl, handles as IntPtr,
    /// size_t as UIntPtr, strings in as NUL-terminated UTF-8 bytes, strings out as IntPtr
    /// (an error string is freed with <see cref="brain_free_string"/>), values as
    /// <see cref="BrainValue"/> pointers. All signatures are blittable, so no marshalling
    /// stub runs and nothing is allocated per call. The managed API over these is
    /// <see cref="BrainProgram"/> and <see cref="BrainInstance"/>; the header is the
    /// reference for what each function does.
    /// </summary>
    public static unsafe class BrainC
    {
        public const uint None = 0xffffffffu;
        /// <summary>BRAIN_C_API_VERSION of the brain_c.h these bindings follow.</summary>
        public const uint ApiVersion = 2;

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_api_version();
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_format_version();

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_load(byte* bytes, UIntPtr size, out IntPtr error);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern void brain_program_free(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern void brain_free_string(IntPtr text);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern ulong brain_program_rig_hash(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_rigexec_format(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_registry_abi(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern double brain_program_tick_rate(IntPtr program);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern ulong brain_hash_rig_table(IntPtr* inputNames, byte* inputKinds, UIntPtr inputCount,
                                                        IntPtr* opOutputNames, UIntPtr opOutputCount);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_program_check_rig(IntPtr program, ulong rigHash, uint rigexecFormat,
                                                         uint registryAbi, out IntPtr error);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_channel_count(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_find_channel(IntPtr program, byte* label);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_program_channel_label(IntPtr program, uint channel);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern byte brain_program_channel_type(IntPtr program, uint channel);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_program_channel_is_out(IntPtr program, uint channel);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_source_count(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_find_source(IntPtr program, byte* label);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_program_source_label(IntPtr program, uint source);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_tap_count(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_tap_rig_output(IntPtr program, uint tap);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_tap_slot(IntPtr program, uint tap);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_program_tap_label(IntPtr program, uint tap);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_output_count(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_program_output_label(IntPtr program, uint output);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern byte brain_program_output_kind(IntPtr program, uint output);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_sensor_count(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_slot_count(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_find_slot(IntPtr program, byte* label);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern byte brain_program_slot_type(IntPtr program, uint slot);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_program_slot_label(IntPtr program, uint slot);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_machine_count(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_program_machine_label(IntPtr program, uint machine);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_state_count(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_program_state_label(IntPtr program, uint state);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_create(IntPtr program, BrainHost* host, ulong seed, out IntPtr error);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern void brain_destroy(IntPtr brain);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_push_input(IntPtr brain, uint channel, BrainValue* value);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_push_input_from(IntPtr brain, uint channel, uint source, BrainValue* value);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_push_drag(IntPtr brain, uint rigInput, BrainValue* value, int held);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_feed_tap(IntPtr brain, uint tap, BrainValue* value);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_set_source_enabled(IntPtr brain, uint source, int enabled);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_get_source_enabled(IntPtr brain, uint source);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_set_held(IntPtr brain, uint rigInput, int held);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_held_rig_inputs(IntPtr brain, uint* inputs, uint cap);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_set_upstream(IntPtr brain, uint source, IntPtr mind, out IntPtr error);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern void brain_tick(IntPtr brain);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern ulong brain_tick_count(IntPtr brain);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_is_failed(IntPtr brain);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_last_error(IntPtr brain);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_get_slot(IntPtr brain, uint slot, BrainValue* value);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_get_out_channel(IntPtr brain, uint channel, BrainValue* value);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_get_active_state(IntPtr brain, uint machine);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern UIntPtr brain_snapshot(IntPtr brain, byte* output, UIntPtr cap);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_restore(IntPtr brain, byte* input, UIntPtr size);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_pending_rig_resets(IntPtr brain, uint* inputs, uint cap);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern ulong brain_program_seed(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern byte brain_program_tap_type(IntPtr program, uint tap);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_program_sensor_label(IntPtr program, uint sensor);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern byte brain_program_sensor_kind(IntPtr program, uint sensor);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern float brain_program_sensor_range(IntPtr program, uint sensor);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern float brain_program_sensor_fov(IntPtr program, uint sensor);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_sensor_origin_input(IntPtr program, uint sensor);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern byte brain_program_sensor_result_type(IntPtr program, uint sensor);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_sensor_period_ticks(IntPtr program, uint sensor);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_sensor_filter_tag_count(IntPtr program, uint sensor);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_program_sensor_filter_tag(IntPtr program, uint sensor, uint tag);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern byte brain_program_manip_commit(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_manip_layer_input(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_program_manip_pause_while_held(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern double brain_program_inner_rate(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern double brain_program_output_clip_length(IntPtr program, uint output);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_get_clip_time(IntPtr brain, uint output, double* seconds);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_get_last_rig_write(IntPtr brain, uint rigInput, BrainValue* value);
        // The robot path (hardware bridges and joint loops). Bound for completeness; the
        // Unity components do not use it.
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_bridge_count(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_program_bridge_label(IntPtr program, uint bridge);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern double brain_program_bridge_rate(IntPtr program, uint bridge);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_bridge_joint_count(IntPtr program, uint bridge);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_program_bridge_hardware_joint(IntPtr program, uint bridge, uint joint);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern byte brain_program_bridge_joint_source(IntPtr program, uint bridge, uint joint);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_bridge_joint_index(IntPtr program, uint bridge, uint joint);

        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_joint_loop_create(IntPtr program, uint bridge, out IntPtr error);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern void brain_joint_loop_destroy(IntPtr loop);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_joint_loop_joint_count(IntPtr loop);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_joint_loop_publish(IntPtr loop, ulong tick, double* targets, uint count);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern byte brain_joint_loop_step(IntPtr loop, double dt, double* positions, double* velocities,
                                                        double* efforts, double* commandPositions,
                                                        double* commandVelocities, double* commandEfforts,
                                                        byte* commandModes, uint count);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern void brain_joint_loop_set_estop(IntPtr loop, int requested);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_joint_loop_reset(IntPtr loop, double* positions, double* efforts, uint count);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern byte brain_joint_loop_trip(IntPtr loop);

        // ---- API version 2 ----------------------------------------------------------------
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_api_has(byte* name);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern byte brain_program_up_axis(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern double brain_program_meters_per_unit(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern byte brain_program_channel_semantic(IntPtr program, uint channel);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_program_channel_range(IntPtr program, uint channel, float* min, float* max);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern byte brain_program_source_kind(IntPtr program, uint source);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_program_source_priority(IntPtr program, uint source);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_program_source_enabled(IntPtr program, uint source);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_program_source_is_upstream(IntPtr program, uint source);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern byte brain_program_tap_reduce(IntPtr program, uint tap);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern float brain_program_tap_confidence(IntPtr program, uint tap);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_find_output(IntPtr program, byte* label);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_output_rig_input(IntPtr program, uint output);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_output_event_window(IntPtr program, uint output);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_output_payload_count(IntPtr program, uint output);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_output_payload_slot(IntPtr program, uint output, uint k);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern byte brain_program_output_locomotion_mode(IntPtr program, uint output);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_entry_machine(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_find_machine(IntPtr program, byte* label);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_machine_parent_state(IntPtr program, uint machine);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_machine_initial_state(IntPtr program, uint machine);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_state_machine(IntPtr program, uint state);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_state_child_machine(IntPtr program, uint state);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_find_state(IntPtr program, uint machine, byte* label);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_transition_count(IntPtr program);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr brain_program_transition_label(IntPtr program, uint transition);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_program_transition_target(IntPtr program, uint transition);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint brain_get_fired_transitions(IntPtr brain, uint* transitions, uint cap);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_is_blending(IntPtr brain, uint machine);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_get_slot_meta(IntPtr brain, uint slot, ulong* tick, float* confidence, uint* source);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern float brain_get_dt(IntPtr brain);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern UIntPtr brain_snapshot_max_size(IntPtr brain, uint dragOnlyInputs);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_set_recording(IntPtr brain, int on);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_is_recording(IntPtr brain);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern UIntPtr brain_recording_count(IntPtr brain);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern UIntPtr brain_read_recording(IntPtr brain, UIntPtr first, BrainInputEvent* events, UIntPtr cap);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern void brain_clear_recording(IntPtr brain);
        [DllImport(BrainLibrary.Name, CallingConvention = CallingConvention.Cdecl)]
        public static extern int brain_replay_next_tick(IntPtr brain, BrainInputEvent* events, UIntPtr count);
    }

    /// <summary>
    /// brain_input_event: one recorded input (48 bytes, explicit offsets as the header
    /// gives them).
    /// </summary>
    [StructLayout(LayoutKind.Explicit, Size = 48)]
    public struct BrainInputEvent
    {
        /// <summary>A brain_input_event_kind: input, drag, tap, sensor answer, source switch.</summary>
        [FieldOffset(0)] public byte Kind;
        [FieldOffset(4)] public uint Index;
        [FieldOffset(8)] public ulong Tick;
        [FieldOffset(16)] public uint Source;
        [FieldOffset(20)] public float Confidence;
        [FieldOffset(24)] public BrainValue Value;
    }
}
