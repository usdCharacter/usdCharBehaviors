#nullable enable
using System;

namespace UsdBrain
{
    /// <summary>Answers a brain's sensor queries with engine queries (the world query bridge).</summary>
    public interface IBrainSensorProvider
    {
        /// <summary>
        /// Called inside the tick. <paramref name="result"/> arrives as the zero of the sensor's
        /// result type and <paramref name="confidence"/> as 1; return true with them filled
        /// to answer.
        /// </summary>
        bool QuerySensor(BrainCharacterCore core, uint sensor, ref BrainValue result, ref float confidence);
    }

    /// <summary>Hooks around each fixed step of a <see cref="BrainCharacterCore"/>.</summary>
    public abstract class BrainStepListener
    {
        /// <summary>Before the tick: push inputs, drags and source switches that are not held inputs.</summary>
        public virtual void BeforeTick(BrainCharacterCore core) { }

        /// <summary>
        /// After the tick, the rig's evaluation and the tap feed: the step's events
        /// (<see cref="BrainCharacterCore.EventCount"/>), capsule motion and pose are ready.
        /// </summary>
        public virtual void AfterTick(BrainCharacterCore core) { }

        /// <summary>A drag was released during the tick (drag_released); called inside the tick.</summary>
        public virtual void OnDragReleased(BrainCharacterCore core, uint rigInput, in BrainValue value, BrainManipCommit commit) { }
    }

    /// <summary>One event the brain emitted during the last step.</summary>
    public readonly struct BrainQueuedEvent
    {
        public BrainQueuedEvent(uint output, BrainEventPhase phase, int payloadStart, int payloadCount)
        {
            Output = output;
            Phase = phase;
            PayloadStart = payloadStart;
            PayloadCount = payloadCount;
        }

        /// <summary>The event output's index (an output of kind Event).</summary>
        public uint Output { get; }
        public BrainEventPhase Phase { get; }
        public int PayloadStart { get; }
        public int PayloadCount { get; }
    }

    /// <summary>
    /// The engine-independent half of a character: a <see cref="BrainInstance"/>, its
    /// <see cref="RigProgram"/>, a <see cref="FixedStepClock"/>, held inputs per channel and
    /// source, the step's queued events and capsule motion, and the last two poses as
    /// engine-space local transforms for render interpolation. One step is: held inputs and
    /// <see cref="BrainStepListener.BeforeTick"/> push, the brain ticks, the rig evaluates,
    /// the taps are fed for the next tick, the pose is converted, and
    /// <see cref="BrainStepListener.AfterTick"/> runs. After warm-up (the first step that
    /// queues the most events), a step allocates nothing in managed code.
    /// </summary>
    public sealed class BrainCharacterCore : BrainHostHandler, IDisposable
    {
        readonly BrainValue[] _held;
        readonly byte[] _heldState; // 0 none, 1 held, 2 one-shot
        readonly int _sourceCount;
        readonly float[] _matrices;
        readonly RigAffine[] _scratch;
        RigTrs[] _previous;
        RigTrs[] _current;
        BrainQueuedEvent[] _events = new BrainQueuedEvent[8];
        BrainValue[] _payloads = new BrainValue[32];
        int _eventCount;
        int _payloadCount;

        /// <summary>
        /// Loads nothing itself: <paramref name="program"/> is shared and stays the caller's.
        /// With <paramref name="rigBytes"/> not empty, opens the rig, checks the program against
        /// it, binds the taps from <paramref name="brainexecBytes"/>, and feeds the taps of the
        /// rig's first evaluation. Throws <see cref="BrainException"/> with the library's
        /// reason on any refusal.
        /// </summary>
        public BrainCharacterCore(BrainProgram program, ReadOnlySpan<byte> brainexecBytes, ReadOnlySpan<byte> rigBytes,
                                  RigSpaceConversion conversion, ulong? seed = null, int maxStepsPerAdvance = 4)
        {
            Program = program ?? throw new ArgumentNullException(nameof(program));
            Conversion = conversion;
            Clock = new FixedStepClock(program.TickPeriod > 0 ? program.TickPeriod : 1.0 / 60.0, maxStepsPerAdvance);
            _sourceCount = Math.Max(1, program.Sources.Length);
            _held = new BrainValue[program.Channels.Length * _sourceCount];
            _heldState = new byte[_held.Length];

            if (!rigBytes.IsEmpty)
            {
                Rig = RigProgram.Open(rigBytes);
                try
                {
                    if (!Rig.CheckProgram(program, out string error))
                        throw new BrainException(error);
                    Rig.BindTaps(brainexecBytes);
                }
                catch
                {
                    Rig.Dispose();
                    throw;
                }
            }
            int joints = Rig?.JointCount ?? 0;
            _matrices = new float[joints * 16];
            _scratch = new RigAffine[joints];
            _previous = new RigTrs[joints];
            _current = new RigTrs[joints];
            JointParents = Rig?.JointParents ?? Array.Empty<int>();
            try
            {
                Brain = BrainInstance.Create(program, this, seed, Rig);
            }
            catch
            {
                Rig?.Dispose();
                throw;
            }
            if (Rig != null)
            {
                Rig.FeedTaps(Brain, out _);
                ConvertPose();
                Array.Copy(_current, _previous, joints);
            }
        }

