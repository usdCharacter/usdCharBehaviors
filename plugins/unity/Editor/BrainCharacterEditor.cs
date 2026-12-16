#nullable enable
using UnityEditor;
using UnityEngine;

namespace UsdBrain.Unity.Editor
{
    /// <summary>
    /// The BrainCharacter inspector: the serialized fields, and in Play mode the running
    /// brain: tick count, dropped ticks, each state machine's active state, and every
    /// blackboard slot's value as of the last tick.
    /// </summary>
    [CustomEditor(typeof(BrainCharacter))]
    public sealed class BrainCharacterEditor : UnityEditor.Editor
    {
        bool _showSlots = true;

        public override bool RequiresConstantRepaint() => Application.isPlaying;

        public override void OnInspectorGUI()
        {
            DrawDefaultInspector();
            var character = (BrainCharacter)target;
            BrainCharacterCore? core = character.Core;
            if (!Application.isPlaying || core == null)
                return;

            EditorGUILayout.Space();
            EditorGUILayout.LabelField("Running brain", EditorStyles.boldLabel);
            BrainInstance brain = core.Brain;
            BrainProgram program = core.Program;
            EditorGUILayout.LabelField("Tick", brain.TickCount.ToString());
            EditorGUILayout.LabelField("Dropped ticks", core.Clock.DroppedSteps.ToString());
            if (brain.IsFailed)
                EditorGUILayout.HelpBox("Failed: " + brain.LastError, MessageType.Error);
            if (core.Rig != null && core.Rig.FailureCount > 0)
                EditorGUILayout.HelpBox($"{core.Rig.FailureCount} rig writes refused: {core.Rig.LastError}", MessageType.Warning);

            for (uint m = 0; m < program.Machines.Length; ++m)
            {
                uint state = brain.GetActiveState(m);
                string label = state < program.States.Length ? program.States[state] : "(not running)";
                EditorGUILayout.LabelField(program.Machines[m], label);
            }

            _showSlots = EditorGUILayout.Foldout(_showSlots, "Slots", true);
            if (_showSlots)
            {
                EditorGUI.indentLevel++;
                for (uint s = 0; s < program.Slots.Length; ++s)
                {
                    string value = brain.GetSlot(s, out BrainValue v) ? v.ToString() : "?";
                    EditorGUILayout.LabelField(program.Slots[s].Label, value);
                }
                EditorGUI.indentLevel--;
            }
        }
    }
}
