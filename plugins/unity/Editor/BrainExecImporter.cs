#nullable enable
using System.IO;
using UnityEditor.AssetImporters;
using UnityEngine;

namespace UsdBrain.Unity.Editor
{
    /// <summary>
    /// Imports a .brainexec as a <see cref="BrainProgramAsset"/>. The program is loaded with
    /// the native library and checked at import time against its rig: the .rigexec named in
    /// <see cref="pairedRig"/>, or else the .rigexec of the same name beside it. The check is
    /// brain_program_check_rig with that rig's table hash and the embedded rigExec's format
    /// and registry ABI; a mismatch fails the import with the library's message (which says
    /// to recompile). A program compiled against no rig is checked against none. The
    /// import is redone when the paired .rigexec changes.
    /// </summary>
    [ScriptedImporter(1, "brainexec")]
    public sealed class BrainExecImporter : ScriptedImporter
    {
        [Tooltip("The .rigexec this brain runs against; empty picks the .rigexec of the same name beside it.")]
        public RigProgramAsset? pairedRig;

        public override void OnImportAsset(AssetImportContext ctx)
        {
            byte[] bytes = File.ReadAllBytes(ctx.assetPath);
            if (!BrainProgram.TryLoad(bytes, out BrainProgram? loaded, out string error))
            {
                ctx.LogImportError($"{ctx.assetPath}: {error}");
                return;
            }
            using BrainProgram program = loaded!;

            string rigPath = pairedRig != null ? UnityEditor.AssetDatabase.GetAssetPath(pairedRig) : string.Empty;
            if (rigPath.Length == 0)
            {
                string sibling = Path.ChangeExtension(ctx.assetPath, ".rigexec");
                if (File.Exists(sibling))
                    rigPath = sibling.Replace('\\', '/');
            }
            if (rigPath.Length > 0)
            {
                ctx.DependsOnSourceAsset(rigPath);
                if (!CheckAgainstRig(program, rigPath, out error))
                {
                    ctx.LogImportError($"{ctx.assetPath}: {error}");
                    return;
                }
            }
            else if (!program.CheckRig(0, 0, 0, out error))
            {
                ctx.LogImportError($"{ctx.assetPath}: the brain was compiled against a rig and no .rigexec is paired " +
                                   $"(set Paired Rig, or put the .rigexec beside it under the same name): {error}");
                return;
            }

            var asset = ScriptableObject.CreateInstance<BrainProgramAsset>();
            asset.name = Path.GetFileNameWithoutExtension(ctx.assetPath);
            asset.Fill(bytes, program, rigPath);
            ctx.AddObjectToAsset("brain", asset);
            ctx.SetMainObject(asset);
        }

        /// <summary>Opens the .rigexec at <paramref name="rigPath"/> and checks the program against it.</summary>
        internal static bool CheckAgainstRig(BrainProgram program, string rigPath, out string error)
        {
            byte[] rigBytes;
            try
            {
                rigBytes = File.ReadAllBytes(rigPath);
            }
            catch (IOException e)
            {
                error = $"cannot read {rigPath}: {e.Message}";
                return false;
            }
            try
            {
                using RigProgram rig = RigProgram.Open(rigBytes);
                if (!rig.CheckProgram(program, out error))
                {
                    error = $"against {rigPath}: {error}";
                    return false;
                }
                return true;
            }
            catch (BrainException e)
            {
                error = $"{rigPath} does not open: {e.Message}";
                return false;
            }
        }
    }
}
