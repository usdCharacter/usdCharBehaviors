#nullable enable
using System;
using System.Runtime.InteropServices;
using UsdBrain.Interop;

namespace UsdBrain
{
    /// <summary>
    /// One running brain (brain_instance): created from a <see cref="BrainProgram"/>, ticked
    /// on a fixed step from one thread at a time. With a <see cref="RigProgram"/> the
    /// brain's rig writes go straight to that rig in native code; the other host callbacks
    /// go to the <see cref="BrainHostHandler"/>. The per-tick methods (pushes, feeds,
    /// <see cref="Tick"/>, the reads, snapshots into caller buffers) allocate nothing and
    /// box nothing. Dispose destroys the native instance; a finalizer does it for an
    /// instance that was never disposed.
    /// </summary>
    public sealed unsafe class BrainInstance : IDisposable
    {
        readonly BrainInstanceHandle _handle;
        readonly RigProgram? _rig;
        readonly BrainHostHandler? _handler;
        GCHandle _self;
        bool _rigRef;
        Exception? _callbackException;
        string _callbackName = string.Empty;

        BrainInstance(BrainProgram program, BrainHostHandler? handler, ulong seed, RigProgram? rig)
        {
            Program = program;
            _handler = handler;
            _rig = rig;
            // Weak: the native ctx must not keep the instance alive; the instance outlives
            // every tick because Tick runs on it.
            _self = GCHandle.Alloc(this, GCHandleType.Weak);
            try
            {
                BrainHost inner = HostTrampolines.Make(GCHandle.ToIntPtr(_self), rig == null);
                BrainHost host = default;
                if (rig != null)
                {
                    rig.Handle.DangerousAddRef(ref _rigRef);
                    host.StructSize = BrainHost.CurrentSize;
                    if (BrainRigC.brain_rig_make_host(rig.NativePtr, &inner, &host) == 0)
                        throw new BrainException("brain_rig_make_host refused the host");
                }
                else
                {
                    host = inner;
                }
                IntPtr native = BrainC.brain_create(program.NativePtr, &host, seed, out IntPtr error);
                if (native == IntPtr.Zero)
                    throw new BrainException(NativeText.TakeError(error, "brain_create failed"));
                if (error != IntPtr.Zero)
                    BrainC.brain_free_string(error);
                _handle = new BrainInstanceHandle(native);
            }
            catch
            {
                ReleaseManaged();
                throw;
            }
        }

        ~BrainInstance()
        {
            _handle?.Dispose();
            ReleaseManaged();
        }

        /// <summary>
        /// Creates an instance. <paramref name="seed"/> null uses the program's authored seed.
        /// With <paramref name="rig"/>, the instance writes into that rig, which stays open
        /// until this instance is disposed, and only one instance should write into one rig.
        /// Throws <see cref="BrainException"/> with the library's reason when refused.
        /// </summary>
        public static BrainInstance Create(BrainProgram program, BrainHostHandler? handler = null,
                                           ulong? seed = null, RigProgram? rig = null)
        {
            if (program == null)
                throw new ArgumentNullException(nameof(program));
            return new BrainInstance(program, handler, seed ?? program.Seed, rig);
        }

        /// <summary>The program this instance runs.</summary>
        public BrainProgram Program { get; }
        /// <summary>The rig the instance writes into, if any.</summary>
        public RigProgram? Rig => _rig;
        /// <summary>The handler the host callbacks reach.</summary>
        public BrainHostHandler? Handler => _handler;
        public BrainInstanceHandle Handle => _handle;

        /// <summary>The brain_instance pointer, for the raw <see cref="BrainC"/> functions.</summary>
        public IntPtr NativePtr
        {
            get
            {
                if (_handle.IsClosed)
                    throw new ObjectDisposedException(nameof(BrainInstance));
                return _handle.DangerousGetHandle();
            }
        }

