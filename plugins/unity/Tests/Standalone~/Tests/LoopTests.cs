using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;

namespace UsdBrain.Tests
{
    public static class LoopTests
    {
        /// <summary>
        /// The shared script through P/Invoke with managed callbacks gives the C reference's
        /// record byte for byte (snapshots, joint matrices and every callback with its
        /// payload, per tick), and the C reference gives the C++ one.
        /// </summary>
        [Test]
        public static void ScriptMatchesTheCAndCppReferences()
        {
            string c = Record.Load("reference_c.txt");
            string cpp = Record.Load("reference_cpp.txt");
            Check.True(c == cpp, "the C reference equals the C++ reference");

            var text = new StringBuilder();
            using (var run = new ScriptRun())
            {
                for (ulong tick = 1; tick <= Script.LastTick; ++tick)
                    text.Append(run.Step(tick));
            }
            string managed = text.ToString();
            if (managed != c)
            {
                List<Record.Tick> want = Record.Parse(c), got = Record.Parse(managed);
                for (int i = 0; i < Math.Min(want.Count, got.Count); ++i)
                {
                    Check.Equal(want[i].Snap, got[i].Snap, $"tick {want[i].Number} snapshot");
                    Check.Equal(want[i].Joints, got[i].Joints, $"tick {want[i].Number} joints");
                    Check.Equal(string.Join("|", want[i].Log), string.Join("|", got[i].Log), $"tick {want[i].Number} callbacks");
                }
                Check.Equal(want.Count, got.Count, "ticks");
                throw new AssertionException("the C# record differs from the C reference");
            }
        }

        /// <summary>The script exercises every callback kind and every event phase.</summary>
        [Test]
        public static void CallbacksFireWithTheirPhasesAndPayloads()
        {
            using var run = new ScriptRun();
            var blocks = new StringBuilder();
            for (ulong tick = 1; tick <= Script.LastTick; ++tick)
                blocks.Append(run.Step(tick));
            var events = run.Handler.EventList;
            uint started = run.Program.FindOutput("StartedRolling");
            uint stopped = run.Program.FindOutput("Stopped");
            Check.Equal(BrainOutputKind.Event, run.Program.Outputs[started].Kind, "StartedRolling is an event output");
            var opens = events.Where(e => e.Output == started && e.Phase == BrainEventPhase.Open).ToList();
            var closes = events.Where(e => e.Output == started && e.Phase == BrainEventPhase.Close).ToList();
            var fires = events.Where(e => e.Output == stopped && e.Phase == BrainEventPhase.Fire).ToList();
            Check.True(opens.Count > 0, "StartedRolling opens");
            Check.Equal(opens.Count, closes.Count, "every open closes");
            Check.True(fires.Count > 0, "Stopped fires");
            Check.True(events.All(e => e.Output == started ? e.Phase != BrainEventPhase.Fire : e.Phase == BrainEventPhase.Fire),
                       "an event with a window never fires; one without never opens");
            // StartedRolling carries (ball:pos, ball:roll); Stopped carries ground:dist.
            foreach (var e in opens.Concat(closes))
            {
                Check.Equal(2, e.Payload.Length, "StartedRolling payload count");
                Check.Equal(BrainValueType.Float3, e.Payload[0].ValueType, "payload 0 type");
                Check.Equal(BrainValueType.Float, e.Payload[1].ValueType, "payload 1 type");
            }
            foreach (var e in fires)
            {
                Check.Equal(1, e.Payload.Length, "Stopped payload count");
                Check.Equal(BrainValueType.Float, e.Payload[0].ValueType, "Stopped payload type");
            }
            // The first open carries the ball's position as the tap slot held it.
            Check.True(opens[0].Payload[0].F0 > 0.5f, "the ball had left the origin when it started rolling");
            // Sensors are asked every second tick (30 Hz at 60 Hz), answered two times in three.
            Check.Equal(Script.LastTick / 2, run.Handler.Queries, "sensor queries");
            uint ground = run.Program.FindSlot("ground:dist");
            Check.True(run.Brain.GetSlot(ground, out BrainValue g), "ground slot");
            Check.True(g.F0 > 0, "an answer landed in the sensor's slot");
            string all = blocks.ToString();
            Check.True(all.Contains("log move ", StringComparison.Ordinal), "the capsule moved");
            Check.True(all.Contains("log sensor 0 0", StringComparison.Ordinal) && all.Contains("log sensor 0 1", StringComparison.Ordinal),
                       "sensors answered and unanswered");
            // drag_released: once, for tx, on the tick after the drag's last held tick, with
            // the last dragged value and the program's commit, when the library's brain_c.h
            // has the callback; never otherwise.
            bool hasRelease = BindingTests.LibraryHostSize() == (int)Interop.BrainHost.CurrentSize;
            if (hasRelease)
            {
                Check.Equal(1, run.Handler.Releases.Count, "one drag release");
                Check.Equal(run.Tx, run.Handler.Releases[0].Input, "released input");
                Check.True(run.Handler.Releases[0].Value.BitwiseEquals(BrainValue.Float(Script.DragValue)), "the last dragged value");
                Check.Equal(run.Program.ManipCommit, run.Handler.Releases[0].Commit, "the program's commit");
            }
            else
            {
                Check.Equal(0, run.Handler.Releases.Count, "no drag_released from a library without it");
            }

            // The Out channel publishes the roll tap slot.
            uint roll = run.Program.FindChannel("Roll");
            Check.True(run.Brain.GetOutChannel(roll, out BrainValue rollValue), "Out channel");
            Check.True(run.Brain.GetSlot(run.Program.FindSlot("ball:roll"), out BrainValue rollSlot), "roll slot");
            Check.True(rollValue.BitwiseEquals(rollSlot), "the Out channel is its slot");
            Check.True(!run.Brain.GetOutChannel(run.Program.FindChannel("Move"), out _), "an In channel is not read as Out");
        }

