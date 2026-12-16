using System;
using System.Numerics;

namespace UsdBrain.Tests
{
    /// <summary>
    /// The rig-to-engine conversion, checked against System.Numerics as an independent
    /// reference: its Matrix4x4 is row-major with row vectors (Vector3.Transform(p, M) = p M),
    /// rigExec's convention, and its Quaternion rotates as q v q*, Unity's convention.
    /// </summary>
    public static class PoseMathTests
    {
        static readonly RigSpaceConversion[] s_conversions =
        {
            new RigSpaceConversion(RigUpAxis.Y, 1.0, RigMirrorAxis.Z),
            new RigSpaceConversion(RigUpAxis.Y, 0.01, RigMirrorAxis.X),
            new RigSpaceConversion(RigUpAxis.Z, 0.01, RigMirrorAxis.Z),
            new RigSpaceConversion(RigUpAxis.Z, 2.5, RigMirrorAxis.X),
        };

        static float[] RowMajor(Matrix4x4 m) => new[]
        {
            m.M11, m.M12, m.M13, m.M14, m.M21, m.M22, m.M23, m.M24,
            m.M31, m.M32, m.M33, m.M34, m.M41, m.M42, m.M43, m.M44,
        };

        static Vector3 EnginePoint(in RigSpaceConversion c, Vector3 p)
        {
            c.PointToEngine(p.X, p.Y, p.Z, out double x, out double y, out double z);
            return new Vector3((float)x, (float)y, (float)z);
        }

        static Vector3 EngineAxis(in RigSpaceConversion c, Vector3 v)
        {
            c.DirectionToEngine(v.X, v.Y, v.Z, out double x, out double y, out double z);
            return new Vector3((float)x, (float)y, (float)z);
        }

        /// <summary>T + R (S * p): how a Transform applies its local TRS.</summary>
        static Vector3 Apply(in RigTrs t, Vector3 p)
        {
            var q = new Quaternion(t.QX, t.QY, t.QZ, t.QW);
            return new Vector3(t.PX, t.PY, t.PZ) + Vector3.Transform(new Vector3(t.SX * p.X, t.SY * p.Y, t.SZ * p.Z), q);
        }

        static void Near(Vector3 expected, Vector3 actual, float tolerance, string what)
        {
            if (!(Vector3.Distance(expected, actual) <= tolerance))
                throw new AssertionException($"{what}: expected {expected}, got {actual}");
        }

        static void SameRotation(Quaternion expected, in RigTrs actual, string what)
        {
            var q = new Quaternion(actual.QX, actual.QY, actual.QZ, actual.QW);
            float dot = Math.Abs(Quaternion.Dot(Quaternion.Normalize(expected), q));
            if (!(dot >= 1 - 1e-6f))
                throw new AssertionException($"{what}: expected {expected}, got {q}");
        }

        /// <summary>The basis is a signed permutation with determinant -1: the handedness flip.</summary>
        [Test]
        public static void TheBasisFlipsHandedness()
        {
            foreach (RigSpaceConversion c in s_conversions)
            {
                int det = c.Basis(0, 0) * (c.Basis(1, 1) * c.Basis(2, 2) - c.Basis(1, 2) * c.Basis(2, 1))
                        - c.Basis(0, 1) * (c.Basis(1, 0) * c.Basis(2, 2) - c.Basis(1, 2) * c.Basis(2, 0))
                        + c.Basis(0, 2) * (c.Basis(1, 0) * c.Basis(2, 1) - c.Basis(1, 1) * c.Basis(2, 0));
                Check.Equal(-1, det, $"det C ({c.UpAxis} up, mirror {c.Mirror})");
                // The rig's up axis is the engine's +Y.
                Vector3 up = EngineAxis(c, c.UpAxis == RigUpAxis.Y ? Vector3.UnitY : Vector3.UnitZ);
                Near(Vector3.UnitY, up, 0, "up is +Y");
                // A right-handed cross product becomes a left-handed one: C(a x b) = -(Ca x Cb).
                var a = new Vector3(0.3f, -1.2f, 2.0f);
                var b = new Vector3(-0.7f, 0.4f, 0.9f);
                Near(-Vector3.Cross(EngineAxis(c, a), EngineAxis(c, b)), EngineAxis(c, Vector3.Cross(a, b)), 1e-5f, "cross product");
            }
        }