        /// <summary>Queues a value on In channel <paramref name="channel"/> from source 0. False (and nothing changes) for a bad index, an Out channel, the wrong type or a non-finite value.</summary>
        public bool PushInput(uint channel, in BrainValue value)
        {
            fixed (BrainValue* v = &value)
                return BrainC.brain_push_input(NativePtr, channel, v) != 0;
        }

        /// <summary>Queues a value on In channel <paramref name="channel"/> from <paramref name="source"/>; also false for a disabled source.</summary>
        public bool PushInput(uint channel, uint source, in BrainValue value)
        {
            fixed (BrainValue* v = &value)
                return BrainC.brain_push_input_from(NativePtr, channel, source, v) != 0;
        }

        /// <summary>A drag sample on rig input <paramref name="rigInput"/> while the user holds it.</summary>
        public bool PushDrag(uint rigInput, in BrainValue value)
        {
            fixed (BrainValue* v = &value)
                return BrainC.brain_push_drag(NativePtr, rigInput, v, 1) != 0;
        }

        /// <summary>Releases the drag on <paramref name="rigInput"/>; the brain blends back over the program's release blend.</summary>
        public bool ReleaseDrag(uint rigInput) => BrainC.brain_push_drag(NativePtr, rigInput, null, 0) != 0;

        /// <summary>Marks <paramref name="rigInput"/> held or no longer held from outside, from the next tick: it counts toward the manip held flag, but the brain's own write goes on.</summary>
        public bool SetHeld(uint rigInput, bool held) =>
            BrainC.brain_set_held(NativePtr, rigInput, held ? 1 : 0) != 0;

        /// <summary>Feeds tap <paramref name="tap"/> a value from the rig's last evaluation.</summary>
        public bool FeedTap(uint tap, in BrainValue value)
        {
            fixed (BrainValue* v = &value)
                return BrainC.brain_feed_tap(NativePtr, tap, v) != 0;
        }

        /// <summary>Switches a source on or off from the next tick. False for a bad index.</summary>
        public bool SetSourceEnabled(uint source, bool enabled) =>
            BrainC.brain_set_source_enabled(NativePtr, source, enabled ? 1 : 0) != 0;

        public bool GetSourceEnabled(uint source) => BrainC.brain_get_source_enabled(NativePtr, source) != 0;

        /// <summary>The rig inputs a drag or SetHeld holds as of the last tick, ascending: returns how many there are and writes at most <paramref name="inputs"/>.Length of them.</summary>
        public int GetHeldRigInputs(Span<uint> inputs)
        {
            fixed (uint* p = inputs)
                return (int)BrainC.brain_held_rig_inputs(NativePtr, p, (uint)inputs.Length);
        }

        /// <summary>
        /// Feeds source <paramref name="source"/> from <paramref name="mind"/>'s Out channels
        /// (tick the mind first each step); null unlinks. False with the reason when refused.
        /// </summary>
        public bool SetUpstream(uint source, BrainInstance? mind, out string error)
        {
            IntPtr mindPtr = mind == null ? IntPtr.Zero : mind.NativePtr;
            int ok = BrainC.brain_set_upstream(NativePtr, source, mindPtr, out IntPtr nativeError);
            error = ok != 0 ? string.Empty : NativeText.TakeError(nativeError, "brain_set_upstream failed");
            if (ok != 0 && nativeError != IntPtr.Zero)
                BrainC.brain_free_string(nativeError);
            return ok != 0;
        }

        /// <summary>
        /// One fixed step. Host callbacks arrive inside it. If a managed callback threw, the
        /// tick still ran to its end and this then throws <see cref="BrainCallbackException"/>
        /// with the first exception.
        /// </summary>
        public void Tick()
        {
            if (!TryTick(out BrainCallbackException? failure))
                throw failure!;
        }