        /// <summary>BrainCharacterCore steps the same script to the same snapshots and joints as the reference.</summary>
        [Test]
        public static void CoreStepsMatchTheReference()
        {
            List<Record.Tick> reference = Record.Parse(Record.Load("reference_c.txt"));
            byte[] brainBytes = Env.Fixture("ball.brainexec");
            using var program = BrainProgram.Load(brainBytes);
            using var core = new BrainCharacterCore(program, brainBytes, Env.Fixture("ball.rigexec"),
                                                    new RigSpaceConversion(RigUpAxis.Y, 1.0));
            var listener = new ScriptListener(core);
            core.Listener = listener;
            core.SensorProvider = listener;
            var snapshot = new byte[4096];
            for (int i = 0; i < reference.Count; ++i)
            {
                core.Step();
                int size = core.SaveState(snapshot);
                Check.Equal(reference[i].Snap, Record.ToHex(snapshot.AsSpan(0, size)), $"tick {i + 1} snapshot");
                Check.Equal(reference[i].Joints,
                            Record.ToHex(System.Runtime.InteropServices.MemoryMarshal.AsBytes(core.JointMatrices)),
                            $"tick {i + 1} joints");
            }
        }

        /// <summary>
        /// Rollback: restore the snapshot of tick 10, apply the pending rig resets, resimulate
        /// ticks 11..60 with the same inputs, and every tick's snapshot and joint matrices
        /// equal the straight run's. A snapshot of another seed, and damaged bytes, are refused.
        /// </summary>
        [Test]
        public static void RollbackResimulatesBitForBit()
        {
            List<Record.Tick> reference = Record.Parse(Record.Load("reference_c.txt"));
            using var run = new ScriptRun();
            byte[]? saved = null;
            uint queriesAtSave = 0;
            for (ulong tick = 1; tick <= 30; ++tick)
            {
                run.Step(tick);
                if (tick == 10)
                {
                    saved = run.Snapshot();
                    queriesAtSave = run.Handler.Queries;
                }
            }
            // A misprediction: push the ball far away for a few ticks, with a drag on tx.
            for (int k = 0; k < 4; ++k)
            {
                run.Brain.PushInput(run.Move, run.Player, BrainValue.Float2(40, -12));
                run.Brain.PushDrag(run.Tx, BrainValue.Float(-3));
                run.Brain.Tick();
                run.Rig.Execute();
                run.Rig.FeedTaps(run.Brain, out _);
            }
            Check.True(run.Brain.Restore(saved!), "restore");
            Check.Equal(10UL, run.Brain.TickCount, "tick count after restore");
            Span<uint> pending = stackalloc uint[16];
            int queued = run.Brain.GetPendingRigResets(pending);
            int applied = run.Rig.ApplyPendingResets(run.Brain);
            Check.Equal(queued, applied, "the rig reset every queued input");
            Check.True(run.Rig.Execute(), "the rig evaluates between the restore and the next tick");
            // Sensor answers are inputs: the resimulation answers as the first run did.
            run.Handler.Queries = queriesAtSave;
            for (ulong tick = 11; tick <= Script.LastTick; ++tick)
            {
                string block = run.Step(tick);
                Record.Tick got = Record.Parse(block)[0];
                Check.Equal(reference[(int)tick - 1].Snap, got.Snap, $"resimulated tick {tick} snapshot");
                Check.Equal(reference[(int)tick - 1].Joints, got.Joints, $"resimulated tick {tick} joints");
            }

            using var other = new ScriptRun(seed: 12345);
            Check.True(!other.Brain.Restore(saved!), "a snapshot of another seed is refused");
            byte[] damaged = (byte[])saved!.Clone();
            damaged[damaged.Length / 2] ^= 0x5a;
            Check.True(!run.Brain.Restore(damaged), "damaged bytes are refused");
            Check.True(!run.Brain.Restore(ReadOnlySpan<byte>.Empty), "empty bytes are refused");
        }

