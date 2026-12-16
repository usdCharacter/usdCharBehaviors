#nullable enable
using System;
using System.Runtime.InteropServices;

namespace UsdBrain
{
    /// <summary>The type tag of a <see cref="BrainValue"/>, numbered as brain_value_type.</summary>
    public enum BrainValueType : byte
    {
        Bool = 0,
        Int = 1,
        Float = 2,
        Float2 = 3,
        Float3 = 4,
        Quatf = 5,
        Event = 6,
        /// <summary>What a type lookup returns for an index out of range (0xff).</summary>
        None = 0xff,
    }

    /// <summary>The kind of a program output, numbered as brain_output_kind.</summary>
    public enum BrainOutputKind : byte
    {
        RigBinding = 0,
        LayerDrive = 1,
        Event = 2,
        Locomotion = 3,
        None = 0xff,
    }

    /// <summary>The phase an event output reports, numbered as brain_event_phase.</summary>
    public enum BrainEventPhase : byte
    {
        /// <summary>An event with no window triggered.</summary>
        Fire = 0,
        /// <summary>An event with a window triggered; its window is now open.</summary>
        Open = 1,
        /// <summary>That window has run its length.</summary>
        Close = 2,
    }

    /// <summary>What the host keeps of a released drag, numbered as brain_manip_commit.</summary>
    public enum BrainManipCommit : byte
    {
        None = 0,
        Animation = 1,
        Default = 2,
        Layer = 3,
        /// <summary>What brain_program_manip_commit returns for no program (0xff).</summary>
        Unknown = 0xff,
    }

    /// <summary>A sensor's kind, numbered as brain::SensorKind.</summary>
    public enum BrainSensorKind : byte
    {
        Sight = 0,
        Hearing = 1,
        NavQuery = 2,
        Raycast = 3,
        Proximity = 4,
        None = 0xff,
    }

    /// <summary>
    /// A rig host input's value kind, numbered as rigExec::RigExecHostValueKind.
    /// The brain only ever sends Double, Float, Bool, Int, Matrix4d, Vec3d and Vec3f.
    /// </summary>
    public enum RigHostValueKind : byte
    {
        Double = 0,
        Float = 1,
        Bool = 2,
        Int = 3,
        Matrix4d = 4,
        Token = 5,
        Vec3d = 6,
        Vec3f = 7,
        IntArray = 8,
        FloatArray = 9,
        DoubleArray = 10,
        Vec2fArray = 11,
        Vec3fArray = 12,
        Vec3dArray = 13,
        Matrix4dArray = 14,
        TokenArray = 15,
        BoolArray = 16,
        Vec3i = 17,
        None = 0xff,
    }

    /// <summary>
    /// brain_value: a type tag at offset 0 (three bytes of padding follow), an int at
    /// offset 4 (bool, int, event) and four floats at offset 8 (float, float2, float3,
    /// quatf as x, y, z, w). 24 bytes, blittable. Values the library returns have every
    /// byte written and unused components zero, so two of them compare equal with
    /// <see cref="BitwiseEquals"/> exactly when the library considers them equal.
    /// </summary>
    [StructLayout(LayoutKind.Explicit, Size = 24)]
    public struct BrainValue : IEquatable<BrainValue>
    {
        /// <summary>The size in bytes, as brain_c.h states it.</summary>
        public const int Size = 24;

        [FieldOffset(0)] public byte Type;
        [FieldOffset(4)] public int I;
        [FieldOffset(8)] public float F0;
        [FieldOffset(12)] public float F1;
        [FieldOffset(16)] public float F2;
        [FieldOffset(20)] public float F3;

        /// <summary>The type tag as an enum.</summary>
        public BrainValueType ValueType => (BrainValueType)Type;

        public static BrainValue Bool(bool value) => new BrainValue { Type = (byte)BrainValueType.Bool, I = value ? 1 : 0 };
        public static BrainValue Int(int value) => new BrainValue { Type = (byte)BrainValueType.Int, I = value };
        /// <summary>An event value: 1 on the tick the event is pushed.</summary>
        public static BrainValue Event(bool value = true) => new BrainValue { Type = (byte)BrainValueType.Event, I = value ? 1 : 0 };
        public static BrainValue Float(float x) => new BrainValue { Type = (byte)BrainValueType.Float, F0 = x };
        public static BrainValue Float2(float x, float y) => new BrainValue { Type = (byte)BrainValueType.Float2, F0 = x, F1 = y };
        public static BrainValue Float3(float x, float y, float z) => new BrainValue { Type = (byte)BrainValueType.Float3, F0 = x, F1 = y, F2 = z };
        /// <summary>A rotation quaternion as x, y, z, w.</summary>
        public static BrainValue Quatf(float x, float y, float z, float w) => new BrainValue { Type = (byte)BrainValueType.Quatf, F0 = x, F1 = y, F2 = z, F3 = w };

