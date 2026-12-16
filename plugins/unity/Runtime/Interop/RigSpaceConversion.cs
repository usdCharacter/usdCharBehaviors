#nullable enable
using System;
using System.Runtime.InteropServices;

namespace UsdBrain
{
    /// <summary>The rig's up axis (USD's upAxis of the stage the rig was authored on).</summary>
    public enum RigUpAxis : byte
    {
        Y = 0,
        Z = 1,
    }

    /// <summary>
    /// The engine axis negated to turn the rig's right-handed space into a left-handed one.
    /// Z negates the forward axis (USD +Z toward the viewer becomes Unity -Z); X negates
    /// the side axis, as Unity's FBX importer does.
    /// </summary>
    public enum RigMirrorAxis : byte
    {
        Z = 0,
        X = 1,
    }

    /// <summary>A local transform as an engine applies it: translation, rotation (x, y, z, w), scale. Blittable, 40 bytes.</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct RigTrs
    {
        public float PX, PY, PZ;
        public float QX, QY, QZ, QW;
        public float SX, SY, SZ;

        public static RigTrs Identity => new RigTrs { QW = 1, SX = 1, SY = 1, SZ = 1 };

        /// <summary>
        /// The transform between <paramref name="a"/> (t = 0) and <paramref name="b"/> (t = 1):
        /// translations and scales lerped, rotations normalized-lerped along the shorter arc.
        /// Render frames between two fixed steps use it. No managed state, so it runs in a
        /// Burst-compiled job.
        /// </summary>
        public static RigTrs Blend(in RigTrs a, in RigTrs b, float t)
        {
            float u = 1f - t;
            float dot = a.QX * b.QX + a.QY * b.QY + a.QZ * b.QZ + a.QW * b.QW;
            float s = dot < 0f ? -t : t;
            float x = a.QX * u + b.QX * s, y = a.QY * u + b.QY * s, z = a.QZ * u + b.QZ * s, w = a.QW * u + b.QW * s;
            float n = (float)Math.Sqrt(x * x + y * y + z * z + w * w);
            if (n > 0f)
            {
                x /= n;
                y /= n;
                z /= n;
                w /= n;
            }
            else
            {
                x = y = z = 0f;
                w = 1f;
            }
            return new RigTrs
            {
                PX = a.PX * u + b.PX * t, PY = a.PY * u + b.PY * t, PZ = a.PZ * u + b.PZ * t,
                QX = x, QY = y, QZ = z, QW = w,
                SX = a.SX * u + b.SX * t, SY = a.SY * u + b.SY * t, SZ = a.SZ * u + b.SZ * t,
            };
        }
    }

    /// <summary>
    /// An affine transform in column-vector convention (p' = L p + T), in double: the linear
    /// part's rows M00..M22 and the translation. The working type of
    /// <see cref="RigSpaceConversion"/>.
    /// </summary>
    public struct RigAffine
    {
        public double M00, M01, M02;
        public double M10, M11, M12;
        public double M20, M21, M22;
        public double TX, TY, TZ;

        public static RigAffine Identity => new RigAffine { M00 = 1, M11 = 1, M22 = 1 };

        /// <summary>
        /// A rigExec matrix (16 values, row-major, row-vector convention, translation in
        /// 12..14) as an affine in column-vector convention: the linear part transposed.
        /// </summary>
        public static RigAffine FromRowMajorRowVector(ReadOnlySpan<float> m)
        {
            if (m.Length < 16)
                throw new ArgumentException("a matrix is 16 values", nameof(m));
            return new RigAffine
            {
                M00 = m[0], M01 = m[4], M02 = m[8],
                M10 = m[1], M11 = m[5], M12 = m[9],
                M20 = m[2], M21 = m[6], M22 = m[10],
                TX = m[12], TY = m[13], TZ = m[14],
            };
        }