        /// <summary>Rollback through BrainCharacterCore, with resimulated events suppressed.</summary>
        [Test]
        public static void CoreRollbackSuppressesReplayedEvents()
        {
            byte[] brainBytes = Env.Fixture("ball.brainexec");
            using var program = BrainProgram.Load(brainBytes);
            using var core = new BrainCharacterCore(program, brainBytes, Env.Fixture("ball.rigexec"),
                                                    new RigSpaceConversion(RigUpAxis.Y, 1.0));
            var listener = new ScriptListener(core);
            core.Listener = listener;
            core.SensorProvider = listener;
            var saved = new byte[core.Brain.SnapshotSize + 256];
            int size = 0;
            int straightEvents = 0;
            var straight = new List<string>();
            for (int i = 1; i <= 30; ++i)
            {
                core.Step();
                straightEvents += core.EventCount;
                straight.Add(Record.ToHex(System.Runtime.InteropServices.MemoryMarshal.AsBytes(core.JointMatrices)));
                if (i == 5)
                {
                    size = core.SaveState(saved);
                    Check.True(size <= saved.Length, "snapshot fits");
                }
            }
            Check.True(straightEvents > 0, "the straight run queued events");
            Check.True(core.RestoreState(saved.AsSpan(0, size)), "restore");
            listener.Tick = 5;
            listener.Queries = 2; // the queries ticks 2 and 4 made
            core.Resimulating = true;
            int replayed = 0;
            for (int i = 6; i <= 30; ++i)
            {
                core.Step();
                replayed += core.EventCount;
                Check.True(!core.CapsuleMoved, "no capsule motion while resimulating");
                Check.Equal(straight[i - 1], Record.ToHex(System.Runtime.InteropServices.MemoryMarshal.AsBytes(core.JointMatrices)),
                            $"resimulated tick {i} joints");
            }
            core.Resimulating = false;
            Check.Equal(0, replayed, "no events while resimulating");
        }

