#nullable enable
using System;
using System.Collections;
using System.IO;
using NUnit.Framework;
using Unity.Collections;
using UnityEngine;
using UnityEngine.TestTools;

namespace UsdBrain.Unity.Tests
{
    /// <summary>
    /// Play mode tests of the Unity components against the native library and the
    /// standalone suite's fixtures (ball.brainexec, ball.rigexec), found through the
    /// USDBRAIN_UNITY_FIXTURES environment variable; without it they are ignored. Not run
    /// by the package's authors: no Unity editor was available where it was written.
    /// </summary>
    public sealed class BrainCharacterTests
    {
        static byte[] Fixture(string name)
        {
            string? dir = Environment.GetEnvironmentVariable("USDBRAIN_UNITY_FIXTURES");
            if (string.IsNullOrEmpty(dir) || !File.Exists(Path.Combine(dir, name)))
                Assert.Ignore("Set USDBRAIN_UNITY_FIXTURES to the directory the standalone suite wrote its fixtures to");
            return File.ReadAllBytes(Path.Combine(dir!, name));
        }

        static (BrainProgramAsset, RigProgramAsset) Assets(double metersPerUnit)
        {
            byte[] brainBytes = Fixture("ball.brainexec");
            byte[] rigBytes = Fixture("ball.rigexec");
            var brain = ScriptableObject.CreateInstance<BrainProgramAsset>();
            using (BrainProgram program = BrainProgram.Load(brainBytes))
                brain.Fill(brainBytes, program, "ball.rigexec");
            var rig = ScriptableObject.CreateInstance<RigProgramAsset>();
            using (RigProgram opened = RigProgram.Open(rigBytes))
                rig.Fill(rigBytes, opened, RigUpAxis.Y, metersPerUnit);
            return (brain, rig);
        }

        /// <summary>A character whose skeleton has a bone per rig joint name; disabled until the test enables it.</summary>
        static BrainCharacter MakeCharacter(BrainProgramAsset brain, RigProgramAsset rig, bool withAnimator, bool withController)
        {
            var go = new GameObject("ball");
            go.SetActive(false);
            var root = new GameObject("Skeleton").transform;
            root.SetParent(go.transform, false);
            foreach (string path in rig.JointPaths)
            {
                var bone = new GameObject(path.Substring(path.LastIndexOf('/') + 1)).transform;
                bone.SetParent(root, false);
            }
            if (withController)
                go.AddComponent<CharacterController>();
            if (withAnimator)
                go.AddComponent<Animator>();
            var character = go.AddComponent<BrainCharacter>();
            SetField(character, "brain", brain);
            SetField(character, "rig", rig);
            SetField(character, "skeletonRoot", root);
            SetField(character, "interpolate", false);
            if (withAnimator)
                SetField(character, "animator", go.GetComponent<Animator>());
            if (withController)
                SetField(character, "characterController", go.GetComponent<CharacterController>());
            return character;
        }

        static void SetField(object target, string name, object? value)
        {
            var field = target.GetType().GetField(name, System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance);
            Assert.That(field, Is.Not.Null, name);
            field!.SetValue(target, value);
        }

        [Test]
        public void NativeLibraryLoadsInThePlayer()
        {
            Assert.That(BrainProgram.LibraryApiVersion, Is.GreaterThanOrEqualTo(2u));
            Assert.That(RigProgram.LibraryApiVersion, Is.EqualTo(1u));
            Assert.That(RigProgram.RigexecFormat, Is.GreaterThan(0u));
        }

        /// <summary>Move drives the rig, and the Root bone sits at the converted translation (no Animator: LateUpdate path).</summary>
        [UnityTest]
        public IEnumerator RootBoneFollowsMove()
        {
            (BrainProgramAsset brain, RigProgramAsset rig) = Assets(0.5);
            BrainCharacter character = MakeCharacter(brain, rig, withAnimator: false, withController: false);
            character.gameObject.SetActive(true);
            int move = character.ResolveChannel("Move");
            Assert.That(move, Is.GreaterThanOrEqualTo(0));
            Assert.That(character.PushInput(move, new Vector2(2f, 0.5f)), Is.True);
            for (int i = 0; i < 10; ++i)
                yield return new WaitForFixedUpdate();
            yield return null;
            Transform bone = character.transform.Find("Skeleton/Root");
            Assert.That(bone, Is.Not.Null);
            Assert.That(Vector3.Distance(bone.localPosition, new Vector3(1f, 0.25f, 0f)), Is.LessThan(1e-4f),
                        "rig (2, 0.5, 0) at 0.5 m per unit, Z negated");
            UnityEngine.Object.Destroy(character.gameObject);
        }