        /// <inheritdoc cref="FromRowMajorRowVector(ReadOnlySpan{float})"/>
        public static RigAffine FromRowMajorRowVector(ReadOnlySpan<double> m)
        {
            if (m.Length < 16)
                throw new ArgumentException("a matrix is 16 values", nameof(m));
            return new RigAffine
            {
                M00 = m[0], M01 = m[4], M02 = m[8],
                M10 = m[1], M11 = m[5], M12 = m[9],
                M20 = m[2], M21 = m[6], M22 = m[10],
                TX = m[12], TY = m[13], TZ = m[14],
            };
        }

        /// <summary>a * b: b applied first.</summary>
        public static RigAffine Multiply(in RigAffine a, in RigAffine b)
        {
            return new RigAffine
            {
                M00 = a.M00 * b.M00 + a.M01 * b.M10 + a.M02 * b.M20,
                M01 = a.M00 * b.M01 + a.M01 * b.M11 + a.M02 * b.M21,
                M02 = a.M00 * b.M02 + a.M01 * b.M12 + a.M02 * b.M22,
                M10 = a.M10 * b.M00 + a.M11 * b.M10 + a.M12 * b.M20,
                M11 = a.M10 * b.M01 + a.M11 * b.M11 + a.M12 * b.M21,
                M12 = a.M10 * b.M02 + a.M11 * b.M12 + a.M12 * b.M22,
                M20 = a.M20 * b.M00 + a.M21 * b.M10 + a.M22 * b.M20,
                M21 = a.M20 * b.M01 + a.M21 * b.M11 + a.M22 * b.M21,
                M22 = a.M20 * b.M02 + a.M21 * b.M12 + a.M22 * b.M22,
                TX = a.M00 * b.TX + a.M01 * b.TY + a.M02 * b.TZ + a.TX,
                TY = a.M10 * b.TX + a.M11 * b.TY + a.M12 * b.TZ + a.TY,
                TZ = a.M20 * b.TX + a.M21 * b.TY + a.M22 * b.TZ + a.TZ,
            };
        }

        public double Determinant =>
            M00 * (M11 * M22 - M12 * M21) - M01 * (M10 * M22 - M12 * M20) + M02 * (M10 * M21 - M11 * M20);

        /// <summary>The inverse; identity for a singular linear part.</summary>
        public RigAffine Inverse()
        {
            double det = Determinant;
            if (det == 0 || double.IsNaN(det) || double.IsInfinity(det))
                return Identity;
            double inv = 1.0 / det;
            var r = new RigAffine
            {
                M00 = (M11 * M22 - M12 * M21) * inv,
                M01 = (M02 * M21 - M01 * M22) * inv,
                M02 = (M01 * M12 - M02 * M11) * inv,
                M10 = (M12 * M20 - M10 * M22) * inv,
                M11 = (M00 * M22 - M02 * M20) * inv,
                M12 = (M02 * M10 - M00 * M12) * inv,
                M20 = (M10 * M21 - M11 * M20) * inv,
                M21 = (M01 * M20 - M00 * M21) * inv,
                M22 = (M00 * M11 - M01 * M10) * inv,
            };
            r.TX = -(r.M00 * TX + r.M01 * TY + r.M02 * TZ);
            r.TY = -(r.M10 * TX + r.M11 * TY + r.M12 * TZ);
            r.TZ = -(r.M20 * TX + r.M21 * TY + r.M22 * TZ);
            return r;
        }