        public BrainProgram Program { get; }
        public BrainInstance Brain { get; }
        public RigProgram? Rig { get; }
        public FixedStepClock Clock { get; }
        public RigSpaceConversion Conversion { get; }
        public BrainStepListener? Listener { get; set; }
        public IBrainSensorProvider? SensorProvider { get; set; }

        /// <summary>
        /// While true (during a resimulation after a rollback), events and capsule motion are
        /// not queued, so the engine does not act on them twice. Sensors are still asked:
        /// answer as the first run did.
        /// </summary>
        public bool Resimulating { get; set; }

        /// <summary>Each joint's parent joint, or -1.</summary>
        public int[] JointParents { get; }
        public int JointCount => _current.Length;
        /// <summary>The engine-space local transforms after the last step.</summary>
        public ReadOnlySpan<RigTrs> CurrentPose => _current;
        /// <summary>The engine-space local transforms after the step before it.</summary>
        public ReadOnlySpan<RigTrs> PreviousPose => _previous;
        /// <summary>The raw joint matrices of the last step (rigExec's convention, 16 floats per joint).</summary>
        public ReadOnlySpan<float> JointMatrices => _matrices;

        /// <summary>True when a capsule Locomotion output moved during the last step.</summary>
        public bool CapsuleMoved { get; private set; }
        /// <summary>The last capsule velocity of the step, in rig axes, metres per second.</summary>
        public float CapsuleVX { get; private set; }
        public float CapsuleVY { get; private set; }
        public float CapsuleVZ { get; private set; }
        /// <summary>The sum of velocity * dt over the step's capsule calls, in rig axes, metres.</summary>
        public double CapsuleDX { get; private set; }
        public double CapsuleDY { get; private set; }
        public double CapsuleDZ { get; private set; }

        public int EventCount => _eventCount;
        public BrainQueuedEvent GetEvent(int index)
        {
            if ((uint)index >= (uint)_eventCount)
                throw new ArgumentOutOfRangeException(nameof(index));
            return _events[index];
        }

        public ReadOnlySpan<BrainValue> GetPayload(in BrainQueuedEvent e) =>
            new ReadOnlySpan<BrainValue>(_payloads, e.PayloadStart, e.PayloadCount);

        /// <summary>
        /// Holds <paramref name="value"/> on In channel <paramref name="channel"/> from
        /// <paramref name="source"/>: it is pushed before every tick until replaced or
        /// cleared. Indices out of range are ignored (false).
        /// </summary>
        public bool SetHeldInput(uint channel, uint source, in BrainValue value)
        {
            int k = HeldIndex(channel, source);
            if (k < 0)
                return false;
            _held[k] = value;
            _heldState[k] = 1;
            return true;
        }

        /// <summary>Pushes <paramref name="value"/> before the next tick only (an action that triggered this frame).</summary>
        public bool TriggerInput(uint channel, uint source, in BrainValue value)
        {
            int k = HeldIndex(channel, source);
            if (k < 0)
                return false;
            _held[k] = value;
            _heldState[k] = 2;
            return true;
        }

        /// <summary>Stops pushing channel <paramref name="channel"/> from <paramref name="source"/>; the channel takes its default on ticks nobody pushes.</summary>
        public void ClearInput(uint channel, uint source)
        {
            int k = HeldIndex(channel, source);
            if (k >= 0)
                _heldState[k] = 0;
        }

        int HeldIndex(uint channel, uint source)
        {
            if (channel >= Program.Channels.Length || source >= _sourceCount)
                return -1;
            return (int)channel * _sourceCount + (int)source;
        }

