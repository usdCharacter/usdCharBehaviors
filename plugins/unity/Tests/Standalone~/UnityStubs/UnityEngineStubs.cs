// TEST-ONLY STUBS (see UnityStubs.csproj): declarations only, every body throws.
using System;
using System.Collections;
using System.Collections.Generic;

namespace UnityEngine
{
    static class Stub
    {
        public static Exception Fail() => new NotSupportedException("Unity API stub: compile-only");
    }

    public class Object
    {
        public string name { get => throw Stub.Fail(); set => throw Stub.Fail(); }
        public static void Destroy(Object obj) => throw Stub.Fail();
        public static void DestroyImmediate(Object obj) => throw Stub.Fail();
        public static bool operator ==(Object a, Object b) => throw Stub.Fail();
        public static bool operator !=(Object a, Object b) => throw Stub.Fail();
        public static implicit operator bool(Object exists) => throw Stub.Fail();
    }

    public class ScriptableObject : Object
    {
        public static T CreateInstance<T>() where T : ScriptableObject => throw Stub.Fail();
    }

    public class Component : Object
    {
        public Transform transform => throw Stub.Fail();
        public GameObject gameObject => throw Stub.Fail();
        public T GetComponent<T>() => throw Stub.Fail();
        public T[] GetComponentsInChildren<T>(bool includeInactive) => throw Stub.Fail();
    }

    public class Behaviour : Component
    {
        public bool enabled { get => throw Stub.Fail(); set => throw Stub.Fail(); }
    }

    public class MonoBehaviour : Behaviour
    {
    }

    public sealed class GameObject : Object
    {
        public GameObject(string name) => throw Stub.Fail();
        public Transform transform => throw Stub.Fail();
        public void SetActive(bool value) => throw Stub.Fail();
        public T AddComponent<T>() where T : Component => throw Stub.Fail();
        public T GetComponent<T>() => throw Stub.Fail();
        public static GameObject CreatePrimitive(PrimitiveType type) => throw Stub.Fail();
    }

    public enum PrimitiveType { Sphere, Capsule, Cylinder, Cube, Plane, Quad }

    public class Transform : Component, IEnumerable
    {
        public Vector3 position { get => throw Stub.Fail(); set => throw Stub.Fail(); }
        public Vector3 forward => throw Stub.Fail();
        public Vector3 localPosition { get => throw Stub.Fail(); set => throw Stub.Fail(); }
        public Quaternion localRotation { get => throw Stub.Fail(); set => throw Stub.Fail(); }
        public Vector3 localScale { get => throw Stub.Fail(); set => throw Stub.Fail(); }
        public void SetParent(Transform parent, bool worldPositionStays) => throw Stub.Fail();
        public Transform Find(string path) => throw Stub.Fail();
        public bool IsChildOf(Transform parent) => throw Stub.Fail();
        public Vector3 TransformDirection(Vector3 direction) => throw Stub.Fail();
        public Vector3 InverseTransformPoint(Vector3 position) => throw Stub.Fail();
        public IEnumerator GetEnumerator() => throw Stub.Fail();
    }

    public class Collider : Component
    {
        public Vector3 ClosestPoint(Vector3 position) => throw Stub.Fail();
    }

    public class CharacterController : Collider
    {
        public Vector3 velocity => throw Stub.Fail();
        public CollisionFlags Move(Vector3 motion) => throw Stub.Fail();
    }

    [Flags]
    public enum CollisionFlags { None = 0, Sides = 1, Above = 2, Below = 4 }

    public class Animator : Behaviour
    {
    }

    public struct Vector2
    {
        public float x, y;
        public Vector2(float x, float y) { this.x = x; this.y = y; }
        public static Vector2 operator *(Vector2 a, float d) => throw Stub.Fail();
    }

    public struct Vector3
    {
        public float x, y, z;
        public Vector3(float x, float y, float z) { this.x = x; this.y = y; this.z = z; }
        public static Vector3 zero => default;
        public float magnitude => throw Stub.Fail();
        public static float Distance(Vector3 a, Vector3 b) => throw Stub.Fail();
        public static float Dot(Vector3 a, Vector3 b) => throw Stub.Fail();
        public static Vector3 operator -(Vector3 a, Vector3 b) => throw Stub.Fail();
        public static Vector3 operator +(Vector3 a, Vector3 b) => throw Stub.Fail();
        public static Vector3 operator *(Vector3 a, float d) => throw Stub.Fail();
        public static Vector3 operator /(Vector3 a, float d) => throw Stub.Fail();
        public Vector3 normalized => throw Stub.Fail();
    }

    public struct Quaternion
    {
        public float x, y, z, w;
        public Quaternion(float x, float y, float z, float w) { this.x = x; this.y = y; this.z = z; this.w = w; }
        public static Quaternion identity => throw Stub.Fail();
        public static Quaternion AngleAxis(float angle, Vector3 axis) => throw Stub.Fail();
    }

