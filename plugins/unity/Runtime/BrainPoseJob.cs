#nullable enable
using System;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Animations;
using UnityEngine.Playables;

namespace UsdBrain.Unity
{
    /// <summary>
    /// Writes rigExec's pose onto the skeleton inside the Animator's evaluation: for each
    /// bound Transform, the blend of the last two fixed steps' engine-space local transforms
    /// at <see cref="Alpha"/>. The struct holds only NativeArrays and blittable values, so
    /// Burst can compile it (it carries [BurstCompile] when com.unity.burst is installed).
    /// </summary>
#if USDBRAIN_BURST
    [global::Unity.Burst.BurstCompile]
#endif
    public struct BrainPoseJob : IAnimationJob
    {
        /// <summary>One handle per bound Transform.</summary>
        [ReadOnly] public NativeArray<TransformStreamHandle> Handles;
        /// <summary>The rig joint each handle shows.</summary>
        [ReadOnly] public NativeArray<int> Joints;
        /// <summary>Engine-space local transforms per rig joint, after the step before the last one.</summary>
        [ReadOnly] public NativeArray<RigTrs> Previous;
        /// <summary>Engine-space local transforms per rig joint, after the last step.</summary>
        [ReadOnly] public NativeArray<RigTrs> Current;
        /// <summary>0 shows <see cref="Previous"/>, 1 shows <see cref="Current"/>.</summary>
        public float Alpha;

        public void ProcessRootMotion(AnimationStream stream)
        {
        }

        public void ProcessAnimation(AnimationStream stream)
        {
            for (int i = 0; i < Handles.Length; ++i)
            {
                TransformStreamHandle handle = Handles[i];
                if (!handle.IsValid(stream))
                    continue;
                int joint = Joints[i];
                RigTrs t = RigTrs.Blend(Previous[joint], Current[joint], Alpha);
                handle.SetLocalPosition(stream, new Vector3(t.PX, t.PY, t.PZ));
                handle.SetLocalRotation(stream, new Quaternion(t.QX, t.QY, t.QZ, t.QW));
                handle.SetLocalScale(stream, new Vector3(t.SX, t.SY, t.SZ));
            }
        }
    }

    /// <summary>
    /// The pose bridge: a PlayableGraph with one AnimationScriptPlayable running
    /// <see cref="BrainPoseJob"/> into the character's Animator, which needs no controller.
    /// The engine's own animation graph is bypassed for the bound bones; blending already
    /// happened inside rigExec. <see cref="Push"/> copies a new pair of poses in after each
    /// fixed step (main thread); <see cref="SetAlpha"/> sets the render-frame blend.
    /// Neither allocates.
    /// </summary>
    public sealed class BrainPoseBridge : IDisposable
    {
        PlayableGraph _graph;
        AnimationScriptPlayable _playable;
        NativeArray<TransformStreamHandle> _handles;
        NativeArray<int> _joints;
        NativeArray<RigTrs> _previous;
        NativeArray<RigTrs> _current;

        /// <summary>
        /// Binds <paramref name="bones"/> (each showing rig joint <paramref name="joints"/>[i])
        /// to <paramref name="animator"/>'s stream and starts the graph.
        /// </summary>
        public BrainPoseBridge(Animator animator, Transform[] bones, int[] joints, int jointCount, string name)
        {
            if (bones.Length != joints.Length)
                throw new ArgumentException("one rig joint per bone", nameof(joints));
            _handles = new NativeArray<TransformStreamHandle>(bones.Length, Allocator.Persistent);
            _joints = new NativeArray<int>(joints, Allocator.Persistent);
            _previous = new NativeArray<RigTrs>(jointCount, Allocator.Persistent);
            _current = new NativeArray<RigTrs>(jointCount, Allocator.Persistent);
            for (int i = 0; i < bones.Length; ++i)
                _handles[i] = animator.BindStreamTransform(bones[i]);

            _graph = PlayableGraph.Create(name);
            _graph.SetTimeUpdateMode(DirectorUpdateMode.GameTime);
            var job = new BrainPoseJob
            {
                Handles = _handles,
                Joints = _joints,
                Previous = _previous,
                Current = _current,
                Alpha = 1f,
            };
            _playable = AnimationScriptPlayable.Create(_graph, job);
            AnimationPlayableOutput output = AnimationPlayableOutput.Create(_graph, name, animator);
            output.SetSourcePlayable(_playable);
            _graph.Play();
        }

        /// <summary>Copies the two poses the job blends between.</summary>
        public unsafe void Push(ReadOnlySpan<RigTrs> previous, ReadOnlySpan<RigTrs> current)
        {
            int n = Math.Min(_current.Length, Math.Min(previous.Length, current.Length));
            var p = new Span<RigTrs>(NativeArrayUnsafeUtility.GetUnsafePtr(_previous), _previous.Length);
            var c = new Span<RigTrs>(NativeArrayUnsafeUtility.GetUnsafePtr(_current), _current.Length);
            previous.Slice(0, n).CopyTo(p);
            current.Slice(0, n).CopyTo(c);
        }

        /// <summary>The blend the next evaluation shows: 0 the previous step, 1 the last.</summary>
        public void SetAlpha(float alpha)
        {
            BrainPoseJob job = _playable.GetJobData<BrainPoseJob>();
            job.Alpha = alpha;
            _playable.SetJobData(job);
        }

        public void Dispose()
        {
            if (_graph.IsValid())
                _graph.Destroy();
            if (_handles.IsCreated)
                _handles.Dispose();
            if (_joints.IsCreated)
                _joints.Dispose();
            if (_previous.IsCreated)
                _previous.Dispose();
            if (_current.IsCreated)
                _current.Dispose();
        }
    }
}
