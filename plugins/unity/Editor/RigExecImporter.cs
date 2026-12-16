#nullable enable
using System.IO;
using UnityEditor.AssetImporters;
using UnityEngine;

namespace UsdBrain.Unity.Editor
{
    /// <summary>
    /// Imports a .rigexec as a <see cref="RigProgramAsset"/>: the file is opened with the
    /// embedded rigExec runtime (which evaluates it once), and its tables are cached for
    /// inspectors and for the brain importer. A file the reader refuses fails the import
    /// with the reader's message. The up axis and metersPerUnit of the stage the rig was
    /// authored on are import settings, because a .rigexec does not record them.
    /// </summary>
    [ScriptedImporter(1, "rigexec")]
    public sealed class RigExecImporter : ScriptedImporter
    {
        [Tooltip("The up axis of the USD stage the rig was authored on.")]
        public RigUpAxis upAxis = RigUpAxis.Y;
        [Tooltip("The stage's metersPerUnit; USD's fallback when unauthored is 0.01.")]
        public double metersPerUnit = 0.01;

        public override void OnImportAsset(AssetImportContext ctx)
        {
            if (!(metersPerUnit > 0))
            {
                ctx.LogImportError($"{ctx.assetPath}: metersPerUnit must be positive");
                return;
            }
            byte[] bytes = File.ReadAllBytes(ctx.assetPath);
            RigProgram rig;
            try
            {
                rig = RigProgram.Open(bytes);
            }
            catch (BrainException e)
            {
                ctx.LogImportError($"{ctx.assetPath}: {e.Message}");
                return;
            }
            using (rig)
            {
                var asset = ScriptableObject.CreateInstance<RigProgramAsset>();
                asset.name = Path.GetFileNameWithoutExtension(ctx.assetPath);
                asset.Fill(bytes, rig, upAxis, metersPerUnit);
                ctx.AddObjectToAsset("rig", asset);
                ctx.SetMainObject(asset);
            }
        }
    }
}