        /// <summary>
        /// Splits into translation, rotation and per-axis scale such that this = T * R * S
        /// (S applied first), as a Transform composes its local TRS. A mirroring linear part
        /// (negative determinant) gets a negative X scale. Shear cannot be represented and is
        /// dropped: the rotation is the normalized columns' orientation.
        /// </summary>
        public RigTrs ToTrs()
        {
            double sx = Math.Sqrt(M00 * M00 + M10 * M10 + M20 * M20);
            double sy = Math.Sqrt(M01 * M01 + M11 * M11 + M21 * M21);
            double sz = Math.Sqrt(M02 * M02 + M12 * M12 + M22 * M22);
            if (Determinant < 0)
                sx = -sx;
            double ix = sx != 0 ? 1.0 / sx : 0, iy = sy != 0 ? 1.0 / sy : 0, iz = sz != 0 ? 1.0 / sz : 0;
            double r00 = M00 * ix, r01 = M01 * iy, r02 = M02 * iz;
            double r10 = M10 * ix, r11 = M11 * iy, r12 = M12 * iz;
            double r20 = M20 * ix, r21 = M21 * iy, r22 = M22 * iz;
            RotationToQuaternion(r00, r01, r02, r10, r11, r12, r20, r21, r22,
                                 out double qx, out double qy, out double qz, out double qw);
            return new RigTrs
            {
                PX = (float)TX, PY = (float)TY, PZ = (float)TZ,
                QX = (float)qx, QY = (float)qy, QZ = (float)qz, QW = (float)qw,
                SX = (float)sx, SY = (float)sy, SZ = (float)sz,
            };
        }

        /// <summary>
        /// The unit quaternion (x, y, z, w) of a rotation matrix in column-vector convention
        /// (v' = R v): the Hamilton quaternion q with v' = q v q*, the convention of Unity's
        /// Quaternion and System.Numerics. w is kept non-negative.
        /// </summary>
        public static void RotationToQuaternion(double r00, double r01, double r02,
                                                double r10, double r11, double r12,
                                                double r20, double r21, double r22,
                                                out double x, out double y, out double z, out double w)
        {
            double trace = r00 + r11 + r22;
            if (trace > 0)
            {
                double s = Math.Sqrt(trace + 1.0) * 2.0;
                w = 0.25 * s;
                x = (r21 - r12) / s;
                y = (r02 - r20) / s;
                z = (r10 - r01) / s;
            }
            else if (r00 > r11 && r00 > r22)
            {
                double s = Math.Sqrt(1.0 + r00 - r11 - r22) * 2.0;
                w = (r21 - r12) / s;
                x = 0.25 * s;
                y = (r01 + r10) / s;
                z = (r02 + r20) / s;
            }
            else if (r11 > r22)
            {
                double s = Math.Sqrt(1.0 + r11 - r00 - r22) * 2.0;
                w = (r02 - r20) / s;
                x = (r01 + r10) / s;
                y = 0.25 * s;
                z = (r12 + r21) / s;
            }
            else
            {
                double s = Math.Sqrt(1.0 + r22 - r00 - r11) * 2.0;
                w = (r10 - r01) / s;
                x = (r02 + r20) / s;
                y = (r12 + r21) / s;
                z = 0.25 * s;
            }
            double n = Math.Sqrt(x * x + y * y + z * z + w * w);
            if (n > 0)
            {
                x /= n;
                y /= n;
                z /= n;
                w /= n;
            }
            if (w < 0)
            {
                x = -x;
                y = -y;
                z = -z;
                w = -w;
            }
        }
    }

