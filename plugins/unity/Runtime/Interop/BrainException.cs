#nullable enable
using System;

namespace UsdBrain
{
    /// <summary>A refusal of the native library: a file it would not load, a rig that does not match, a failed evaluation.</summary>
    public class BrainException : Exception
    {
        public BrainException(string message) : base(message) { }
        public BrainException(string message, Exception inner) : base(message, inner) { }
    }

    /// <summary>
    /// A managed host callback threw during <see cref="BrainInstance.Tick"/>. The exception
    /// was caught before it could reach native code, the callback reported "no answer" or
    /// dropped its output, the tick ran to its end, and the instance is not failed.
    /// <see cref="Exception.InnerException"/> is the first exception of that tick.
    /// </summary>
    public sealed class BrainCallbackException : BrainException
    {
        public BrainCallbackException(string callback, Exception inner)
            : base("A brain host callback (" + callback + ") threw during brain_tick: " + inner.Message, inner)
        {
            Callback = callback;
        }

        /// <summary>The brain_host member whose managed handler threw.</summary>
        public string Callback { get; }
    }
}
