#nullable enable
using System;
using UnityEngine;

namespace UsdBrain.Unity
{
    /// <summary>
    /// An imported .brainexec: the file's bytes, plus its tables cached for inspectors. The
    /// importer (BrainExecImporter) fills it and has already checked the program against
    /// its paired .rigexec. At run time <see cref="GetProgram"/> loads the program once and
    /// every character using this asset shares it.
    /// </summary>
    public sealed class BrainProgramAsset : ScriptableObject
    {
        [SerializeField, HideInInspector] byte[] bytes = Array.Empty<byte>();
        [SerializeField] double tickRate;
        [SerializeField] long seedBits;
        [SerializeField] long rigHashBits;
        [SerializeField] string pairedRigPath = string.Empty;
        [SerializeField] string[] channels = Array.Empty<string>();
        [SerializeField] string[] sources = Array.Empty<string>();
        [SerializeField] string[] outputs = Array.Empty<string>();
        [SerializeField] string[] sensors = Array.Empty<string>();
        [SerializeField] string[] slots = Array.Empty<string>();
        [SerializeField] string[] machines = Array.Empty<string>();
        [SerializeField] string[] states = Array.Empty<string>();

        BrainProgram? _program;

        /// <summary>The .brainexec bytes as imported.</summary>
        public ReadOnlySpan<byte> Bytes => bytes;
        public double TickRate => tickRate;
        public ulong Seed => unchecked((ulong)seedBits);
        /// <summary>The rig table hash the program is pinned to; 0 for a brain bound to no rig.</summary>
        public ulong RigHash => unchecked((ulong)rigHashBits);
        /// <summary>The project path of the .rigexec the importer checked the program against; empty for none.</summary>
        public string PairedRigPath => pairedRigPath;
        public string[] Channels => channels;
        public string[] Sources => sources;
        public string[] Outputs => outputs;
        public string[] Sensors => sensors;
        public string[] Slots => slots;
        public string[] Machines => machines;
        public string[] States => states;

        /// <summary>
        /// The loaded program, shared by every user of this asset. Loaded on first use; throws
        /// <see cref="BrainException"/> if the native library refuses the bytes.
        /// </summary>
        public BrainProgram GetProgram()
        {
            if (_program == null)
                _program = BrainProgram.Load(bytes);
            return _program;
        }

        void OnDisable()
        {
            // Instances created from the program keep it alive natively.
            _program?.Dispose();
            _program = null;
        }

        internal void Fill(byte[] fileBytes, BrainProgram program, string? rigPath)
        {
            bytes = fileBytes;
            tickRate = program.TickRate;
            seedBits = unchecked((long)program.Seed);
            rigHashBits = unchecked((long)program.RigHash);
            pairedRigPath = rigPath ?? string.Empty;
            channels = new string[program.Channels.Length];
            for (int i = 0; i < channels.Length; ++i)
                channels[i] = (program.Channels[i].IsOut ? "out " : "in ") + program.Channels[i].Label + " : " + program.Channels[i].Type;
            sources = (string[])program.Sources.Clone();
            outputs = new string[program.Outputs.Length];
            for (int i = 0; i < outputs.Length; ++i)
                outputs[i] = program.Outputs[i].Label + " : " + program.Outputs[i].Kind;
            sensors = new string[program.Sensors.Length];
            for (int i = 0; i < sensors.Length; ++i)
                sensors[i] = program.Sensors[i].Label + " : " + program.Sensors[i].Kind + ", " + program.Sensors[i].Range + " m";
            slots = new string[program.Slots.Length];
            for (int i = 0; i < slots.Length; ++i)
                slots[i] = program.Slots[i].Label + " : " + program.Slots[i].Type;
            machines = (string[])program.Machines.Clone();
            states = (string[])program.States.Clone();
        }
    }
}