        /// <summary>Points and units: rigExec's translation in centimetres lands in metres on the right axes.</summary>
        [Test]
        public static void PointsAndUnits()
        {
            var yUp = new RigSpaceConversion(RigUpAxis.Y, 0.01);
            Near(new Vector3(1, 2, -3), EnginePoint(yUp, new Vector3(100, 200, 300)), 1e-6f, "Y-up, mirror Z");
            var zUp = new RigSpaceConversion(RigUpAxis.Z, 0.01);
            Near(new Vector3(1, 3, 2), EnginePoint(zUp, new Vector3(100, 200, 300)), 1e-6f, "Z-up, mirror Z: (x, z, y)");
            var yUpX = new RigSpaceConversion(RigUpAxis.Y, 1, RigMirrorAxis.X);
            Near(new Vector3(-1, 2, 3), EnginePoint(yUpX, new Vector3(1, 2, 3)), 0, "Y-up, mirror X");
            yUp.PointToRig(1, 2, -3, out double x, out double y, out double z);
            Check.True(Math.Abs(x - 100) < 1e-9 && Math.Abs(y - 200) < 1e-9 && Math.Abs(z - 300) < 1e-9, "PointToRig inverts PointToEngine");
            yUp.DirectionToRig(1, 2, -3, out x, out y, out z);
            Check.True(x == 1 && y == 2 && z == 3, "DirectionToRig has no unit scale");
            Check.Throws<ArgumentOutOfRangeException>(() => new RigSpaceConversion(RigUpAxis.Y, 0), "metersPerUnit 0");
        }

        /// <summary>
        /// A rotation by a about rig axis k is a rotation by -a about engine axis C k, for each
        /// axis and each conversion; spelled out for Y-up with the Z mirror.
        /// </summary>
        [Test]
        public static void RotationsAboutEachAxis()
        {
            const float angle = 0.7f;
            Vector3[] axes = { Vector3.UnitX, Vector3.UnitY, Vector3.UnitZ };
            foreach (RigSpaceConversion c in s_conversions)
            {
                foreach (Vector3 axis in axes)
                {
                    // System.Numerics: Vector3.Transform((0,1,0), CreateRotationX(a)) = (0, cos a, sin a), right-handed.
                    Matrix4x4 m = Matrix4x4.CreateFromAxisAngle(axis, angle);
                    RigTrs trs = c.MatrixToEngine(RowMajor(m)).ToTrs();
                    Quaternion expected = Quaternion.CreateFromAxisAngle(EngineAxis(c, axis), -angle);
                    SameRotation(expected, trs, $"{axis} ({c.UpAxis} up, mirror {c.Mirror})");
                    Check.Near(1, trs.SX, 1e-6, "unit scale");
                }
            }
            var yUp = new RigSpaceConversion(RigUpAxis.Y, 1);
            SameRotation(Quaternion.CreateFromAxisAngle(Vector3.UnitX, -angle),
                         yUp.MatrixToEngine(RowMajor(Matrix4x4.CreateRotationX(angle))).ToTrs(), "Y-up: X by -a");
            SameRotation(Quaternion.CreateFromAxisAngle(Vector3.UnitY, -angle),
                         yUp.MatrixToEngine(RowMajor(Matrix4x4.CreateRotationY(angle))).ToTrs(), "Y-up: Y by -a");
            SameRotation(Quaternion.CreateFromAxisAngle(Vector3.UnitZ, angle),
                         yUp.MatrixToEngine(RowMajor(Matrix4x4.CreateRotationZ(angle))).ToTrs(), "Y-up: Z by +a");
            // The physical check behind it: rig (0,1,0) turned 90 degrees about +X is rig (0,0,1),
            // which is engine (0,0,-1); the engine rotation takes engine (0,1,0) there.
            RigTrs quarter = yUp.MatrixToEngine(RowMajor(Matrix4x4.CreateRotationX(MathF.PI / 2))).ToTrs();
            Near(new Vector3(0, 0, -1), Apply(quarter, Vector3.UnitY), 1e-6f, "a quarter turn about X");
        }

        /// <summary>
        /// For random rig transforms (rotation, non-uniform scale, translation) and points:
        /// converting the transformed point equals applying the converted TRS to the
        /// converted point.
        /// </summary>
        [Test]
        public static void ConversionCommutesWithTransforms()
        {
            var random = new Random(1234);
            float R(float lo, float hi) => lo + (float)random.NextDouble() * (hi - lo);
            foreach (RigSpaceConversion c in s_conversions)
            {
                for (int i = 0; i < 200; ++i)
                {
                    var q = Quaternion.Normalize(new Quaternion(R(-1, 1), R(-1, 1), R(-1, 1), R(-1, 1)));
                    var scale = new Vector3(R(0.5f, 2), R(0.5f, 2), R(0.5f, 2));
                    var t = new Vector3(R(-50, 50), R(-50, 50), R(-50, 50));
                    Matrix4x4 m = Matrix4x4.CreateScale(scale) * Matrix4x4.CreateFromQuaternion(q) * Matrix4x4.CreateTranslation(t);
                    RigTrs trs = c.MatrixToEngine(RowMajor(m)).ToTrs();
                    var p = new Vector3(R(-5, 5), R(-5, 5), R(-5, 5));
                    Vector3 expected = EnginePoint(c, Vector3.Transform(p, m));
                    Vector3 actual = Apply(trs, EnginePoint(c, p));
                    float tolerance = 2e-4f * (float)Math.Max(1, c.MetersPerUnit * 60);
                    Near(expected, actual, tolerance, $"sample {i} ({c.UpAxis} up, mirror {c.Mirror})");
                    Check.True(trs.SX > 0 && trs.SY > 0 && trs.SZ > 0, "a proper transform keeps positive scale");
                }
                // A mirroring rig matrix comes out with a negative X scale and still commutes.
                Matrix4x4 mirrored = Matrix4x4.CreateScale(-1, 1, 1) * Matrix4x4.CreateRotationY(0.4f);
                RigTrs mt = c.MatrixToEngine(RowMajor(mirrored)).ToTrs();
                Check.True(mt.SX < 0, "negative X scale for a mirror");
                var point = new Vector3(0.5f, -1, 2);
                Near(EnginePoint(c, Vector3.Transform(point, mirrored)), Apply(mt, EnginePoint(c, point)), 1e-4f, "mirror commutes");
            }
        }