        /// <summary>
        /// <see cref="Tick"/> without the throw: false, with the exception, when a managed
        /// callback threw during the tick. Allocates nothing when no callback throws.
        /// </summary>
        public bool TryTick(out BrainCallbackException? callbackException)
        {
            BrainC.brain_tick(NativePtr);
            if (_callbackException == null)
            {
                callbackException = null;
                return true;
            }
            callbackException = new BrainCallbackException(_callbackName, _callbackException);
            _callbackException = null;
            return false;
        }

        /// <summary>Steps run so far.</summary>
        public ulong TickCount => BrainC.brain_tick_count(NativePtr);

        /// <summary>True after a native exception escaped a tick, until a restore succeeds. Managed callback exceptions never fail the instance.</summary>
        public bool IsFailed => BrainC.brain_is_failed(NativePtr) != 0;

        /// <summary>Why the instance failed; empty while it is not. Allocates a string.</summary>
        public string LastError => NativeText.FromUtf8(BrainC.brain_last_error(NativePtr)) ?? string.Empty;

        /// <summary>A slot's value in the slot's type; false for an index out of range.</summary>
        public bool GetSlot(uint slot, out BrainValue value)
        {
            value = default;
            fixed (BrainValue* v = &value)
                return BrainC.brain_get_slot(NativePtr, slot, v) != 0;
        }

        /// <summary>An Out channel's value in the channel's type; false for an In channel or an index out of range.</summary>
        public bool GetOutChannel(uint channel, out BrainValue value)
        {
            value = default;
            fixed (BrainValue* v = &value)
                return BrainC.brain_get_out_channel(NativePtr, channel, v) != 0;
        }

        /// <summary>The active state of <paramref name="machine"/>, or <see cref="BrainC.None"/> while it is not running.</summary>
        public uint GetActiveState(uint machine) => BrainC.brain_get_active_state(NativePtr, machine);

        /// <summary>The time of a layer drive's clip as of the last tick; false while it is not playing.</summary>
        public bool GetClipTime(uint output, out double seconds)
        {
            double s = 0;
            int ok = BrainC.brain_get_clip_time(NativePtr, output, &s);
            seconds = s;
            return ok != 0;
        }

        /// <summary>The value the brain last wrote to rig input <paramref name="rigInput"/>, before conversion; false when never written or last reset.</summary>
        public bool GetLastRigWrite(uint rigInput, out BrainValue value)
        {
            value = default;
            fixed (BrainValue* v = &value)
                return BrainC.brain_get_last_rig_write(NativePtr, rigInput, v) != 0;
        }

        /// <summary>The bytes a snapshot of the current state needs. Varies from tick to tick; ask every time.</summary>
        public int SnapshotSize => checked((int)(ulong)BrainC.brain_snapshot(NativePtr, null, UIntPtr.Zero));

        /// <summary>
        /// Writes the state into <paramref name="buffer"/> and returns its size. A return
        /// above buffer.Length means nothing was written; 0 means a failed instance.
        /// </summary>
        public int Snapshot(Span<byte> buffer)
        {
            fixed (byte* p = buffer)
                return checked((int)(ulong)BrainC.brain_snapshot(NativePtr, p, (UIntPtr)buffer.Length));
        }

        /// <summary><see cref="Snapshot(Span{byte})"/> into native memory (a NativeArray's pointer, say).</summary>
        public int Snapshot(byte* buffer, int capacity) =>
            checked((int)(ulong)BrainC.brain_snapshot(NativePtr, buffer, (UIntPtr)Math.Max(capacity, 0)));

        /// <summary>
        /// Puts a snapshot of the same program and seed back and clears a failure. False, with
        /// nothing changed, for anything else. Afterwards the rig is stale until the next
        /// tick; see <see cref="RigProgram.ApplyPendingResets"/>.
        /// </summary>
        public bool Restore(ReadOnlySpan<byte> snapshot)
        {
            fixed (byte* p = snapshot)
                return BrainC.brain_restore(NativePtr, p, (UIntPtr)snapshot.Length) != 0;
        }

