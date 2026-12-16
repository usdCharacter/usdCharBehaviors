#nullable enable
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Events;

namespace UsdBrain.Unity
{
    /// <summary>A UnityEvent carrying the phase of a brain event (fire, or the open and close of a window).</summary>
    [Serializable]
    public sealed class BrainPhaseEvent : UnityEvent<BrainEventPhase>
    {
    }

    /// <summary>A UnityEvent invoked when the event output named <see cref="output"/> fires, opens or closes.</summary>
    [Serializable]
    public sealed class BrainEventBinding
    {
        public string output = string.Empty;
        public BrainPhaseEvent onEvent = new BrainPhaseEvent();
    }

    /// <summary>One event of the last fixed step, valid only during the handler call.</summary>
    public readonly ref struct BrainEventArgs
    {
        public BrainEventArgs(BrainCharacter character, uint output, string label, BrainEventPhase phase, ReadOnlySpan<BrainValue> payload)
        {
            Character = character;
            Output = output;
            Label = label;
            Phase = phase;
            Payload = payload;
        }

        public BrainCharacter Character { get; }
        /// <summary>The event output's index.</summary>
        public uint Output { get; }
        /// <summary>The event output's label (BrainEvent prim name).</summary>
        public string Label { get; }
        public BrainEventPhase Phase { get; }
        /// <summary>The output's payload slots as of the event's tick.</summary>
        public ReadOnlySpan<BrainValue> Payload { get; }
    }

    public delegate void BrainEventHandler(BrainEventArgs e);

    /// <summary>
    /// A character driven by a brain: the channel adapter, the tick driver, and the pose,
    /// root motion and event bridges. It loads the brain from a <see cref="BrainProgramAsset"/>,
    /// opens its own rig from a <see cref="RigProgramAsset"/>, and runs fixed brain ticks from
    /// FixedUpdate at the program's tick rate, which need not equal Time.fixedDeltaTime
    /// (see <see cref="FixedStepClock"/>). Each tick: held inputs are pushed, the brain
    /// ticks, the rig evaluates, taps are fed back, and the pose, capsule motion and events
    /// of the tick reach Unity. Render frames blend the last two ticks' poses. Inputs reach
    /// the brain only at a tick, so input written from Update is sampled at the next tick.
    /// Everything runs on the main thread.
    /// </summary>
    [AddComponentMenu("usdBrain/Brain Character")]
    [DisallowMultipleComponent]
    [DefaultExecutionOrder(-100)]
    public sealed class BrainCharacter : MonoBehaviour
    {
        [SerializeField] BrainProgramAsset? brain = null;
        [SerializeField] RigProgramAsset? rig = null;
        [Tooltip("Use the seed the brain was authored with (BrainRoot brain:seed).")]
        [SerializeField] bool useAuthoredSeed = true;
        [SerializeField] long seed = 0;
        [Tooltip("Ticks run at most per FixedUpdate; time past that is dropped.")]
        [SerializeField, Min(1)] int maxStepsPerFixedUpdate = 4;

        [Header("Pose bridge")]
        [Tooltip("The Animator the pose job writes through. Without one, LateUpdate sets the bones' local transforms directly.")]
        [SerializeField] Animator? animator = null;
        [Tooltip("The Transform the rig's asset space is attached to; bones are found under it by the last element of each joint path.")]
        [SerializeField] Transform? skeletonRoot = null;
        [Tooltip("The engine axis negated to turn the rig's right-handed space left-handed.")]
        [SerializeField] RigMirrorAxis mirrorAxis = RigMirrorAxis.Z;
        [Tooltip("Blend between the last two ticks on render frames.")]
        [SerializeField] bool interpolate = true;

        [Header("Root motion bridge")]
        [SerializeField] CharacterController? characterController = null;
        [Tooltip("Hand capsule Locomotion velocity to the CharacterController.")]
        [SerializeField] bool applyCapsuleMotion = true;
        [Tooltip("An In Float3 channel that receives the resolved position (rig axes and units) after each move; empty for none.")]
        [SerializeField] string positionChannel = string.Empty;
        [Tooltip("An In Float3 channel that receives the controller's velocity (rig axes, m/s); empty for none.")]
        [SerializeField] string velocityChannel = string.Empty;
        [Tooltip("The source those channels are pushed from; empty for source 0.")]
        [SerializeField] string feedbackSource = string.Empty;

        [Header("Event bridge")]
        [SerializeField] List<BrainEventBinding> eventBindings = new List<BrainEventBinding>();