    /// <summary>
    /// The change of basis from a rig's space (right-handed, its up axis, its units) to an
    /// engine's left-handed, Y-up, metre space, as one signed permutation C with determinant
    /// -1 and a unit scale s (metres per rig unit):
    ///
    ///   point      p_e = s C p
    ///   direction  v_e = C v          (velocities the brain reports are already in m/s)
    ///   transform  L_e = C L C^T,  T_e = s C T   (column-vector convention)
    ///
    /// C is the rig's up axis turned onto +Y by a proper rotation (identity for Y-up; for
    /// Z-up (x, y, z) -> (x, z, -y)), followed by the mirror that negates one engine axis.
    /// Conjugating by C keeps rotations proper: det(C R C^T) = det(R). Because det(C) = -1,
    /// a rotation by angle a about rig axis k becomes a rotation by -a about engine axis
    /// C k (for Y-up with the Z mirror: -a about X, -a about Y, +a about Z); the tests check
    /// this numerically. The struct is immutable and allocation-free.
    /// </summary>
    public readonly struct RigSpaceConversion
    {
        readonly sbyte _c00, _c01, _c02, _c10, _c11, _c12, _c20, _c21, _c22;

        /// <summary>
        /// <paramref name="metersPerUnit"/> is the rig stage's metersPerUnit (USD's fallback
        /// when unauthored is 0.01, centimetres).
        /// </summary>
        public RigSpaceConversion(RigUpAxis upAxis, double metersPerUnit, RigMirrorAxis mirror = RigMirrorAxis.Z)
        {
            if (!(metersPerUnit > 0) || double.IsInfinity(metersPerUnit))
                throw new ArgumentOutOfRangeException(nameof(metersPerUnit), "metersPerUnit must be positive and finite");
            UpAxis = upAxis;
            Mirror = mirror;
            MetersPerUnit = metersPerUnit;
            // R: the rig's up axis onto +Y, a proper rotation.
            sbyte r00 = 1, r01 = 0, r02 = 0, r10 = 0, r11 = 1, r12 = 0, r20 = 0, r21 = 0, r22 = 1;
            if (upAxis == RigUpAxis.Z)
            {
                r11 = 0; r12 = 1;
                r21 = -1; r22 = 0;
            }
            // M: negate one engine axis.
            sbyte mx = (sbyte)(mirror == RigMirrorAxis.X ? -1 : 1);
            sbyte mz = (sbyte)(mirror == RigMirrorAxis.Z ? -1 : 1);
            _c00 = (sbyte)(mx * r00); _c01 = (sbyte)(mx * r01); _c02 = (sbyte)(mx * r02);
            _c10 = r10; _c11 = r11; _c12 = r12;
            _c20 = (sbyte)(mz * r20); _c21 = (sbyte)(mz * r21); _c22 = (sbyte)(mz * r22);
        }

        public RigUpAxis UpAxis { get; }
        public RigMirrorAxis Mirror { get; }
        public double MetersPerUnit { get; }

        /// <summary>Row <paramref name="row"/>, column <paramref name="column"/> of C.</summary>
        public int Basis(int row, int column)
        {
            switch (row * 3 + column)
            {
                case 0: return _c00;
                case 1: return _c01;
                case 2: return _c02;
                case 3: return _c10;
                case 4: return _c11;
                case 5: return _c12;
                case 6: return _c20;
                case 7: return _c21;
                case 8: return _c22;
                default: throw new ArgumentOutOfRangeException(nameof(row));
            }
        }

        /// <summary>A rig-space point in engine space: s C p.</summary>
        public void PointToEngine(double x, double y, double z, out double ex, out double ey, out double ez)
        {
            DirectionToEngine(x, y, z, out ex, out ey, out ez);
            ex *= MetersPerUnit;
            ey *= MetersPerUnit;
            ez *= MetersPerUnit;
        }

        /// <summary>A rig-space direction or velocity in engine axes, without unit scaling: C v.</summary>
        public void DirectionToEngine(double x, double y, double z, out double ex, out double ey, out double ez)
        {
            ex = _c00 * x + _c01 * y + _c02 * z;
            ey = _c10 * x + _c11 * y + _c12 * z;
            ez = _c20 * x + _c21 * y + _c22 * z;
        }

        /// <summary>An engine-space point in rig space and units: C^T p / s.</summary>
        public void PointToRig(double ex, double ey, double ez, out double x, out double y, out double z)
        {
            DirectionToRig(ex, ey, ez, out x, out y, out z);
            x /= MetersPerUnit;
            y /= MetersPerUnit;
            z /= MetersPerUnit;
        }

        /// <summary>An engine-axes direction in rig axes, without unit scaling: C^T v.</summary>
        public void DirectionToRig(double ex, double ey, double ez, out double x, out double y, out double z)
        {
            x = _c00 * ex + _c10 * ey + _c20 * ez;
            y = _c01 * ex + _c11 * ey + _c21 * ez;
            z = _c02 * ex + _c12 * ey + _c22 * ez;
        }

        /// <summary>A rig-space affine (column-vector convention) in engine space: C L C^T, s C T.</summary>
        public RigAffine ToEngine(in RigAffine a)
        {
            // C L
            double l00 = _c00 * a.M00 + _c01 * a.M10 + _c02 * a.M20;
            double l01 = _c00 * a.M01 + _c01 * a.M11 + _c02 * a.M21;
            double l02 = _c00 * a.M02 + _c01 * a.M12 + _c02 * a.M22;
            double l10 = _c10 * a.M00 + _c11 * a.M10 + _c12 * a.M20;
            double l11 = _c10 * a.M01 + _c11 * a.M11 + _c12 * a.M21;
            double l12 = _c10 * a.M02 + _c11 * a.M12 + _c12 * a.M22;
            double l20 = _c20 * a.M00 + _c21 * a.M10 + _c22 * a.M20;
            double l21 = _c20 * a.M01 + _c21 * a.M11 + _c22 * a.M21;
            double l22 = _c20 * a.M02 + _c21 * a.M12 + _c22 * a.M22;
            // (C L) C^T: element (i, j) = sum_k (C L)(i, k) C(j, k)
            var r = new RigAffine
            {
                M00 = l00 * _c00 + l01 * _c01 + l02 * _c02,
                M01 = l00 * _c10 + l01 * _c11 + l02 * _c12,
                M02 = l00 * _c20 + l01 * _c21 + l02 * _c22,
                M10 = l10 * _c00 + l11 * _c01 + l12 * _c02,
                M11 = l10 * _c10 + l11 * _c11 + l12 * _c12,
                M12 = l10 * _c20 + l11 * _c21 + l12 * _c22,
                M20 = l20 * _c00 + l21 * _c01 + l22 * _c02,
                M21 = l20 * _c10 + l21 * _c11 + l22 * _c12,
                M22 = l20 * _c20 + l21 * _c21 + l22 * _c22,
            };
            PointToEngine(a.TX, a.TY, a.TZ, out r.TX, out r.TY, out r.TZ);
            return r;
        }

        /// <summary>A rigExec joint matrix (row-major, row-vector) as an engine-space affine.</summary>
        public RigAffine MatrixToEngine(ReadOnlySpan<float> rowMajorRowVector) =>
            ToEngine(RigAffine.FromRowMajorRowVector(rowMajorRowVector));

        /// <summary>
        /// Engine-space local transforms of rigExec's asset-space joint matrices: for each
        /// joint, parent^-1 * joint in engine space, or the joint's own matrix when its
        /// parent is -1 (relative to the skeleton root). <paramref name="matrices"/> holds 16
        /// floats per joint; <paramref name="parents"/> and <paramref name="locals"/> one entry
        /// per joint; <paramref name="scratch"/> at least one entry per joint. Allocates nothing.
        /// </summary>
        public void JointLocals(ReadOnlySpan<float> matrices, ReadOnlySpan<int> parents,
                                Span<RigAffine> scratch, Span<RigTrs> locals)
        {
            int count = locals.Length;
            if (parents.Length < count || scratch.Length < count || matrices.Length < count * 16)
                throw new ArgumentException("the spans are shorter than the joint count");
            for (int j = 0; j < count; ++j)
                scratch[j] = MatrixToEngine(matrices.Slice(j * 16, 16));
            for (int j = 0; j < count; ++j)
            {
                int parent = parents[j];
                if (parent >= 0 && parent < count && parent != j)
                {
                    RigAffine inverse = scratch[parent].Inverse();
                    locals[j] = RigAffine.Multiply(inverse, scratch[j]).ToTrs();
                }
                else
                {
                    locals[j] = scratch[j].ToTrs();
                }
            }
        }
    }
}