        /// <summary>The zero of <paramref name="type"/> (identity for Quatf).</summary>
        public static BrainValue Zero(BrainValueType type)
        {
            var v = new BrainValue { Type = (byte)type };
            if (type == BrainValueType.Quatf)
                v.F3 = 1;
            return v;
        }

        /// <summary>True for a Bool, Int or Event value whose int is non-zero, or a float value whose first component is non-zero.</summary>
        public bool AsBool()
        {
            switch ((BrainValueType)Type)
            {
                case BrainValueType.Bool:
                case BrainValueType.Int:
                case BrainValueType.Event:
                    return I != 0;
                default:
                    return F0 != 0;
            }
        }

        /// <summary>Equality of the type, the int and the bits of every float (NaN equals the same NaN; +0 differs from -0).</summary>
        public bool BitwiseEquals(in BrainValue other)
        {
            return Type == other.Type && I == other.I &&
                   BitConverter.SingleToInt32Bits(F0) == BitConverter.SingleToInt32Bits(other.F0) &&
                   BitConverter.SingleToInt32Bits(F1) == BitConverter.SingleToInt32Bits(other.F1) &&
                   BitConverter.SingleToInt32Bits(F2) == BitConverter.SingleToInt32Bits(other.F2) &&
                   BitConverter.SingleToInt32Bits(F3) == BitConverter.SingleToInt32Bits(other.F3);
        }

        /// <inheritdoc cref="BitwiseEquals"/>
        public bool Equals(BrainValue other) => BitwiseEquals(other);

        public override bool Equals(object? obj) => obj is BrainValue other && BitwiseEquals(other);

        public override int GetHashCode()
        {
            unchecked
            {
                int h = Type;
                h = h * 31 + I;
                h = h * 31 + BitConverter.SingleToInt32Bits(F0);
                h = h * 31 + BitConverter.SingleToInt32Bits(F1);
                h = h * 31 + BitConverter.SingleToInt32Bits(F2);
                h = h * 31 + BitConverter.SingleToInt32Bits(F3);
                return h;
            }
        }

        public override string ToString()
        {
            switch ((BrainValueType)Type)
            {
                case BrainValueType.Bool: return I != 0 ? "true" : "false";
                case BrainValueType.Int: return I.ToString(System.Globalization.CultureInfo.InvariantCulture);
                case BrainValueType.Event: return I != 0 ? "event" : "no event";
                case BrainValueType.Float: return F0.ToString("R", System.Globalization.CultureInfo.InvariantCulture);
                case BrainValueType.Float2: return string.Format(System.Globalization.CultureInfo.InvariantCulture, "({0}, {1})", F0, F1);
                case BrainValueType.Float3: return string.Format(System.Globalization.CultureInfo.InvariantCulture, "({0}, {1}, {2})", F0, F1, F2);
                case BrainValueType.Quatf: return string.Format(System.Globalization.CultureInfo.InvariantCulture, "({0}, {1}, {2}, {3})", F0, F1, F2, F3);
                default: return "type " + Type.ToString(System.Globalization.CultureInfo.InvariantCulture);
            }
        }
    }

    /// <summary>What brain_joint_loop_step commands per joint, numbered as brain_joint_mode.</summary>
    public enum BrainJointMode : byte
    {
        Position = 0,
        Hold = 1,
        Damp = 2,
        ZeroTorque = 3,
    }

    /// <summary>Why a joint loop tripped, numbered as brain_trip_reason.</summary>
    public enum BrainTripReason : byte
    {
        None = 0,
        EStop = 1,
        Watchdog = 2,
        Torque = 3,
        BadInput = 4,
        Dynamics = 5,
    }

    /// <summary>Where a hardware bridge joint's target is read, numbered as brain_joint_source.</summary>
    public enum BrainJointSource : byte
    {
        FromPoseMatrix = 0,
        FromOpOutput = 1,
        FromRigInput = 2,
        None = 0xff,
    }
}