        BrainCharacterCore? _core;
        BrainPoseBridge? _poseBridge;
        Transform[] _bones = Array.Empty<Transform>();
        int[] _boneJoints = Array.Empty<int>();
        BrainPhaseEvent?[] _eventsByOutput = Array.Empty<BrainPhaseEvent?>();
        string[] _outputLabels = Array.Empty<string>();
        Listener? _listener;
        IBrainSensorProvider? _sensorProvider;
        uint _positionChannel = Interop.BrainC.None, _velocityChannel = Interop.BrainC.None, _feedbackSource;

        /// <summary>Raised for every event of a tick, after the tick, in the order the brain emitted them.</summary>
        public event BrainEventHandler? EventRaised;

        /// <summary>Raised when a drag was released during a tick (drag_released), inside the tick.</summary>
        public event Action<BrainCharacter, uint, BrainValue, BrainManipCommit>? DragReleased;

        /// <summary>The engine-independent core; null while disabled.</summary>
        public BrainCharacterCore? Core => _core;
        public BrainProgramAsset? Brain => brain;
        public RigProgramAsset? Rig => rig;

        /// <summary>The world query bridge; <see cref="BrainWorldQueryBridge"/> sets itself here.</summary>
        public IBrainSensorProvider? SensorProvider
        {
            get => _sensorProvider;
            set
            {
                _sensorProvider = value;
                if (_core != null)
                    _core.SensorProvider = value;
            }
        }

        /// <summary>The conversion from the rig's space to Unity's this character uses.</summary>
        public RigSpaceConversion Conversion => rig != null ? rig.Conversion(mirrorAxis) : new RigSpaceConversion(RigUpAxis.Y, 1, mirrorAxis);

        void OnEnable()
        {
            if (brain == null)
            {
                Debug.LogError("BrainCharacter has no brain asset", this);
                enabled = false;
                return;
            }
            BrainProgram program = brain.GetProgram();
            ulong? chosenSeed = useAuthoredSeed ? (ulong?)null : unchecked((ulong)seed);
            ReadOnlySpan<byte> rigBytes = rig != null ? rig.Bytes : ReadOnlySpan<byte>.Empty;
            _core = new BrainCharacterCore(program, brain.Bytes, rigBytes, Conversion, chosenSeed, maxStepsPerFixedUpdate);
            _listener = new Listener(this);
            _core.Listener = _listener;
            _core.SensorProvider = _sensorProvider;

            _outputLabels = new string[program.Outputs.Length];
            _eventsByOutput = new BrainPhaseEvent?[program.Outputs.Length];
            for (int i = 0; i < _outputLabels.Length; ++i)
                _outputLabels[i] = program.Outputs[i].Label;
            foreach (BrainEventBinding binding in eventBindings)
            {
                uint output = program.FindOutput(binding.output);
                if (output == Interop.BrainC.None || program.Outputs[output].Kind != BrainOutputKind.Event)
                    Debug.LogWarning($"BrainCharacter: the brain has no event output '{binding.output}'", this);
                else
                    _eventsByOutput[output] = binding.onEvent;
            }
            _feedbackSource = 0;
            if (feedbackSource.Length > 0)
                _feedbackSource = ResolveOrWarn(program.FindSource(feedbackSource), "source", feedbackSource);
            _positionChannel = positionChannel.Length > 0 ? ResolveOrWarn(program.FindChannel(positionChannel), "channel", positionChannel) : Interop.BrainC.None;
            _velocityChannel = velocityChannel.Length > 0 ? ResolveOrWarn(program.FindChannel(velocityChannel), "channel", velocityChannel) : Interop.BrainC.None;

            BindBones();
        }

        uint ResolveOrWarn(uint index, string what, string label)
        {
            if (index == Interop.BrainC.None)
                Debug.LogWarning($"BrainCharacter: the brain has no {what} '{label}'", this);
            return index;
        }