        /// <summary>
        /// Locals from a non-trivial parent chain: rig asset-space matrices of a three-joint
        /// chain (each joint rotated, translated and the root scaled), turned into engine
        /// locals, recomposed as an engine hierarchy composes Transforms, give the converted
        /// asset-space positions of points on every joint.
        /// </summary>
        [Test]
        public static void ParentChainLocals()
        {
            foreach (RigSpaceConversion c in s_conversions)
            {
                Matrix4x4 l0 = Matrix4x4.CreateScale(1.5f) * Matrix4x4.CreateRotationZ(0.3f) * Matrix4x4.CreateTranslation(10, 20, 5);
                Matrix4x4 l1 = Matrix4x4.CreateRotationX(-0.8f) * Matrix4x4.CreateRotationY(0.25f) * Matrix4x4.CreateTranslation(0, 40, 0);
                Matrix4x4 l2 = Matrix4x4.CreateRotationY(1.1f) * Matrix4x4.CreateTranslation(3, 25, -7);
                // Row vectors: a child's asset-space matrix is its local times its parent's.
                Matrix4x4 w0 = l0, w1 = l1 * w0, w2 = l2 * w1;
                var matrices = new float[48];
                RowMajor(w0).CopyTo(matrices, 0);
                RowMajor(w1).CopyTo(matrices, 16);
                RowMajor(w2).CopyTo(matrices, 32);
                int[] parents = { -1, 0, 1 };
                var scratch = new RigAffine[3];
                var locals = new RigTrs[3];
                c.JointLocals(matrices, parents, scratch, locals);

                Matrix4x4[] worlds = { w0, w1, w2 };
                var point = new Vector3(1, -2, 0.5f);
                for (int j = 0; j < 3; ++j)
                {
                    // Engine hierarchy: world(j) p = world(parent) (local(j) p).
                    Vector3 p = point;
                    for (int k = j; k >= 0; k = parents[k])
                        p = Apply(locals[k], p);
                    // The same point in rig space, through the rig's asset-space matrix, converted.
                    c.PointToRig(point.X, point.Y, point.Z, out double rx, out double ry, out double rz);
                    Vector3 expected = EnginePoint(c, Vector3.Transform(new Vector3((float)rx, (float)ry, (float)rz), worlds[j]));
                    float tolerance = 1e-4f * (float)Math.Max(1, c.MetersPerUnit * 100);
                    Near(expected, p, tolerance, $"joint {j} ({c.UpAxis} up, mirror {c.Mirror})");
                }
                Check.Near(1.5, locals[0].SX, 1e-5, "the root keeps its scale");
                Check.Near(1, locals[1].SX, 1e-5, "a child of a scaled parent has unit local scale");
            }
        }

        /// <summary>The real rig through the core: the ball's root joint follows Move, converted.</summary>
        [Test]
        public static void RealRigPoseIsConverted()
        {
            byte[] brainBytes = Env.Fixture("ball.brainexec");
            using var program = BrainProgram.Load(brainBytes);
            using var core = new BrainCharacterCore(program, brainBytes, Env.Fixture("ball.rigexec"),
                                                    new RigSpaceConversion(RigUpAxis.Y, 0.5));
            int root = Array.FindIndex(core.Rig!.JointPaths, p => p == "/BallAsset/Rig/Joints/Root");
            Check.True(root >= 0, "the ball has a Root joint");
            core.SetHeldInput(program.FindChannel("Move"), program.FindSource("Player"), BrainValue.Float2(2, 0.5f));
            core.Step();
            core.Step();
            ReadOnlySpan<float> m = core.JointMatrices.Slice(root * 16, 16);
            Check.True(m[12] == 2 && m[13] == 0.5f, "rigExec put the root at (2, 0.5)");
            RigTrs t = core.CurrentPose[root];
            if (core.JointParents[root] < 0)
            {
                Check.Near(1, t.PX, 1e-6, "engine x = 0.5 * 2");
                Check.Near(0.25, t.PY, 1e-6, "engine y = 0.5 * 0.5");
                Check.Near(0, t.PZ, 1e-6, "engine z = -0.5 * 0");
            }
            Check.True(core.PreviousPose.Length == core.CurrentPose.Length, "two poses kept for interpolation");
        }
    }
}