    public struct Matrix4x4
    {
        public float this[int row, int column] { get => throw Stub.Fail(); set => throw Stub.Fail(); }
        public static Matrix4x4 TRS(Vector3 pos, Quaternion q, Vector3 s) => throw Stub.Fail();
        public Vector3 MultiplyPoint3x4(Vector3 point) => throw Stub.Fail();
    }

    public struct LayerMask
    {
        public int value { get => throw Stub.Fail(); set => throw Stub.Fail(); }
        public static implicit operator int(LayerMask mask) => throw Stub.Fail();
        public static implicit operator LayerMask(int intVal) => throw Stub.Fail();
    }

    public struct RaycastHit
    {
        public float distance => throw Stub.Fail();
        public Vector3 point => throw Stub.Fail();
        public Collider collider => throw Stub.Fail();
    }

    public enum QueryTriggerInteraction { UseGlobal = 0, Ignore = 1, Collide = 2 }

    public static class Physics
    {
        public static bool Raycast(Vector3 origin, Vector3 direction, out RaycastHit hitInfo, float maxDistance, int layerMask,
                                   QueryTriggerInteraction queryTriggerInteraction) => throw Stub.Fail();
        public static int OverlapSphereNonAlloc(Vector3 position, float radius, Collider[] results, int layerMask,
                                                QueryTriggerInteraction queryTriggerInteraction) => throw Stub.Fail();
        public static bool Linecast(Vector3 start, Vector3 end, out RaycastHit hitInfo, int layerMask,
                                    QueryTriggerInteraction queryTriggerInteraction) => throw Stub.Fail();
    }

    public static class Time
    {
        public static float time => throw Stub.Fail();
        public static float fixedTime => throw Stub.Fail();
        public static float fixedDeltaTime => throw Stub.Fail();
    }

    public static class Mathf
    {
        public const float Deg2Rad = 0.0174532924f;
        public static float Cos(float f) => throw Stub.Fail();
        public static float Sqrt(float f) => throw Stub.Fail();
        public static float Clamp(float value, float min, float max) => throw Stub.Fail();
    }

    public static class Debug
    {
        public static void LogError(object message, Object context) => throw Stub.Fail();
        public static void LogWarning(object message, Object context) => throw Stub.Fail();
        public static void LogException(Exception exception, Object context) => throw Stub.Fail();
    }

    public static class Application
    {
        public static bool isPlaying => throw Stub.Fail();
    }

    public enum LogType { Error = 0, Assert = 1, Warning = 2, Log = 3, Exception = 4 }

    public class WaitForFixedUpdate
    {
    }

    [AttributeUsage(AttributeTargets.Field)]
    public sealed class SerializeField : Attribute { }

    [AttributeUsage(AttributeTargets.Field)]
    public sealed class HideInInspector : Attribute { }

    [AttributeUsage(AttributeTargets.Field, AllowMultiple = true)]
    public class HeaderAttribute : Attribute
    {
        public HeaderAttribute(string header) { }
    }

    [AttributeUsage(AttributeTargets.Field, AllowMultiple = true)]
    public class TooltipAttribute : Attribute
    {
        public TooltipAttribute(string tooltip) { }
    }

    [AttributeUsage(AttributeTargets.Field)]
    public sealed class MinAttribute : Attribute
    {
        public MinAttribute(float min) { }
    }

    [AttributeUsage(AttributeTargets.Class)]
    public sealed class AddComponentMenu : Attribute
    {
        public AddComponentMenu(string menuName) { }
    }

    [AttributeUsage(AttributeTargets.Class)]
    public sealed class DisallowMultipleComponent : Attribute { }

    [AttributeUsage(AttributeTargets.Class)]
    public sealed class DefaultExecutionOrder : Attribute
    {
        public DefaultExecutionOrder(int order) { }
    }

    [AttributeUsage(AttributeTargets.Class, AllowMultiple = true)]
    public sealed class RequireComponent : Attribute
    {
        public RequireComponent(Type requiredComponent) { }
    }

    [AttributeUsage(AttributeTargets.Class)]
    public sealed class CreateAssetMenuAttribute : Attribute
    {
        public string menuName { get; set; }
        public string fileName { get; set; }
    }
}

namespace UnityEngine.Events
{
    public abstract class UnityEventBase
    {
    }

    public class UnityEvent<T0> : UnityEventBase
    {
        public void Invoke(T0 arg0) => throw UnityEngine.Stub.Fail();
    }
}

namespace UnityEngine.AI
{
    public enum NavMeshPathStatus { PathComplete = 0, PathPartial = 1, PathInvalid = 2 }

    public sealed class NavMeshPath
    {
        public NavMeshPathStatus status => throw UnityEngine.Stub.Fail();
        public int GetCornersNonAlloc(Vector3[] results) => throw UnityEngine.Stub.Fail();
    }

    public static class NavMesh
    {
        public const int AllAreas = -1;
        public static bool CalculatePath(Vector3 sourcePosition, Vector3 targetPosition, int areaMask, NavMeshPath path) =>
            throw UnityEngine.Stub.Fail();
    }
}

namespace UnityEngine.Playables
{
    public enum DirectorUpdateMode { DSPClock = 0, GameTime = 1, UnscaledGameTime = 2, Manual = 3 }