        void BindBones()
        {
            if (_core?.Rig == null)
                return;
            Transform root = skeletonRoot != null ? skeletonRoot : transform;
            var byName = new Dictionary<string, Transform>(StringComparer.Ordinal);
            foreach (Transform t in root.GetComponentsInChildren<Transform>(true))
                if (!byName.ContainsKey(t.name))
                    byName.Add(t.name, t);
            var bones = new List<Transform>();
            var joints = new List<int>();
            string[] paths = _core.Rig.JointPaths;
            for (int j = 0; j < paths.Length; ++j)
            {
                string path = paths[j];
                string name = path.Substring(path.LastIndexOf('/') + 1);
                if (byName.TryGetValue(name, out Transform bone))
                {
                    bones.Add(bone);
                    joints.Add(j);
                }
            }
            _bones = bones.ToArray();
            _boneJoints = joints.ToArray();
            if (_bones.Length < paths.Length)
                Debug.LogWarning($"BrainCharacter: {paths.Length - _bones.Length} of {paths.Length} rig joints have no bone of that name under {root.name}", this);
            if (animator != null && _bones.Length > 0)
            {
                _poseBridge = new BrainPoseBridge(animator, _bones, _boneJoints, _core.JointCount, "usdBrain " + name);
                _poseBridge.Push(_core.PreviousPose, _core.CurrentPose);
            }
        }

        void OnDisable()
        {
            _poseBridge?.Dispose();
            _poseBridge = null;
            _core?.Dispose();
            _core = null;
            _listener = null;
        }

        void FixedUpdate()
        {
            if (_core == null)
                return;
            try
            {
                _core.Advance(Time.fixedDeltaTime);
            }
            catch (BrainCallbackException e)
            {
                Debug.LogException(e, this);
            }
        }

        void Update()
        {
            if (_core == null || _poseBridge == null)
                return;
            _poseBridge.SetAlpha(interpolate ? _core.Clock.Alpha(Time.time - Time.fixedTime) : 1f);
        }

        void LateUpdate()
        {
            if (_core == null || _poseBridge != null || _bones.Length == 0)
                return;
            float alpha = interpolate ? _core.Clock.Alpha(Time.time - Time.fixedTime) : 1f;
            ReadOnlySpan<RigTrs> previous = _core.PreviousPose, current = _core.CurrentPose;
            for (int i = 0; i < _bones.Length; ++i)
            {
                int j = _boneJoints[i];
                RigTrs t = RigTrs.Blend(previous[j], current[j], alpha);
                _bones[i].localPosition = BrainUnityMath.Position(t);
                _bones[i].localRotation = BrainUnityMath.Rotation(t);
                _bones[i].localScale = BrainUnityMath.Scale(t);
            }
        }

        /// <summary>The index of channel <paramref name="label"/>, or -1. Resolve once, at bind time.</summary>
        public int ResolveChannel(string label)
        {
            uint i = _core != null ? _core.Program.FindChannel(label) : Interop.BrainC.None;
            return i == Interop.BrainC.None ? -1 : (int)i;
        }

        /// <summary>The index of source <paramref name="label"/>, or -1. Resolve once, at bind time.</summary>
        public int ResolveSource(string label)
        {
            uint i = _core != null ? _core.Program.FindSource(label) : Interop.BrainC.None;
            return i == Interop.BrainC.None ? -1 : (int)i;
        }

        /// <summary>
        /// The channel adapter: holds <paramref name="value"/> on In channel
        /// <paramref name="channel"/> from <paramref name="source"/>, pushed before every tick
        /// until replaced or released. AI scripts call it with their source's index. False for
        /// an index out of range or while disabled.
        /// </summary>
        public bool PushInput(int channel, in BrainValue value, int source = 0) =>
            _core != null && channel >= 0 && source >= 0 && _core.SetHeldInput((uint)channel, (uint)source, value);

        public bool PushInput(int channel, float value, int source = 0) => PushInput(channel, BrainValue.Float(value), source);
        public bool PushInput(int channel, Vector2 value, int source = 0) => PushInput(channel, BrainUnityMath.Float2(value), source);
        public bool PushInput(int channel, Vector3 value, int source = 0) => PushInput(channel, BrainUnityMath.Float3(value), source);
        public bool PushInput(int channel, bool value, int source = 0) => PushInput(channel, BrainValue.Bool(value), source);

        /// <summary>Pushes an event on <paramref name="channel"/> before the next tick only (an action that triggered).</summary>
        public bool TriggerInput(int channel, int source = 0) =>
            _core != null && channel >= 0 && source >= 0 && _core.TriggerInput((uint)channel, (uint)source, BrainValue.Event());

        /// <summary>Stops pushing <paramref name="channel"/> from <paramref name="source"/>; the channel takes its default on ticks nobody pushes.</summary>
        public void ReleaseInput(int channel, int source = 0)
        {
            if (_core != null && channel >= 0 && source >= 0)
                _core.ClearInput((uint)channel, (uint)source);
        }