        /// <summary>Feeds the clock <paramref name="deltaSeconds"/> and runs the steps that are due; returns how many ran.</summary>
        public int Advance(double deltaSeconds)
        {
            int steps = Clock.Advance(deltaSeconds);
            for (int i = 0; i < steps; ++i)
                Step();
            return steps;
        }

        /// <summary>
        /// One fixed step. A managed callback that threw during the tick does not cut the
        /// step short: the rig still evaluates and the taps are fed, and the
        /// <see cref="BrainCallbackException"/> is thrown at the end of the step.
        /// </summary>
        public void Step()
        {
            Listener?.BeforeTick(this);
            for (int k = 0; k < _heldState.Length; ++k)
            {
                byte state = _heldState[k];
                if (state == 0)
                    continue;
                Brain.PushInput((uint)(k / _sourceCount), (uint)(k % _sourceCount), _held[k]);
                if (state == 2)
                    _heldState[k] = 0;
            }
            _eventCount = 0;
            _payloadCount = 0;
            CapsuleMoved = false;
            CapsuleDX = CapsuleDY = CapsuleDZ = 0;
            bool ok = Brain.TryTick(out BrainCallbackException? failure);
            if (Rig != null)
            {
                Rig.Execute();
                Rig.FeedTaps(Brain, out _);
                RigTrs[] swap = _previous;
                _previous = _current;
                _current = swap;
                ConvertPose();
            }
            Listener?.AfterTick(this);
            if (!ok)
                throw failure!;
        }

        void ConvertPose()
        {
            if (Rig == null || _current.Length == 0)
                return;
            Rig.GetJointPoseMatrices(_matrices);
            Conversion.JointLocals(_matrices, JointParents, _scratch, _current);
        }

        /// <summary>Writes the brain's state into <paramref name="buffer"/>; see <see cref="BrainInstance.Snapshot(Span{byte})"/>.</summary>
        public int SaveState(Span<byte> buffer) => Brain.Snapshot(buffer);

        /// <summary>
        /// Restores a snapshot and hands the rig the resets the restore queued (the inputs the
        /// abandoned ticks had set and the restored state has not), so an evaluation before
        /// the next tick does not read them. Inputs both states set keep the abandoned values
        /// until the next tick rewrites them. False, with nothing changed, for a snapshot of
        /// another program or seed. Then resimulate with <see cref="Step"/>, with
        /// <see cref="Resimulating"/> set if the engine must not see events twice.
        /// </summary>
        public bool RestoreState(ReadOnlySpan<byte> snapshot)
        {
            if (!Brain.Restore(snapshot))
                return false;
            Rig?.ApplyPendingResets(Brain);
            return true;
        }

        public override bool QuerySensor(uint sensor, ref BrainValue result, ref float confidence)
        {
            IBrainSensorProvider? provider = SensorProvider;
            return provider != null && provider.QuerySensor(this, sensor, ref result, ref confidence);
        }

        public override void OnEvent(uint output, BrainEventPhase phase, ReadOnlySpan<BrainValue> payload)
        {
            if (Resimulating)
                return;
            if (_eventCount == _events.Length)
                Array.Resize(ref _events, _events.Length * 2);
            if (_payloadCount + payload.Length > _payloads.Length)
                Array.Resize(ref _payloads, Math.Max(_payloads.Length * 2, _payloadCount + payload.Length));
            payload.CopyTo(new Span<BrainValue>(_payloads, _payloadCount, payload.Length));
            _events[_eventCount++] = new BrainQueuedEvent(output, phase, _payloadCount, payload.Length);
            _payloadCount += payload.Length;
        }

        public override void OnMoveCapsule(float vx, float vy, float vz, float dt)
        {
            if (Resimulating)
                return;
            CapsuleMoved = true;
            CapsuleVX = vx;
            CapsuleVY = vy;
            CapsuleVZ = vz;
            CapsuleDX += (double)vx * dt;
            CapsuleDY += (double)vy * dt;
            CapsuleDZ += (double)vz * dt;
        }

        public override void OnDragReleased(uint rigInput, in BrainValue value, BrainManipCommit commit)
        {
            Listener?.OnDragReleased(this, rigInput, value, commit);
        }

        /// <summary>Destroys the brain, then closes the rig. The program stays the caller's.</summary>
        public void Dispose()
        {
            Brain.Dispose();
            Rig?.Dispose();
        }
    }
}
