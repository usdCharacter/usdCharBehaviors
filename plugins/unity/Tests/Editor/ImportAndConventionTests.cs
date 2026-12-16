#nullable enable
using System;
using System.IO;
using System.Text.RegularExpressions;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.TestTools;

namespace UsdBrain.Unity.Tests
{
    /// <summary>
    /// Edit mode tests: the importers, and the assumption the pose bridge rests on, that
    /// Unity's Quaternion and Matrix4x4 rotate as the engine-independent math does. Not
    /// run by the package's authors: no Unity editor was available where it was written.
    /// </summary>
    public sealed class ImportAndConventionTests
    {
        const string Folder = "Assets/UsdBrainImportTest";

        static string? FixtureDir()
        {
            string? dir = Environment.GetEnvironmentVariable("USDBRAIN_UNITY_FIXTURES");
            return string.IsNullOrEmpty(dir) || !File.Exists(Path.Combine(dir, "ball.brainexec")) ? null : dir;
        }

        [TearDown]
        public void RemoveFolder()
        {
            if (AssetDatabase.IsValidFolder(Folder))
                AssetDatabase.DeleteAsset(Folder);
        }

        /// <summary>A .brainexec beside its .rigexec imports with its tables; beside another rig it fails with the library's message.</summary>
        [Test]
        public void ImportersCheckThePairedRig()
        {
            string? dir = FixtureDir();
            if (dir == null)
                Assert.Ignore("Set USDBRAIN_UNITY_FIXTURES to the directory the standalone suite wrote its fixtures to");
            Directory.CreateDirectory(Folder);
            File.Copy(Path.Combine(dir!, "ball.rigexec"), Folder + "/ball.rigexec", true);
            File.Copy(Path.Combine(dir!, "ball.brainexec"), Folder + "/ball.brainexec", true);
            AssetDatabase.Refresh();
            var rig = AssetDatabase.LoadAssetAtPath<RigProgramAsset>(Folder + "/ball.rigexec");
            var brain = AssetDatabase.LoadAssetAtPath<BrainProgramAsset>(Folder + "/ball.brainexec");
            Assert.That(rig, Is.Not.Null);
            Assert.That(brain, Is.Not.Null);
            Assert.That(brain.RigHash, Is.EqualTo(rig.TableHash));
            Assert.That(rig.OpOutputs, Is.EqualTo(new[] { "roll", "movePosed" }));
            Assert.That(brain.PairedRigPath, Is.EqualTo(Folder + "/ball.rigexec"));

            // The same brain beside a rig whose tables differ: the repository's unpublished
            // fixture has no op outputs, so the pin does not match.
            string? other = Environment.GetEnvironmentVariable("USDBRAIN_UNITY_OTHER_RIG");
            if (string.IsNullOrEmpty(other))
                return;
            File.Copy(Path.Combine(dir!, "ball.brainexec"), Folder + "/other.brainexec", true);
            File.Copy(other!, Folder + "/other.rigexec", true);
            LogAssert.Expect(LogType.Error, new Regex("recompile"));
            AssetDatabase.Refresh();
            Assert.That(AssetDatabase.LoadAssetAtPath<BrainProgramAsset>(Folder + "/other.brainexec"), Is.Null);
        }

        /// <summary>
        /// For random rig transforms, the TRS the conversion produces, applied by Unity's own
        /// Matrix4x4.TRS, maps converted points where the rig maps them.
        /// </summary>
        [Test]
        public void UnityAppliesTheConvertedTrsAsTheMathAssumes()
        {
            var random = new System.Random(7);
            float R(float lo, float hi) => lo + (float)random.NextDouble() * (hi - lo);
            var conversion = new RigSpaceConversion(RigUpAxis.Z, 0.01, RigMirrorAxis.Z);
            for (int i = 0; i < 100; ++i)
            {
                // A rig matrix in rigExec's layout: rotation about a random axis, scale, translation.
                Quaternion q = Quaternion.AngleAxis(R(-180, 180), new Vector3(R(-1, 1), R(-1, 1), R(-1, 1)).normalized);
                Matrix4x4 column = Matrix4x4.TRS(new Vector3(R(-100, 100), R(-100, 100), R(-100, 100)), q,
                                                 new Vector3(R(0.5f, 2), R(0.5f, 2), R(0.5f, 2)));
                // Row-major, row-vector: the transpose of Unity's column-vector matrix.
                var rowMajor = new float[16];
                for (int r = 0; r < 4; ++r)
                    for (int c = 0; c < 4; ++c)
                        rowMajor[r * 4 + c] = column[c, r];
                RigTrs trs = conversion.MatrixToEngine(rowMajor).ToTrs();
                Matrix4x4 unity = Matrix4x4.TRS(BrainUnityMath.Position(trs), BrainUnityMath.Rotation(trs), BrainUnityMath.Scale(trs));
                var p = new Vector3(R(-5, 5), R(-5, 5), R(-5, 5));
                Vector3 rigResult = column.MultiplyPoint3x4(p);
                Vector3 expected = BrainUnityMath.PointToUnity(conversion, rigResult.x, rigResult.y, rigResult.z);
                BrainValue rp = BrainUnityMath.PointToRig(conversion, BrainUnityMath.PointToUnity(conversion, p.x, p.y, p.z));
                Assert.That(Vector3.Distance(new Vector3(rp.F0, rp.F1, rp.F2), p), Is.LessThan(1e-3f));
                Vector3 actual = unity.MultiplyPoint3x4(BrainUnityMath.PointToUnity(conversion, p.x, p.y, p.z));
                Assert.That(Vector3.Distance(expected, actual), Is.LessThan(1e-3f), $"sample {i}");
            }
        }

        [Test]
        public void LayerMapUnionsTheTagsMasks()
        {
            var map = ScriptableObject.CreateInstance<BrainSensorLayerMap>();
            var so = new SerializedObject(map);
            SerializedProperty entries = so.FindProperty("entries");
            entries.arraySize = 2;
            entries.GetArrayElementAtIndex(0).FindPropertyRelative("tag").stringValue = "Ground";
            entries.GetArrayElementAtIndex(0).FindPropertyRelative("layers").intValue = 1 << 3;
            entries.GetArrayElementAtIndex(1).FindPropertyRelative("tag").stringValue = "Walkable";
            entries.GetArrayElementAtIndex(1).FindPropertyRelative("layers").intValue = 1 << 5;
            so.ApplyModifiedPropertiesWithoutUndo();
            Assert.That(map.MaskFor(new[] { "Ground", "Walkable" }), Is.EqualTo((1 << 3) | (1 << 5)));
            Assert.That(map.MaskFor(new[] { "Unknown" }), Is.EqualTo(map.UnmappedMask.value));
            UnityEngine.Object.DestroyImmediate(map);
        }
    }
}