    public struct PlayableGraph
    {
        public static PlayableGraph Create(string name) => throw UnityEngine.Stub.Fail();
        public void SetTimeUpdateMode(DirectorUpdateMode value) => throw UnityEngine.Stub.Fail();
        public void Play() => throw UnityEngine.Stub.Fail();
        public bool IsValid() => throw UnityEngine.Stub.Fail();
        public void Destroy() => throw UnityEngine.Stub.Fail();
    }

    public interface IPlayable { }
    public interface IPlayableOutput { }

    public static class PlayableOutputExtensions
    {
        public static void SetSourcePlayable<U, V>(this U output, V value) where U : struct, IPlayableOutput where V : struct, IPlayable =>
            throw UnityEngine.Stub.Fail();
    }
}

namespace UnityEngine.Animations
{
    using UnityEngine.Playables;

    public struct AnimationStream
    {
    }

    public interface IAnimationJob
    {
        void ProcessAnimation(AnimationStream stream);
        void ProcessRootMotion(AnimationStream stream);
    }

    public struct TransformStreamHandle
    {
        public bool IsValid(AnimationStream stream) => throw UnityEngine.Stub.Fail();
        public void SetLocalPosition(AnimationStream stream, Vector3 position) => throw UnityEngine.Stub.Fail();
        public void SetLocalRotation(AnimationStream stream, Quaternion rotation) => throw UnityEngine.Stub.Fail();
        public void SetLocalScale(AnimationStream stream, Vector3 scale) => throw UnityEngine.Stub.Fail();
    }

    public struct AnimationScriptPlayable : IPlayable
    {
        public static AnimationScriptPlayable Create<T>(PlayableGraph graph, T jobData, int inputCount = 0)
            where T : struct, IAnimationJob => throw UnityEngine.Stub.Fail();
        public T GetJobData<T>() where T : struct, IAnimationJob => throw UnityEngine.Stub.Fail();
        public void SetJobData<T>(T jobData) where T : struct, IAnimationJob => throw UnityEngine.Stub.Fail();
    }

    public struct AnimationPlayableOutput : IPlayableOutput
    {
        public static AnimationPlayableOutput Create(PlayableGraph graph, string name, Animator target) =>
            throw UnityEngine.Stub.Fail();
    }

    public static class AnimatorJobExtensions
    {
        public static TransformStreamHandle BindStreamTransform(this Animator animator, Transform transform) =>
            throw UnityEngine.Stub.Fail();
    }
}

namespace UnityEngine.TestTools
{
    using System.Text.RegularExpressions;

    [AttributeUsage(AttributeTargets.Method)]
    public sealed class UnityTestAttribute : Attribute { }

    public static class LogAssert
    {
        public static void Expect(LogType type, Regex message) => throw UnityEngine.Stub.Fail();
    }
}

namespace Unity.Collections
{
    public enum Allocator { Invalid = 0, None = 1, Temp = 2, TempJob = 3, Persistent = 4 }
    public enum NativeArrayOptions { UninitializedMemory = 0, ClearMemory = 1 }

    [AttributeUsage(AttributeTargets.Field)]
    public sealed class ReadOnlyAttribute : Attribute { }

    public struct NativeArray<T> : IDisposable where T : struct
    {
        public NativeArray(int length, Allocator allocator, NativeArrayOptions options = NativeArrayOptions.ClearMemory) => throw UnityEngine.Stub.Fail();
        public NativeArray(T[] array, Allocator allocator) => throw UnityEngine.Stub.Fail();
        public int Length => throw UnityEngine.Stub.Fail();
        public bool IsCreated => throw UnityEngine.Stub.Fail();
        public T this[int index] { get => throw UnityEngine.Stub.Fail(); set => throw UnityEngine.Stub.Fail(); }
        public void Dispose() => throw UnityEngine.Stub.Fail();
    }
}

namespace Unity.Collections.LowLevel.Unsafe
{
    public static unsafe class NativeArrayUnsafeUtility
    {
        public static void* GetUnsafePtr<T>(NativeArray<T> nativeArray) where T : struct => throw UnityEngine.Stub.Fail();
        public static void* GetUnsafeReadOnlyPtr<T>(NativeArray<T> nativeArray) where T : struct => throw UnityEngine.Stub.Fail();
    }
}

namespace Unity.Burst
{
    [AttributeUsage(AttributeTargets.Class | AttributeTargets.Struct | AttributeTargets.Method)]
    public sealed class BurstCompileAttribute : Attribute { }
}

namespace UnityEngine.InputSystem
{
    public sealed class InputAction
    {
        public TValue ReadValue<TValue>() where TValue : struct => throw UnityEngine.Stub.Fail();
        public bool IsPressed() => throw UnityEngine.Stub.Fail();
        public bool WasPerformedThisFrame() => throw UnityEngine.Stub.Fail();
        public void Enable() => throw UnityEngine.Stub.Fail();
        public void Disable() => throw UnityEngine.Stub.Fail();
    }

    public class InputActionReference : ScriptableObject
    {
        public InputAction action => throw UnityEngine.Stub.Fail();
    }
}