        /// <summary>
        /// A managed callback that throws: the exception never reaches native code, the tick
        /// completes, Tick throws BrainCallbackException after it, the instance is not failed,
        /// and the next tick runs normally.
        /// </summary>
        [Test]
        public static void CallbackExceptionsStayOnTheManagedSide()
        {
            byte[] brainBytes = Env.Fixture("ball.brainexec");
            using var program = BrainProgram.Load(brainBytes);
            using var rig = RigProgram.Open(Env.Fixture("ball.rigexec"));
            var handler = new ThrowingHandler();
            using var brain = BrainInstance.Create(program, handler, null, rig);
            uint move = program.FindChannel("Move");

            handler.ThrowOnMove = true;
            brain.PushInput(move, BrainValue.Float2(1, 0));
            var e = Check.Throws<BrainCallbackException>(() => brain.Tick(), "a throwing move_capsule");
            Check.Equal("move_capsule", e.Callback, "the callback named");
            Check.True(e.InnerException is InvalidOperationException, "the handler's exception is inner");
            Check.Equal(1UL, brain.TickCount, "the tick ran");
            Check.True(!brain.IsFailed, "the instance is not failed");
            Check.Equal(string.Empty, brain.LastError, "no native error");
            Check.Equal(1UL, rig.CommitCount, "the rig writes after the throwing callback still reached the rig");

            handler.ThrowOnMove = false;
            handler.ThrowOnQuery = true;
            var q = Check.Throws<BrainCallbackException>(() => brain.Tick(), "a throwing query_sensor on tick 2");
            Check.Equal("query_sensor", q.Callback, "the callback named");
            Check.Equal(2UL, brain.TickCount, "tick 2 ran");
            bool ok = brain.TryTick(out BrainCallbackException? none);
            Check.True(ok && none == null, "tick 3 asks no sensor, so nothing throws");
            handler.ThrowOnQuery = false;
            Check.True(brain.TryTick(out _), "tick 4 answers");
            Check.True(!brain.IsFailed, "still not failed");
            var snapshot = new byte[brain.SnapshotSize];
            Check.True(brain.Snapshot(snapshot) == snapshot.Length && snapshot.Length > 0, "a healthy instance snapshots");
        }

        /// <summary>
        /// After warm-up, 1000 full steps (held inputs, tick with every callback, rig
        /// evaluation, tap feed, pose conversion, queued events, a snapshot) allocate no
        /// managed memory on the ticking thread.
        /// </summary>
        [Test]
        public static void StepsAllocateNothingAfterWarmUp()
        {
            byte[] brainBytes = Env.Fixture("ball.brainexec");
            using var program = BrainProgram.Load(brainBytes);
            using var core = new BrainCharacterCore(program, brainBytes, Env.Fixture("ball.rigexec"),
                                                    new RigSpaceConversion(RigUpAxis.Z, 0.01));
            var listener = new QuietListener(core);
            core.Listener = listener;
            core.SensorProvider = listener;
            var snapshot = new byte[8192];
            uint move = program.FindChannel("Move");
            uint player = program.FindSource("Player");
            void Run(int steps)
            {
                for (int i = 0; i < steps; ++i)
                {
                    // Back and forth, so the machine switches, events open, close and fire.
                    float x = ((i / 15) % 2) == 0 ? 1.5f : 0f;
                    core.SetHeldInput(move, player, BrainValue.Float2(x, 0.25f));
                    core.Advance(1.0 / 60.0);
                    core.SaveState(snapshot);
                }
            }
            Run(240);
            long before = GC.GetAllocatedBytesForCurrentThread();
            Run(1000);
            long after = GC.GetAllocatedBytesForCurrentThread();
            Check.True(listener.Events > 0 && listener.Moves > 0 && listener.Queries > 0, "the steps exercised every callback");
            Check.Equal(0L, after - before, "bytes allocated by 1000 steps");
        }

        /// <summary>Without a RigProgram, the rig callbacks reach the managed handler with the values the brain writes.</summary>
        [Test]
        public static void ManagedRigCallbacksWithoutARig()
        {
            using var program = BrainProgram.Load(Env.Fixture("ball.brainexec"));
            var handler = new ManagedRigHandler();
            using var brain = BrainInstance.Create(program, handler);
            uint move = program.FindChannel("Move");
            brain.PushInput(move, BrainValue.Float2(2.5f, -1));
            brain.Tick();
            Check.Equal(1, handler.Commits, "one commit");
            Check.True(handler.Writes.Count == 2, "two rig writes (tx and ty)");
            foreach (var (input, kind, value) in handler.Writes)
            {
                Check.Equal(RigHostValueKind.Double, kind, "the ball's avars are doubles");
                if (!Env.Exports("brain_get_last_rig_write"))
                    continue;
                Check.True(brain.GetLastRigWrite(input, out BrainValue last), "last rig write");
                Check.Near(last.F0, value, 0, "the callback got the value the brain holds");
            }
            Check.True(handler.Writes.Any(w => w.Value == 2.5) && handler.Writes.Any(w => w.Value == -1), "tx and ty values");
        }

