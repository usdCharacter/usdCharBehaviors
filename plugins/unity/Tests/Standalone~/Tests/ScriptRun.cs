using System;
using System.Collections.Generic;
using System.Text;

namespace UsdBrain.Tests
{
    /// <summary>A host handler that writes every callback as a record line, in call order.</summary>
    public sealed class RecordingHandler : BrainHostHandler
    {
        public readonly StringBuilder Log = new StringBuilder();
        public uint Queries;
        public int Events;
        public readonly List<(uint Output, BrainEventPhase Phase, BrainValue[] Payload)> EventList =
            new List<(uint, BrainEventPhase, BrainValue[])>();

        public override bool QuerySensor(uint sensor, ref BrainValue result, ref float confidence)
        {
            bool answered = Script.SensorAnswer(++Queries, out float value);
            Log.Append(Record.SensorLine(sensor, answered));
            if (!answered)
                return false;
            result.F0 = value;
            confidence = Script.SensorConfidence;
            return true;
        }

        public override void OnEvent(uint output, BrainEventPhase phase, ReadOnlySpan<BrainValue> payload)
        {
            ++Events;
            EventList.Add((output, phase, payload.ToArray()));
            Log.Append(Record.EventLine(output, phase, payload));
        }

        public override void OnMoveCapsule(float vx, float vy, float vz, float dt)
        {
            Log.Append(Record.MoveLine(vx, vy, vz, dt));
        }

        /// <summary>
        /// drag_released calls with the tick count at the call. Kept out of the record: the C
        /// and C++ references are built against whichever brain_c.h the library has, and
        /// only a header with drag_released calls it.
        /// </summary>
        public readonly List<(uint Input, BrainValue Value, BrainManipCommit Commit)> Releases =
            new List<(uint, BrainValue, BrainManipCommit)>();

        public override void OnDragReleased(uint rigInput, in BrainValue value, BrainManipCommit commit)
        {
            Releases.Add((rigInput, value, commit));
        }
    }

    /// <summary>The shared script through BrainInstance and RigProgram, as the C reference runs it through brain_c and brain_rig_c.</summary>
    public sealed class ScriptRun : IDisposable
    {
        public readonly BrainProgram Program;
        public readonly RigProgram Rig;
        public readonly BrainInstance Brain;
        public readonly RecordingHandler Handler = new RecordingHandler();
        public readonly uint Move, Player, Ai, Tx;
        public readonly float[] Joints;

        public ScriptRun(ulong? seed = null)
        {
            byte[] brainBytes = Env.Fixture("ball.brainexec");
            Program = BrainProgram.Load(brainBytes);
            Rig = RigProgram.Open(Env.Fixture("ball.rigexec"));
            Check.True(Rig.CheckProgram(Program, out string error), "the program fits the rig: " + error);
            Rig.BindTaps(brainBytes);
            Brain = BrainInstance.Create(Program, Handler, seed, Rig);
            Move = Program.FindChannel("Move");
            Player = Program.FindSource("Player");
            Ai = Program.FindSource("Ai");
            Tx = Rig.FindHostInput(Script.TxInput);
            Joints = new float[Rig.JointCount * 16];
            Rig.FeedTaps(Brain, out _);
        }

        /// <summary>One scripted step; returns its record block.</summary>
        public string Step(ulong tick)
        {
            Script.PushBefore(Brain, tick, Move, Player, Ai, Tx);
            Handler.Log.Clear();
            Brain.Tick();
            Check.Equal(0UL, Rig.FailureCount, "refused rig writes (" + Rig.LastError + ")");
            Check.True(Rig.Execute(out string error), "the rig evaluates: " + error);
            Rig.FeedTaps(Brain, out int refused);
            Check.Equal(0, refused, "taps refused");
            return Block(tick);
        }

        public string Block(ulong tick)
        {
            var text = new StringBuilder();
            text.Append("tick ").Append(tick).Append('\n');
            var snapshot = new byte[Brain.SnapshotSize];
            Check.Equal(snapshot.Length, Brain.Snapshot(snapshot), "snapshot size");
            Record.Hex(text, "snap", snapshot);
            Rig.GetJointPoseMatrices(Joints);
            Record.Hex(text, "joints", System.Runtime.InteropServices.MemoryMarshal.AsBytes(Joints.AsSpan()));
            text.Append(Handler.Log);
            text.Append("end\n");
            return text.ToString();
        }

        public byte[] Snapshot()
        {
            var snapshot = new byte[Brain.SnapshotSize];
            Brain.Snapshot(snapshot);
            return snapshot;
        }

        public void Dispose()
        {
            Brain.Dispose();
            Rig.Dispose();
            Program.Dispose();
        }
    }
}
