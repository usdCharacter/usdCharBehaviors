#nullable enable
using System;

namespace UsdBrain
{
    /// <summary>
    /// What an engine answers and receives during <see cref="BrainInstance.Tick"/>: the
    /// managed side of brain_host. Every method is called on the ticking thread, inside the
    /// tick, in the order docs/tick.md gives (capsule moves, rig writes and their commit,
    /// drag releases, events, sensor queries). Do not call back into the same
    /// <see cref="BrainInstance"/> from a handler; queue the work and act on it after the
    /// tick. An exception a handler throws is caught at the native boundary; see
    /// <see cref="BrainCallbackException"/>. The defaults answer nothing and drop everything.
    /// </summary>
    public abstract class BrainHostHandler
    {
        /// <summary>
        /// query_sensor: <paramref name="result"/> arrives as the zero of the sensor's result
        /// type and <paramref name="confidence"/> as 1. Return true with them filled to
        /// answer; the answer lands in the brain's slot on the next tick. Answer inside the
        /// call, as a function of world state the engine can reproduce on a resimulation.
        /// </summary>
        public virtual bool QuerySensor(uint sensor, ref BrainValue result, ref float confidence) => false;

        /// <summary>emit_event: event output <paramref name="output"/> fired, opened or closed. The payload is valid only during the call.</summary>
        public virtual void OnEvent(uint output, BrainEventPhase phase, ReadOnlySpan<BrainValue> payload) { }

        /// <summary>move_capsule: the desired velocity in character space, metres per second, in the rig's axes, for a tick of <paramref name="dt"/> seconds.</summary>
        public virtual void OnMoveCapsule(float vx, float vy, float vz, float dt) { }

        /// <summary>drag_released: a drag on <paramref name="rigInput"/> was released on this tick with its last value; <paramref name="commit"/> is what the program says to keep.</summary>
        public virtual void OnDragReleased(uint rigInput, in BrainValue value, BrainManipCommit commit) { }

        /// <summary>
        /// set_rig_input, for an instance with no <see cref="RigProgram"/>: write one element of
        /// <paramref name="kind"/> at <paramref name="value"/> (valid only during the call) to
        /// host input <paramref name="input"/>. With a RigProgram the rig takes the write in
        /// native code and this is not called.
        /// </summary>
        public virtual unsafe bool SetRigInput(uint input, RigHostValueKind kind, void* value) => false;

        /// <summary>reset_rig_input, for an instance with no <see cref="RigProgram"/>.</summary>
        public virtual bool ResetRigInput(uint input) => false;

        /// <summary>commit_rig_inputs, for an instance with no <see cref="RigProgram"/>: called once per tick that set or reset an input.</summary>
        public virtual void CommitRigInputs() { }
    }
}
