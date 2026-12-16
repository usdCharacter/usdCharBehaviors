#nullable enable
using System;
using UnityEngine;

namespace UsdBrain.Unity
{
    /// <summary>
    /// An imported .rigexec: the file's bytes, its tables (host inputs and kinds, published
    /// op outputs, joints and their parents, the table hash), the rigExec versions it was
    /// opened with, and the space it was authored in. Each character opens its own
    /// <see cref="RigProgram"/> from the bytes, because a rig holds evaluated state.
    /// </summary>
    public sealed class RigProgramAsset : ScriptableObject
    {
        [SerializeField, HideInInspector] byte[] bytes = Array.Empty<byte>();
        [SerializeField] RigUpAxis upAxis = RigUpAxis.Y;
        [SerializeField] double metersPerUnit = 0.01;
        [SerializeField] long tableHashBits;
        [SerializeField] int rigexecFormat;
        [SerializeField] int registryAbi;
        [SerializeField] string[] hostInputs = Array.Empty<string>();
        [SerializeField] byte[] hostInputKinds = Array.Empty<byte>();
        [SerializeField] string[] opOutputs = Array.Empty<string>();
        [SerializeField] string[] jointPaths = Array.Empty<string>();
        [SerializeField] int[] jointParents = Array.Empty<int>();

        /// <summary>The .rigexec bytes as imported.</summary>
        public ReadOnlySpan<byte> Bytes => bytes;
        /// <summary>The up axis of the stage the rig was authored on (an import setting: a .rigexec does not record it).</summary>
        public RigUpAxis UpAxis => upAxis;
        /// <summary>The stage's metersPerUnit (an import setting; USD's fallback is 0.01).</summary>
        public double MetersPerUnit => metersPerUnit;
        /// <summary>brain_hash_rig_table of the rig's tables.</summary>
        public ulong TableHash => unchecked((ulong)tableHashBits);
        public uint RigexecFormat => (uint)rigexecFormat;
        public uint RegistryAbi => (uint)registryAbi;
        public string[] HostInputs => hostInputs;
        public byte[] HostInputKinds => hostInputKinds;
        public string[] OpOutputs => opOutputs;
        public string[] JointPaths => jointPaths;
        public int[] JointParents => jointParents;

        /// <summary>The conversion of this rig's space to Unity's, with <paramref name="mirror"/> as the handedness flip.</summary>
        public RigSpaceConversion Conversion(RigMirrorAxis mirror) => new RigSpaceConversion(upAxis, metersPerUnit, mirror);

        internal void Fill(byte[] fileBytes, RigProgram rig, RigUpAxis up, double unitsInMetres)
        {
            bytes = fileBytes;
            upAxis = up;
            metersPerUnit = unitsInMetres;
            tableHashBits = unchecked((long)rig.TableHash);
            rigexecFormat = (int)RigProgram.RigexecFormat;
            registryAbi = (int)RigProgram.RegistryAbi;
            hostInputs = (string[])rig.HostInputNames.Clone();
            hostInputKinds = new byte[rig.HostInputKinds.Length];
            for (int i = 0; i < hostInputKinds.Length; ++i)
                hostInputKinds[i] = (byte)rig.HostInputKinds[i];
            opOutputs = (string[])rig.OpOutputNames.Clone();
            jointPaths = (string[])rig.JointPaths.Clone();
            jointParents = (int[])rig.JointParents.Clone();
        }
    }
}