        /// <summary>The same through the pose job in a PlayableGraph on an Animator.</summary>
        [UnityTest]
        public IEnumerator PoseJobDrivesTheBones()
        {
            (BrainProgramAsset brain, RigProgramAsset rig) = Assets(0.5);
            BrainCharacter character = MakeCharacter(brain, rig, withAnimator: true, withController: false);
            character.gameObject.SetActive(true);
            character.PushInput(character.ResolveChannel("Move"), new Vector2(2f, 0.5f));
            for (int i = 0; i < 10; ++i)
                yield return new WaitForFixedUpdate();
            yield return null;
            yield return null;
            Transform bone = character.transform.Find("Skeleton/Root");
            Assert.That(Vector3.Distance(bone.localPosition, new Vector3(1f, 0.25f, 0f)), Is.LessThan(1e-4f));
            UnityEngine.Object.Destroy(character.gameObject);
        }

        /// <summary>Capsule locomotion moves the CharacterController; StartedRolling opens and closes through the event bridge.</summary>
        [UnityTest]
        public IEnumerator CapsuleMotionAndEvents()
        {
            (BrainProgramAsset brain, RigProgramAsset rig) = Assets(1.0);
            BrainCharacter character = MakeCharacter(brain, rig, withAnimator: false, withController: true);
            int opens = 0, closes = 0;
            character.EventRaised += e =>
            {
                if (e.Label != "StartedRolling")
                    return;
                if (e.Phase == BrainEventPhase.Open)
                    ++opens;
                if (e.Phase == BrainEventPhase.Close)
                    ++closes;
                Assert.That(e.Payload.Length, Is.EqualTo(2));
            };
            character.gameObject.SetActive(true);
            Vector3 start = character.transform.position;
            character.PushInput(character.ResolveChannel("Move"), new Vector2(1f, 0f));
            for (int i = 0; i < 30; ++i)
                yield return new WaitForFixedUpdate();
            Assert.That(opens, Is.EqualTo(1));
            Assert.That(closes, Is.EqualTo(1));
            Vector3 moved = character.transform.position - start;
            Assert.That(moved.x, Is.GreaterThan(0.01f), "Move x drives the capsule along +X (an X component is not mirrored)");
            UnityEngine.Object.Destroy(character.gameObject);
        }

        /// <summary>The raycast sensor sees a box in front of the character; the answer lands in ground:dist.</summary>
        [UnityTest]
        public IEnumerator RaycastSensorAnswers()
        {
            (BrainProgramAsset brain, RigProgramAsset rig) = Assets(1.0);
            BrainCharacter character = MakeCharacter(brain, rig, withAnimator: false, withController: false);
            character.gameObject.AddComponent<BrainWorldQueryBridge>();
            var wall = GameObject.CreatePrimitive(PrimitiveType.Cube);
            wall.transform.position = new Vector3(0f, 0f, 5.5f);
            character.gameObject.SetActive(true);
            for (int i = 0; i < 6; ++i)
                yield return new WaitForFixedUpdate();
            BrainCharacterCore core = character.Core!;
            Assert.That(core.Brain.GetSlot(core.Program.FindSlot("ground:dist"), out BrainValue distance), Is.True);
            Assert.That(distance.F0, Is.EqualTo(5f).Within(1e-3f), "the cube's near face is 5 m ahead");
            UnityEngine.Object.Destroy(wall);
            UnityEngine.Object.Destroy(character.gameObject);
        }

        /// <summary>Snapshot into a NativeArray, more ticks, restore: the tick count and state come back.</summary>
        [UnityTest]
        public IEnumerator SnapshotAndRestore()
        {
            (BrainProgramAsset brain, RigProgramAsset rig) = Assets(1.0);
            BrainCharacter character = MakeCharacter(brain, rig, withAnimator: false, withController: false);
            character.gameObject.SetActive(true);
            yield return new WaitForFixedUpdate();
            var buffer = default(NativeArray<byte>);
            try
            {
                int length = character.SaveSnapshot(ref buffer);
                Assert.That(length, Is.GreaterThan(0));
                ulong saved = character.Core!.Brain.TickCount;
                character.PushInput(character.ResolveChannel("Move"), new Vector2(3f, 0f));
                for (int i = 0; i < 5; ++i)
                    yield return new WaitForFixedUpdate();
                Assert.That(character.Core.Brain.TickCount, Is.GreaterThan(saved));
                Assert.That(character.RestoreSnapshot(buffer, length), Is.True);
                Assert.That(character.Core.Brain.TickCount, Is.EqualTo(saved));
            }
            finally
            {
                if (buffer.IsCreated)
                    buffer.Dispose();
                UnityEngine.Object.Destroy(character.gameObject);
            }
        }
    }
}