        /// <summary><see cref="Restore(ReadOnlySpan{byte})"/> from native memory.</summary>
        public bool Restore(byte* snapshot, int size) =>
            BrainC.brain_restore(NativePtr, snapshot, (UIntPtr)Math.Max(size, 0)) != 0;

        /// <summary>The rig inputs the next tick will reset after a restore, ascending: returns the count and writes at most inputs.Length.</summary>
        public int GetPendingRigResets(Span<uint> inputs)
        {
            fixed (uint* p = inputs)
                return (int)BrainC.brain_pending_rig_resets(NativePtr, p, (uint)inputs.Length);
        }

        /// <summary>Destroys the native instance and releases the rig.</summary>
        public void Dispose()
        {
            _handle.Dispose();
            ReleaseManaged();
            GC.SuppressFinalize(this);
        }

        void ReleaseManaged()
        {
            if (_rigRef && _rig != null)
            {
                _rigRef = false;
                _rig.Handle.DangerousRelease();
            }
            if (_self.IsAllocated)
                _self.Free();
        }

        void RecordCallbackException(string callback, Exception exception)
        {
            if (_callbackException != null)
                return;
            _callbackName = callback;
            _callbackException = exception;
        }

        /// <summary>
        /// The static functions native code calls. Each is a static method with
        /// [MonoPInvokeCallback], as IL2CPP requires; ctx is a weak GCHandle to the
        /// <see cref="BrainInstance"/>. Each catches every exception, so none crosses into
        /// native code.
        /// </summary>
        static class HostTrampolines
        {
            static readonly SetRigInputCallback s_setRigInput = SetRigInput;
            static readonly ResetRigInputCallback s_resetRigInput = ResetRigInput;
            static readonly CommitRigInputsCallback s_commitRigInputs = CommitRigInputs;
            static readonly QuerySensorCallback s_querySensor = QuerySensor;
            static readonly EmitEventCallback s_emitEvent = EmitEvent;
            static readonly MoveCapsuleCallback s_moveCapsule = MoveCapsule;
            static readonly DragReleasedCallback s_dragReleased = DragReleased;

            static readonly IntPtr s_setRigInputPtr = Marshal.GetFunctionPointerForDelegate(s_setRigInput);
            static readonly IntPtr s_resetRigInputPtr = Marshal.GetFunctionPointerForDelegate(s_resetRigInput);
            static readonly IntPtr s_commitRigInputsPtr = Marshal.GetFunctionPointerForDelegate(s_commitRigInputs);
            static readonly IntPtr s_querySensorPtr = Marshal.GetFunctionPointerForDelegate(s_querySensor);
            static readonly IntPtr s_emitEventPtr = Marshal.GetFunctionPointerForDelegate(s_emitEvent);
            static readonly IntPtr s_moveCapsulePtr = Marshal.GetFunctionPointerForDelegate(s_moveCapsule);
            static readonly IntPtr s_dragReleasedPtr = Marshal.GetFunctionPointerForDelegate(s_dragReleased);

            public static BrainHost Make(IntPtr ctx, bool withRig)
            {
                return new BrainHost
                {
                    StructSize = BrainHost.CurrentSize,
                    Ctx = ctx,
                    SetRigInput = withRig ? s_setRigInputPtr : IntPtr.Zero,
                    ResetRigInput = withRig ? s_resetRigInputPtr : IntPtr.Zero,
                    CommitRigInputs = withRig ? s_commitRigInputsPtr : IntPtr.Zero,
                    QuerySensor = s_querySensorPtr,
                    EmitEvent = s_emitEventPtr,
                    MoveCapsule = s_moveCapsulePtr,
                    DragReleased = s_dragReleasedPtr,
                };
            }

            static BrainInstance? From(IntPtr ctx)
            {
                if (ctx == IntPtr.Zero)
                    return null;
                return GCHandle.FromIntPtr(ctx).Target as BrainInstance;
            }

