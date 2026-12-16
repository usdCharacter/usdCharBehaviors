#nullable enable
using System;
using System.Runtime.InteropServices;

namespace UsdBrain.Interop
{
    /// <summary>
    /// brain_host as laid out in C: struct_size first, then ctx, then one function pointer
    /// per callback in header order. Blittable; the callbacks are raw function pointers
    /// (from <see cref="Marshal.GetFunctionPointerForDelegate{TDelegate}(TDelegate)"/>), and
    /// IntPtr.Zero means NULL. Set <see cref="StructSize"/> to <see cref="CurrentSize"/>;
    /// a library older than this struct reads only the callbacks it knows, and one newer
    /// takes the callbacks past it as NULL.
    /// </summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct BrainHost
    {
        public uint StructSize;
        public IntPtr Ctx;
        public IntPtr SetRigInput;
        public IntPtr ResetRigInput;
        public IntPtr CommitRigInputs;
        public IntPtr QuerySensor;
        public IntPtr EmitEvent;
        public IntPtr MoveCapsule;
        /// <summary>Appended after the first version of brain_host.</summary>
        public IntPtr DragReleased;
        /// <summary>Appended in API version 2: move_capsule with the output's index.</summary>
        public IntPtr MoveCapsuleOutput;

        /// <summary>sizeof(brain_host) with every callback this binding knows.</summary>
        public static uint CurrentSize => (uint)Marshal.SizeOf<BrainHost>();

        /// <summary>The size of the first version of brain_host (through move_capsule), the smallest brain_create accepts.</summary>
        public static uint FirstVersionSize => (uint)Marshal.OffsetOf<BrainHost>(nameof(DragReleased));
    }

    /// <summary>int (*set_rig_input)(void *ctx, uint32_t input, uint8_t host_kind, const void *value)</summary>
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public unsafe delegate int SetRigInputCallback(IntPtr ctx, uint input, byte hostKind, void* value);

    /// <summary>int (*reset_rig_input)(void *ctx, uint32_t input)</summary>
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public delegate int ResetRigInputCallback(IntPtr ctx, uint input);

    /// <summary>void (*commit_rig_inputs)(void *ctx)</summary>
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public delegate void CommitRigInputsCallback(IntPtr ctx);

    /// <summary>int (*query_sensor)(void *ctx, uint32_t sensor, brain_value *result, float *confidence)</summary>
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public unsafe delegate int QuerySensorCallback(IntPtr ctx, uint sensor, BrainValue* result, float* confidence);

    /// <summary>void (*emit_event)(void *ctx, uint32_t event, uint8_t phase, const brain_value *payload, size_t payload_count)</summary>
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public unsafe delegate void EmitEventCallback(IntPtr ctx, uint evt, byte phase, BrainValue* payload, UIntPtr payloadCount);

    /// <summary>void (*move_capsule)(void *ctx, const float velocity[3], float dt)</summary>
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public unsafe delegate void MoveCapsuleCallback(IntPtr ctx, float* velocity, float dt);

    /// <summary>void (*move_capsule_output)(void *ctx, uint32_t output, const float velocity[3], float dt)</summary>
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public unsafe delegate void MoveCapsuleOutputCallback(IntPtr ctx, uint output, float* velocity, float dt);

    /// <summary>void (*drag_released)(void *ctx, uint32_t rig_input, const brain_value *value, uint8_t commit)</summary>
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public unsafe delegate void DragReleasedCallback(IntPtr ctx, uint rigInput, BrainValue* value, byte commit);

    /// <summary>
    /// Marks a static method that native code calls through a function pointer. IL2CPP
    /// generates a reverse P/Invoke wrapper for every method carrying an attribute of this
    /// name, whatever its namespace; Mono and CoreCLR ignore it.
    /// </summary>
    [AttributeUsage(AttributeTargets.Method)]
    internal sealed class MonoPInvokeCallbackAttribute : Attribute
    {
        public MonoPInvokeCallbackAttribute(Type delegateType)
        {
            DelegateType = delegateType;
        }

        public Type DelegateType { get; }
    }
}
