#nullable enable
using System;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace UsdBrain.Interop
{
    /// <summary>Owns a brain_program; releasing it calls brain_program_free.</summary>
    public sealed class BrainProgramHandle : SafeHandleZeroOrMinusOneIsInvalid
    {
        public BrainProgramHandle() : base(true) { }

        internal BrainProgramHandle(IntPtr handle) : base(true)
        {
            SetHandle(handle);
        }

        protected override bool ReleaseHandle()
        {
            BrainC.brain_program_free(handle);
            return true;
        }
    }

    /// <summary>Owns a brain_instance; releasing it calls brain_destroy.</summary>
    public sealed class BrainInstanceHandle : SafeHandleZeroOrMinusOneIsInvalid
    {
        public BrainInstanceHandle() : base(true) { }

        internal BrainInstanceHandle(IntPtr handle) : base(true)
        {
            SetHandle(handle);
        }

        protected override bool ReleaseHandle()
        {
            BrainC.brain_destroy(handle);
            return true;
        }
    }

    /// <summary>Owns a brain_rig; releasing it calls brain_rig_close.</summary>
    public sealed class BrainRigHandle : SafeHandleZeroOrMinusOneIsInvalid
    {
        public BrainRigHandle() : base(true) { }

        internal BrainRigHandle(IntPtr handle) : base(true)
        {
            SetHandle(handle);
        }

        protected override bool ReleaseHandle()
        {
            BrainRigC.brain_rig_close(handle);
            return true;
        }
    }

    /// <summary>Strings across the C boundary: UTF-8 both ways.</summary>
    public static unsafe class NativeText
    {
        /// <summary>The NUL-terminated UTF-8 string at <paramref name="text"/>, or null for a null pointer.</summary>
        public static string? FromUtf8(IntPtr text)
        {
            if (text == IntPtr.Zero)
                return null;
            byte* p = (byte*)text;
            int length = 0;
            while (p[length] != 0)
                ++length;
            return Encoding.UTF8.GetString(p, length);
        }

        /// <summary>
        /// The message of a library error string, which is then freed with brain_free_string.
        /// Returns <paramref name="fallback"/> for a null pointer.
        /// </summary>
        public static string TakeError(IntPtr error, string fallback)
        {
            if (error == IntPtr.Zero)
                return fallback;
            string? text = FromUtf8(error);
            BrainC.brain_free_string(error);
            return string.IsNullOrEmpty(text) ? fallback : text!;
        }

        /// <summary><paramref name="text"/> as NUL-terminated UTF-8 bytes.</summary>
        public static byte[] ToUtf8(string text)
        {
            int count = Encoding.UTF8.GetByteCount(text);
            var bytes = new byte[count + 1];
            Encoding.UTF8.GetBytes(text, 0, text.Length, bytes, 0);
            return bytes;
        }
    }
}