        /// <summary>A drag sample on rig input <paramref name="rigInput"/> (direct manipulation), taken at the next tick.</summary>
        public bool PushDrag(int rigInput, in BrainValue value) => _core != null && rigInput >= 0 && _core.Brain.PushDrag((uint)rigInput, value);

        /// <summary>Releases the drag on <paramref name="rigInput"/>.</summary>
        public bool ReleaseDrag(int rigInput) => _core != null && rigInput >= 0 && _core.Brain.ReleaseDrag((uint)rigInput);

        /// <summary>
        /// Rollback: writes the brain's state into <paramref name="buffer"/>, reallocating it
        /// (Persistent) when too small, and returns the snapshot's length. The size varies
        /// from tick to tick. 0 while disabled or for a failed instance.
        /// </summary>
        public unsafe int SaveSnapshot(ref NativeArray<byte> buffer)
        {
            if (_core == null)
                return 0;
            int need = _core.Brain.SnapshotSize;
            if (!buffer.IsCreated || buffer.Length < need)
            {
                if (buffer.IsCreated)
                    buffer.Dispose();
                buffer = new NativeArray<byte>(Math.Max(need, 64), Allocator.Persistent, NativeArrayOptions.UninitializedMemory);
            }
            return _core.Brain.Snapshot((byte*)NativeArrayUnsafeUtility.GetUnsafePtr(buffer), buffer.Length);
        }

        /// <summary>
        /// Rollback: restores the first <paramref name="length"/> bytes of
        /// <paramref name="buffer"/> and hands the rig the resets the restore queued. False,
        /// with nothing changed, for a snapshot of another program or seed. Resimulate with
        /// <see cref="Resimulate"/>.
        /// </summary>
        public unsafe bool RestoreSnapshot(NativeArray<byte> buffer, int length)
        {
            if (_core == null || !buffer.IsCreated || length < 0 || length > buffer.Length)
                return false;
            var bytes = new ReadOnlySpan<byte>(NativeArrayUnsafeUtility.GetUnsafeReadOnlyPtr(buffer), length);
            return _core.RestoreState(bytes);
        }

        /// <summary>
        /// Runs <paramref name="ticks"/> ticks at once after a restore, with the inputs the
        /// caller pushes per tick from <see cref="BrainStepListener.BeforeTick"/> or held.
        /// With <paramref name="suppressEffects"/>, events and capsule motion of the replayed
        /// ticks do not reach Unity.
        /// </summary>
        public void Resimulate(int ticks, bool suppressEffects = true)
        {
            if (_core == null)
                return;
            _core.Resimulating = suppressEffects;
            try
            {
                for (int i = 0; i < ticks; ++i)
                    _core.Step();
            }
            finally
            {
                _core.Resimulating = false;
            }
        }

        void AfterTick(BrainCharacterCore core)
        {
            _poseBridge?.Push(core.PreviousPose, core.CurrentPose);

            for (int i = 0; i < core.EventCount; ++i)
            {
                BrainQueuedEvent e = core.GetEvent(i);
                EventRaised?.Invoke(new BrainEventArgs(this, e.Output, _outputLabels[e.Output], e.Phase, core.GetPayload(e)));
                _eventsByOutput[e.Output]?.Invoke(e.Phase);
            }

            if (characterController != null && applyCapsuleMotion && core.CapsuleMoved)
            {
                // Character space: the brain's velocity is relative to the character.
                Vector3 local = BrainUnityMath.DirectionToUnity(core.Conversion, core.CapsuleDX, core.CapsuleDY, core.CapsuleDZ);
                characterController.Move(transform.TransformDirection(local));
            }
            if (_positionChannel != Interop.BrainC.None)
                core.SetHeldInput(_positionChannel, _feedbackSource, BrainUnityMath.PointToRig(core.Conversion, transform.position));
            if (_velocityChannel != Interop.BrainC.None && characterController != null)
                core.SetHeldInput(_velocityChannel, _feedbackSource, BrainUnityMath.DirectionToRig(core.Conversion, characterController.velocity));
        }

        sealed class Listener : BrainStepListener
        {
            readonly BrainCharacter _owner;

            public Listener(BrainCharacter owner)
            {
                _owner = owner;
            }

            public override void AfterTick(BrainCharacterCore core) => _owner.AfterTick(core);

            public override void OnDragReleased(BrainCharacterCore core, uint rigInput, in BrainValue value, BrainManipCommit commit) =>
                _owner.DragReleased?.Invoke(_owner, rigInput, value, commit);
        }
    }
}
