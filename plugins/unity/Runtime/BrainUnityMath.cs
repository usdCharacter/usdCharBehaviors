#nullable enable
using UnityEngine;

namespace UsdBrain.Unity
{
    /// <summary>Conversions between the engine-independent types and UnityEngine's.</summary>
    public static class BrainUnityMath
    {
        public static Vector3 Position(in RigTrs t) => new Vector3(t.PX, t.PY, t.PZ);
        public static Quaternion Rotation(in RigTrs t) => new Quaternion(t.QX, t.QY, t.QZ, t.QW);
        public static Vector3 Scale(in RigTrs t) => new Vector3(t.SX, t.SY, t.SZ);

        /// <summary>A rig-space point (rig axes and units) as a Unity vector in metres: s C p.</summary>
        public static Vector3 PointToUnity(in RigSpaceConversion c, float x, float y, float z)
        {
            c.PointToEngine(x, y, z, out double ex, out double ey, out double ez);
            return new Vector3((float)ex, (float)ey, (float)ez);
        }

        /// <summary>A rig-axes direction or velocity as Unity axes, without unit scaling: C v.</summary>
        public static Vector3 DirectionToUnity(in RigSpaceConversion c, double x, double y, double z)
        {
            c.DirectionToEngine(x, y, z, out double ex, out double ey, out double ez);
            return new Vector3((float)ex, (float)ey, (float)ez);
        }

        /// <summary>A Unity point in metres as a Float3 in rig axes and units: C^T p / s.</summary>
        public static BrainValue PointToRig(in RigSpaceConversion c, Vector3 p)
        {
            c.PointToRig(p.x, p.y, p.z, out double x, out double y, out double z);
            return BrainValue.Float3((float)x, (float)y, (float)z);
        }

        /// <summary>A Unity direction or velocity as a Float3 in rig axes: C^T v.</summary>
        public static BrainValue DirectionToRig(in RigSpaceConversion c, Vector3 v)
        {
            c.DirectionToRig(v.x, v.y, v.z, out double x, out double y, out double z);
            return BrainValue.Float3((float)x, (float)y, (float)z);
        }

        public static BrainValue Float2(Vector2 v) => BrainValue.Float2(v.x, v.y);
        public static BrainValue Float3(Vector3 v) => BrainValue.Float3(v.x, v.y, v.z);
    }
}