        /// <summary>Two instances of one program, linked mind to body, and source switches.</summary>
        [Test]
        public static void SourcesAndUpstreamLinks()
        {
            using var program = BrainProgram.Load(Env.Fixture("ball.brainexec"));
            using var mind = BrainInstance.Create(program);
            using var body = BrainInstance.Create(program);
            uint ai = program.FindSource("Ai");
            Check.True(body.GetSourceEnabled(ai), "Ai starts enabled");
            Check.True(body.SetSourceEnabled(ai, false), "switch Ai off");
            Check.True(!body.GetSourceEnabled(ai), "Ai is off");
            Check.True(!body.PushInput(program.FindChannel("Move"), ai, BrainValue.Float2(1, 1)), "a push from a disabled source is refused");
            Check.True(!body.SetSourceEnabled(99, true), "a source out of range is refused");
            // No source of this brain is an upstream source, so a link is refused with a reason.
            bool linked = body.SetUpstream(program.FindSource("Player"), mind, out string error);
            Check.True(linked || error.Length > 0, "a refused link says why");
            body.SetUpstream(program.FindSource("Player"), null, out _);
            mind.Tick();
            body.Tick();
            Check.Equal(1UL, body.TickCount, "the body ticked");
        }

        sealed class ThrowingHandler : BrainHostHandler
        {
            public bool ThrowOnMove, ThrowOnQuery;

            public override void OnMoveCapsule(float vx, float vy, float vz, float dt)
            {
                if (ThrowOnMove)
                    throw new InvalidOperationException("move_capsule handler failed");
            }

            public override bool QuerySensor(uint sensor, ref BrainValue result, ref float confidence)
            {
                if (ThrowOnQuery)
                    throw new InvalidOperationException("query_sensor handler failed");
                result.F0 = 1;
                return true;
            }
        }

        sealed class ManagedRigHandler : BrainHostHandler
        {
            public readonly List<(uint Input, RigHostValueKind Kind, double Value)> Writes = new List<(uint, RigHostValueKind, double)>();
            public int Commits;

            public override unsafe bool SetRigInput(uint input, RigHostValueKind kind, void* value)
            {
                Writes.Add((input, kind, kind == RigHostValueKind.Double ? *(double*)value : double.NaN));
                return true;
            }

            public override bool ResetRigInput(uint input) => true;

            public override void CommitRigInputs() => ++Commits;
        }

        /// <summary>Pushes the shared script and answers its sensors, through the core.</summary>
        sealed class ScriptListener : BrainStepListener, IBrainSensorProvider
        {
            readonly uint _move, _player, _ai, _tx;
            public ulong Tick;
            public uint Queries;

            public ScriptListener(BrainCharacterCore core)
            {
                _move = core.Program.FindChannel("Move");
                _player = core.Program.FindSource("Player");
                _ai = core.Program.FindSource("Ai");
                _tx = core.Rig!.FindHostInput(Script.TxInput);
            }

            public override void BeforeTick(BrainCharacterCore core)
            {
                Script.PushBefore(core.Brain, ++Tick, _move, _player, _ai, _tx);
            }

            public bool QuerySensor(BrainCharacterCore core, uint sensor, ref BrainValue result, ref float confidence)
            {
                if (!Script.SensorAnswer(++Queries, out float value))
                    return false;
                result.F0 = value;
                confidence = Script.SensorConfidence;
                return true;
            }
        }

        /// <summary>Consumes the step's outputs without allocating.</summary>
        sealed class QuietListener : BrainStepListener, IBrainSensorProvider
        {
            public int Events, Moves, Queries;
            public double Sum;

            public QuietListener(BrainCharacterCore core) { }

            public override void AfterTick(BrainCharacterCore core)
            {
                for (int i = 0; i < core.EventCount; ++i)
                {
                    BrainQueuedEvent e = core.GetEvent(i);
                    foreach (BrainValue v in core.GetPayload(e))
                        Sum += v.F0;
                    ++Events;
                }
                if (core.CapsuleMoved)
                    ++Moves;
                foreach (RigTrs t in core.CurrentPose)
                    Sum += t.PX;
            }

            public bool QuerySensor(BrainCharacterCore core, uint sensor, ref BrainValue result, ref float confidence)
            {
                ++Queries;
                result.F0 = 2;
                return true;
            }
        }
    }
}
