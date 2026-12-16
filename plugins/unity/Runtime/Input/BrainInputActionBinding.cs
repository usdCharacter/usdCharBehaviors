#nullable enable
#if USDBRAIN_INPUT_SYSTEM
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.InputSystem;

namespace UsdBrain.Unity
{
    /// <summary>
    /// The channel adapter for the Input System (com.unity.inputsystem 1.1 or later; the
    /// component compiles only when the package is installed). Each entry maps an
    /// InputActionReference onto a brain In channel and source, by label, resolved once, on
    /// the first Update after the character started. Every Update reads the actions and holds their values on the character,
    /// which pushes them at each tick: Float reads a float (times scale), Float2 a Vector2,
    /// Float3 a Vector3, Bool and Int whether the action is pressed, and an Event channel
    /// triggers on the frame the action performed. The action's control type must give
    /// what the channel's type reads (Input System throws otherwise).
    /// </summary>
    [AddComponentMenu("usdBrain/Brain Input Action Binding")]
    [RequireComponent(typeof(BrainCharacter))]
    public sealed class BrainInputActionBinding : MonoBehaviour
    {
        [Serializable]
        public sealed class Entry
        {
            public InputActionReference? action;
            [Tooltip("The In channel's label.")]
            public string channel = string.Empty;
            [Tooltip("The source's label; empty for source 0.")]
            public string source = string.Empty;
            public float scale = 1f;
        }

        [SerializeField] List<Entry> entries = new List<Entry>();
        [Tooltip("Enable the actions in OnEnable and disable them in OnDisable.")]
        [SerializeField] bool manageActions = true;

        BrainCharacter? _character;
        InputAction?[] _actions = Array.Empty<InputAction?>();
        int[] _channels = Array.Empty<int>();
        int[] _sources = Array.Empty<int>();
        BrainValueType[] _types = Array.Empty<BrainValueType>();
        float[] _scales = Array.Empty<float>();
        BrainCharacterCore? _boundTo;

        void OnEnable()
        {
            _character = GetComponent<BrainCharacter>();
        }

        void Bind(BrainCharacter character, BrainCharacterCore core)
        {
            Unbind();
            _boundTo = core;
            int n = entries.Count;
            _actions = new InputAction?[n];
            _channels = new int[n];
            _sources = new int[n];
            _types = new BrainValueType[n];
            _scales = new float[n];
            for (int i = 0; i < n; ++i)
            {
                Entry e = entries[i];
                _actions[i] = e.action != null ? e.action.action : null;
                _channels[i] = character.ResolveChannel(e.channel);
                _sources[i] = e.source.Length == 0 ? 0 : character.ResolveSource(e.source);
                _scales[i] = e.scale;
                if (_channels[i] < 0 || _sources[i] < 0 || core.Program.Channels[_channels[i]].IsOut)
                {
                    Debug.LogWarning($"BrainInputActionBinding: no In channel '{e.channel}' or source '{e.source}'", this);
                    _actions[i] = null;
                    continue;
                }
                _types[i] = core.Program.Channels[_channels[i]].Type;
                if (manageActions)
                    _actions[i]?.Enable();
            }
        }

        void Unbind()
        {
            for (int i = 0; i < _actions.Length; ++i)
            {
                if (_actions[i] == null)
                    continue;
                if (manageActions)
                    _actions[i]!.Disable();
                _character?.ReleaseInput(_channels[i], _sources[i]);
            }
            _actions = Array.Empty<InputAction?>();
            _boundTo = null;
        }

        void OnDisable()
        {
            Unbind();
        }

        void Update()
        {
            if (_character == null)
                return;
            BrainCharacterCore? core = _character.Core;
            if (core == null)
                return;
            if (!ReferenceEquals(core, _boundTo))
                Bind(_character, core);
            for (int i = 0; i < _actions.Length; ++i)
            {
                InputAction? action = _actions[i];
                if (action == null)
                    continue;
                int channel = _channels[i], source = _sources[i];
                float scale = _scales[i];
                switch (_types[i])
                {
                    case BrainValueType.Float:
                        _character.PushInput(channel, action.ReadValue<float>() * scale, source);
                        break;
                    case BrainValueType.Float2:
                        _character.PushInput(channel, action.ReadValue<Vector2>() * scale, source);
                        break;
                    case BrainValueType.Float3:
                        _character.PushInput(channel, action.ReadValue<Vector3>() * scale, source);
                        break;
                    case BrainValueType.Bool:
                        _character.PushInput(channel, action.IsPressed(), source);
                        break;
                    case BrainValueType.Int:
                        _character.PushInput(channel, BrainValue.Int(action.IsPressed() ? 1 : 0), source);
                        break;
                    case BrainValueType.Event:
                        if (action.WasPerformedThisFrame())
                            _character.TriggerInput(channel, source);
                        break;
                }
            }
        }
    }
}
#endif