            [MonoPInvokeCallback(typeof(SetRigInputCallback))]
            static int SetRigInput(IntPtr ctx, uint input, byte hostKind, void* value)
            {
                BrainInstance? self = null;
                try
                {
                    self = From(ctx);
                    BrainHostHandler? h = self?._handler;
                    return h != null && h.SetRigInput(input, (RigHostValueKind)hostKind, value) ? 1 : 0;
                }
                catch (Exception e)
                {
                    self?.RecordCallbackException("set_rig_input", e);
                    return 0;
                }
            }

            [MonoPInvokeCallback(typeof(ResetRigInputCallback))]
            static int ResetRigInput(IntPtr ctx, uint input)
            {
                BrainInstance? self = null;
                try
                {
                    self = From(ctx);
                    BrainHostHandler? h = self?._handler;
                    return h != null && h.ResetRigInput(input) ? 1 : 0;
                }
                catch (Exception e)
                {
                    self?.RecordCallbackException("reset_rig_input", e);
                    return 0;
                }
            }

            [MonoPInvokeCallback(typeof(CommitRigInputsCallback))]
            static void CommitRigInputs(IntPtr ctx)
            {
                BrainInstance? self = null;
                try
                {
                    self = From(ctx);
                    self?._handler?.CommitRigInputs();
                }
                catch (Exception e)
                {
                    self?.RecordCallbackException("commit_rig_inputs", e);
                }
            }

            [MonoPInvokeCallback(typeof(QuerySensorCallback))]
            static int QuerySensor(IntPtr ctx, uint sensor, BrainValue* result, float* confidence)
            {
                BrainInstance? self = null;
                try
                {
                    self = From(ctx);
                    BrainHostHandler? h = self?._handler;
                    if (h == null || result == null || confidence == null)
                        return 0;
                    return h.QuerySensor(sensor, ref *result, ref *confidence) ? 1 : 0;
                }
                catch (Exception e)
                {
                    self?.RecordCallbackException("query_sensor", e);
                    return 0;
                }
            }

            [MonoPInvokeCallback(typeof(EmitEventCallback))]
            static void EmitEvent(IntPtr ctx, uint evt, byte phase, BrainValue* payload, UIntPtr payloadCount)
            {
                BrainInstance? self = null;
                try
                {
                    self = From(ctx);
                    BrainHostHandler? h = self?._handler;
                    if (h == null)
                        return;
                    int count = payload == null ? 0 : checked((int)(ulong)payloadCount);
                    h.OnEvent(evt, (BrainEventPhase)phase, new ReadOnlySpan<BrainValue>(payload, count));
                }
                catch (Exception e)
                {
                    self?.RecordCallbackException("emit_event", e);
                }
            }

            [MonoPInvokeCallback(typeof(MoveCapsuleCallback))]
            static void MoveCapsule(IntPtr ctx, float* velocity, float dt)
            {
                BrainInstance? self = null;
                try
                {
                    self = From(ctx);
                    BrainHostHandler? h = self?._handler;
                    if (h == null || velocity == null)
                        return;
                    h.OnMoveCapsule(velocity[0], velocity[1], velocity[2], dt);
                }
                catch (Exception e)
                {
                    self?.RecordCallbackException("move_capsule", e);
                }
            }

            [MonoPInvokeCallback(typeof(DragReleasedCallback))]
            static void DragReleased(IntPtr ctx, uint rigInput, BrainValue* value, byte commit)
            {
                BrainInstance? self = null;
                try
                {
                    self = From(ctx);
                    BrainHostHandler? h = self?._handler;
                    if (h == null)
                        return;
                    BrainValue v = value == null ? default : *value;
                    h.OnDragReleased(rigInput, v, (BrainManipCommit)commit);
                }
                catch (Exception e)
                {
                    self?.RecordCallbackException("drag_released", e);
                }
            }
        }
    }
}
