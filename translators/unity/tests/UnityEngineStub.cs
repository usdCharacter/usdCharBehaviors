// A stub of the UnityEngine API the Unity glue behaviour uses, so that its
// C# is type-checked without Unity (translators/tests/compileUnityGlue.cmake).
// Only what the glue calls, with the signatures Unity documents; no bodies
// that do anything.
namespace UnityEngine
{
    public class Object { }
    public class Component : Object { public T GetComponent<T>() => default; }
    public class Behaviour : Component { public bool enabled; }
    public class MonoBehaviour : Behaviour { public Coroutine StartCoroutine(System.Collections.IEnumerator routine) => null; }
    public class Coroutine { }
    public class YieldInstruction { }
    public sealed class WaitForFixedUpdate : YieldInstruction { }
    public class TextAsset : Object { public string text => ""; }
    public struct AnimatorStateInfo { public int shortNameHash => 0; }
    public struct AnimatorTransitionInfo { public int userNameHash => 0; }
    public class Animator : Behaviour
    {
        public bool applyRootMotion;
        public static int StringToHash(string name) => 0;
        public void SetBool(string name, bool value) { }
        public void SetFloat(string name, float value) { }
        public void SetInteger(string name, int value) { }
        public void SetLayerWeight(int layerIndex, float weight) { }
        public bool IsInTransition(int layerIndex) => false;
        public AnimatorStateInfo GetCurrentAnimatorStateInfo(int layerIndex) => default;
        public AnimatorStateInfo GetNextAnimatorStateInfo(int layerIndex) => default;
        public AnimatorTransitionInfo GetAnimatorTransitionInfo(int layerIndex) => default;
    }
    public class CharacterController : Component { public int Move(Vector3 motion) => 0; }
    public static class JsonUtility { public static T FromJson<T>(string json) => default; }
    public static class Mathf
    {
        public static float Min(float a, float b) => a < b ? a : b;
        public static float Max(float a, float b) => a > b ? a : b;
        public static float Clamp(float v, float a, float b) => v < a ? a : v > b ? b : v;
    }
    public struct Vector2
    {
        public float x, y;
        public Vector2(float x, float y) { this.x = x; this.y = y; }
        public static Vector2 zero => default;
        public static bool operator ==(Vector2 a, Vector2 b) => a.x == b.x && a.y == b.y;
        public static bool operator !=(Vector2 a, Vector2 b) => !(a == b);
        public override bool Equals(object o) => o is Vector2 v && v == this;
        public override int GetHashCode() => 0;
    }
    public struct Vector3
    {
        public float x, y, z;
        public Vector3(float x, float y, float z) { this.x = x; this.y = y; this.z = z; }
        public static Vector3 zero => default;
        public float magnitude => 0;
        public static Vector3 operator *(Vector3 a, float d) => a;
        public static Vector3 operator +(Vector3 a, Vector3 b) => a;
        public static Vector3 operator -(Vector3 a, Vector3 b) => a;
        public static bool operator ==(Vector3 a, Vector3 b) => a.x == b.x && a.y == b.y && a.z == b.z;
        public static bool operator !=(Vector3 a, Vector3 b) => !(a == b);
        public override bool Equals(object o) => o is Vector3 v && v == this;
        public override int GetHashCode() => 0;
    }
}
