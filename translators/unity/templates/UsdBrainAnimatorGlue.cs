// usdBrain translation glue, written by brainxlate (the Unity translator).
//
// The Animator Controller holds the brain's states and transitions; this
// behaviour does what an Animator cannot: it samples the channels (from
// the Input System actions, or from PushChannel), writes the Animator
// parameters, counts the ticks each state has been active for the
// minimum-duration conditions (usdbrain_ticks_*), computes conditions
// that compare two parameters (usdbrain_cond_*), sets the layer weights by
// the brain's fade and cross-fade rules, raises OnBrainEvent, and moves a
// CharacterController for capsule locomotion. Its data is the brain's
// .glue.json.
//
// Run it at the brain's fixed step: Time.fixedDeltaTime = 1 / tickRate and
// the Animator in Animate Physics mode. FixedUpdate writes the parameters
// before the Animator's update of the same step; after that update
// (WaitForFixedUpdate) the glue reads which state the Animator is in and
// writes the outputs, as the brain's tick does after its state machines.
//
// Regenerated on every export. Not compiled by brainxlate's tests: they
// check a model of what this behaviour and the Animator do.

using System;
using System.Collections;
using System.Collections.Generic;
using UnityEngine;
#if ENABLE_INPUT_SYSTEM
using UnityEngine.InputSystem;
#endif

public sealed class UsdBrainAnimatorGlue : MonoBehaviour
{
    [Serializable] public sealed class Holders { public bool always; public string[] hold; public string[] onExit; }
    [Serializable] public sealed class State { public string name; public string label; public string[] chain; }
    [Serializable] public sealed class Transition { public string name; public string label; public int blendTicks; public int curve; public bool interruptible; }
    [Serializable] public sealed class Gate { public string parameter; public string state; }
    [Serializable] public sealed class Cond { public string parameter; public string a; public string op; public string b; }
    [Serializable] public sealed class Parameter { public string name; public string label; public string type; public string[] animatorParameters; public string feed; }
    [Serializable] public sealed class ActionData { public string name; public string label; public string parameter; public string type; public float[] @default; public bool hasRange; public float rangeMin; public float rangeMax; }
    [Serializable] public sealed class Layer { public string name; public string label; public int layerIndex; public string source; public float value; public float rangeMin; public float rangeMax; public int fadeTicks; public Holders holders; }
    [Serializable] public sealed class Literal { public string param; public string op; public float value; public string other; }
    [Serializable] public sealed class Term { public Literal[] literals; }
    [Serializable] public sealed class EventData { public string name; public string label; public Term[] terms; public string edge; public int windowTicks; public Holders holders; }
    [Serializable] public sealed class Locomotion { public string name; public string label; public string mode; public string move; public float maxSpeed; public float maxAccel; public Holders holders; }
    [Serializable] public sealed class AxisMap { public int[] axis; public int[] sign; public float metreScale; }
    [Serializable] public sealed class Context { public string map; public bool active; public string activeWhen; }
    [Serializable] public sealed class Data
    {
        public string brain; public float tickRate; public int initial;
        public State[] states; public Transition[] transitions; public Gate[] stateTicks;
        public Cond[] conditions; public Parameter[] parameters; public ActionData[] actions;
        public Layer[] layers; public EventData[] events; public Locomotion[] locomotion;
        public AxisMap axisMap; public Context[] contexts;
    }

    public TextAsset brainData;
    public Animator animator;
    public CharacterController characterController;
#if ENABLE_INPUT_SYSTEM
    public InputActionAsset inputActions;
#endif
    /// An event fired, opened or closed: (event name, "fire" | "open" | "close").
    public event Action<string, string> OnBrainEvent;

    Data _d;
    int _tick, _state = -1, _xfFrom = -1, _xfElapsed, _xfTicks, _xfCurve;
    bool _xfActive, _xfInterruptible;
    readonly Dictionary<string, object> _values = new Dictionary<string, object>();
    readonly Dictionary<string, object> _pending = new Dictionary<string, object>();
    readonly Dictionary<string, int> _entered = new Dictionary<string, int>();
    readonly HashSet<string> _exitPulse = new HashSet<string>();
    readonly Dictionary<int, int> _stateOfHash = new Dictionary<int, int>();
    readonly Dictionary<int, Transition> _transitionOfHash = new Dictionary<int, Transition>();
    float[] _level; int[] _step; bool[] _writing; bool[] _prev; bool[] _open; int[] _last; Vector3[] _velocity;

    void Awake()
    {
        _d = JsonUtility.FromJson<Data>(brainData.text);
        for (int i = 0; i < _d.states.Length; ++i)
            _stateOfHash[Animator.StringToHash(_d.states[i].name)] = i;
        foreach (var t in _d.transitions)
            _transitionOfHash[Animator.StringToHash(t.name)] = t;
        _level = new float[_d.layers.Length]; _step = new int[_d.layers.Length]; _writing = new bool[_d.layers.Length];
        _prev = new bool[_d.events.Length]; _open = new bool[_d.events.Length]; _last = new int[_d.events.Length];
        _velocity = new Vector3[_d.locomotion.Length];
        _state = _d.initial;
        if (_state >= 0)
            foreach (var label in _d.states[_state].chain) _entered[label] = 1;
    }

    /// Queues a channel value for the next tick; a channel nobody pushed takes its default.
    public void PushChannel(string channel, object value) { _pending[channel] = value; }

    /// Writes a parameter fed by a runtime-only prim (a tap, a sensor, logic) or an external condition.
    public void SetParameter(string name, object value) { _values[name] = value; Write(name, value); }

    void FixedUpdate()
    {
        ++_tick;
        SampleInput();
        foreach (var a in _d.actions)
        {
            object v = _pending.TryGetValue(a.name, out var p) ? p : Default(a);
            SetParameter(a.parameter, Clamp(a, v));
        }
        _pending.Clear();
        foreach (var g in _d.stateTicks)
            animator.SetInteger(g.parameter, _entered.TryGetValue(g.state, out var e) ? _tick - e : 0);
        foreach (var c in _d.conditions)
            animator.SetBool(c.parameter, Compare(GetFloat(c.a), c.op, GetFloat(c.b)));
        // The Animator updates after this, in the same physics step.
    }

    void Start() { StartCoroutine(AfterAnimator()); }

    /// After the Animator's update of each physics step: what it did, then
    /// the outputs that follow the brain's states.
    IEnumerator AfterAnimator()
    {
        var wait = new WaitForFixedUpdate();
        while (true)
        {
            yield return wait;
            ObserveAnimator();
            Outputs();
        }
    }

    void ObserveAnimator()
    {
        _exitPulse.Clear();
        if (_xfActive && ++_xfElapsed >= _xfTicks) _xfActive = false;
        bool inTransition = animator.IsInTransition(0);
        int hash = inTransition ? animator.GetNextAnimatorStateInfo(0).shortNameHash
                                : animator.GetCurrentAnimatorStateInfo(0).shortNameHash;
        if (!_stateOfHash.TryGetValue(hash, out int now) || now == _state) return;
        var oldChain = _d.states[_state].chain; var newChain = _d.states[now].chain;
        foreach (var l in oldChain) if (Array.IndexOf(newChain, l) < 0) { _exitPulse.Add(l); _entered.Remove(l); }
        foreach (var l in newChain) if (Array.IndexOf(oldChain, l) < 0) _entered[l] = _tick;
        Transition taken = null;
        if (inTransition) _transitionOfHash.TryGetValue(animator.GetAnimatorTransitionInfo(0).userNameHash, out taken);
        if (taken != null && taken.blendTicks > 0)
        {
            _xfActive = true; _xfFrom = _state; _xfElapsed = 0; _xfTicks = taken.blendTicks;
            _xfCurve = taken.curve; _xfInterruptible = taken.interruptible;
        }
        else _xfActive = false;
        _state = now;
    }

    static float Curve(int kind, float t)
    {
        switch (kind) { case 0: return t; case 1: return t * t * (3f - 2f * t); case 2: return t * t; case 3: return 1f - (1f - t) * (1f - t); }
        return t;
    }

    float Activation(Holders h)
    {
        if (h.always) return 1f;
        foreach (var l in h.onExit) if (_exitPulse.Contains(l)) return 1f;
        if (_state < 0) return 0f;
        var chain = _d.states[_state].chain;
        bool inNew = false, inOld = false;
        foreach (var l in h.hold)
        {
            bool a = Array.IndexOf(chain, l) >= 0;
            bool b = _xfActive && Array.IndexOf(_d.states[_xfFrom].chain, l) >= 0;
            if (a && b) return 1f;
            inNew |= a; inOld |= b;
        }
        if (!_xfActive) return inNew ? 1f : 0f;
        if (inNew && inOld) return 1f;
        float c = Curve(_xfCurve, (float)_xfElapsed / _xfTicks);
        return Mathf.Max(inOld ? 1f - c : 0f, inNew ? c : 0f);
    }

    void Outputs()
    {
        float dt = 1f / _d.tickRate;
        bool moved = false;
        for (int i = 0; i < _d.locomotion.Length; ++i)
        {
            var m = _d.locomotion[i];
            if (!(Activation(m.holders) > 0f)) { _velocity[i] = Vector3.zero; continue; }
            if (m.mode == "rootMotion") { animator.applyRootMotion = true; continue; }
            Vector3 want = Move(m.move) * m.maxSpeed;
            float speed = want.magnitude;
            if (speed > m.maxSpeed) want *= m.maxSpeed / speed;
            Vector3 dv = want - _velocity[i];
            float dist = dv.magnitude, step = m.maxAccel * dt;
            _velocity[i] = dist > step ? _velocity[i] + dv * (step / dist) : want;
            if (!moved && characterController != null) { characterController.Move(ToUnity(_velocity[i]) * dt); moved = true; }
        }
        for (int i = 0; i < _d.layers.Length; ++i) StepLayer(i);
        for (int i = 0; i < _d.events.Length; ++i) StepEvent(i);
    }

    void StepLayer(int i)
    {
        var l = _d.layers[i];
        float act = Activation(l.holders);
        if (act > 0f)
        {
            float v = string.IsNullOrEmpty(l.source) ? l.value : GetFloat(l.source);
            v = Mathf.Min(Mathf.Max(v, l.rangeMin), l.rangeMax);
            _level[i] = v * act;
            if (_step[i] < l.fadeTicks) ++_step[i];
            _writing[i] = true;
        }
        else if (_step[i] > 0) --_step[i];
        if (_writing[i] && !(act > 0f) && _step[i] == 0) { _writing[i] = false; _level[i] = 0f; }
        float w = !_writing[i] ? 0f : _step[i] >= l.fadeTicks ? _level[i] : _level[i] * ((float)_step[i] / l.fadeTicks);
        animator.SetLayerWeight(l.layerIndex, w);
    }

    void StepEvent(int i)
    {
        var e = _d.events[i];
        if (_open[i] && _tick - _last[i] >= e.windowTicks) { _open[i] = false; OnBrainEvent?.Invoke(e.name, "close"); }
        if (!(Activation(e.holders) > 0f)) { _prev[i] = false; return; }
        bool trigger = false;
        foreach (var term in e.terms)
        {
            bool all = true;
            foreach (var lit in term.literals) all &= Holds(lit);
            if (all) { trigger = true; break; }
        }
        bool fire = e.edge == "rising" ? trigger && !_prev[i] : e.edge == "falling" ? !trigger && _prev[i] : trigger;
        _prev[i] = trigger;
        if (!fire || _open[i]) return;
        _last[i] = _tick;
        _open[i] = e.windowTicks > 0;
        OnBrainEvent?.Invoke(e.name, _open[i] ? "open" : "fire");
    }

    bool Holds(Literal l)
    {
        switch (l.op)
        {
            case "always": return true;
            case "never": return false;
            case "true": return GetBool(l.param);
            case "false": return !GetBool(l.param);
        }
        return Compare(GetFloat(l.param), l.op, string.IsNullOrEmpty(l.other) ? l.value : GetFloat(l.other));
    }

    static bool Compare(float a, string op, float b)
    {
        switch (op) { case "<": return a < b; case "<=": return a <= b; case ">": return a > b; case ">=": return a >= b; case "==": return a == b; case "!=": return a != b; }
        return false;
    }

    void SampleInput()
    {
#if ENABLE_INPUT_SYSTEM
        if (inputActions == null) return;
        foreach (var c in _d.contexts)
        {
            var map = inputActions.FindActionMap(c.map);
            if (map == null) continue;
            bool on = string.IsNullOrEmpty(c.activeWhen) ? c.active : GetBool(c.activeWhen);
            if (on && !map.enabled) map.Enable(); else if (!on && map.enabled) map.Disable();
        }
        foreach (var a in _d.actions)
        {
            foreach (var map in inputActions.actionMaps)
            {
                if (!map.enabled) continue;
                var action = map.FindAction(a.name);
                if (action == null) continue;
                if (a.type == "float2") { var v = action.ReadValue<Vector2>(); if (v != Vector2.zero) { PushChannel(a.name, v); break; } }
                else if (a.type == "float") { var v = action.ReadValue<float>(); if (v != 0f) { PushChannel(a.name, v); break; } }
                else if (a.type == "float3") { var v = action.ReadValue<Vector3>(); if (v != Vector3.zero) { PushChannel(a.name, v); break; } }
                else if (action.WasPerformedThisFrame() || (a.type == "bool" && action.IsPressed())) { PushChannel(a.name, true); break; }
            }
        }
#endif
    }

    object Default(ActionData a)
    {
        switch (a.type)
        {
            case "bool": case "event": return a.@default[0] != 0f;
            case "float2": return new Vector2(a.@default[0], a.@default[1]);
            case "float3": return new Vector3(a.@default[0], a.@default[1], a.@default[2]);
        }
        return a.@default[0];
    }

    static object Clamp(ActionData a, object v)
    {
        if (!a.hasRange) return v;
        if (v is float f) return Mathf.Clamp(f, a.rangeMin, a.rangeMax);
        if (v is Vector2 v2) return new Vector2(Mathf.Clamp(v2.x, a.rangeMin, a.rangeMax), Mathf.Clamp(v2.y, a.rangeMin, a.rangeMax));
        if (v is Vector3 v3) return new Vector3(Mathf.Clamp(v3.x, a.rangeMin, a.rangeMax), Mathf.Clamp(v3.y, a.rangeMin, a.rangeMax), Mathf.Clamp(v3.z, a.rangeMin, a.rangeMax));
        return v;
    }

    void Write(string name, object value)
    {
        foreach (var p in _d.parameters)
        {
            if (p.name != name) continue;
            var names = p.animatorParameters;
            if (value is bool b) animator.SetBool(names[0], b);
            else if (value is int n) animator.SetInteger(names[0], n);
            else if (value is float f) animator.SetFloat(names[0], f);
            else if (value is Vector2 v2) { animator.SetFloat(names[0], v2.x); animator.SetFloat(names[1], v2.y); }
            else if (value is Vector3 v3) { animator.SetFloat(names[0], v3.x); animator.SetFloat(names[1], v3.y); animator.SetFloat(names[2], v3.z); }
            return;
        }
    }

    bool GetBool(string name) => _values.TryGetValue(name, out var v) && v is bool b && b;
    float GetFloat(string name) => _values.TryGetValue(name, out var v) && v is float f ? f : 0f;
    Vector3 Move(string name)
    {
        if (string.IsNullOrEmpty(name) || !_values.TryGetValue(name, out var v)) return Vector3.zero;
        if (v is Vector2 m2) return new Vector3(m2.x, 0f, m2.y);
        return v is Vector3 m3 ? m3 : Vector3.zero;
    }

    /// A brain vector (the stage's axes, metres per second) in Unity's axes and units.
    Vector3 ToUnity(Vector3 v)
    {
        float[] s = { v.x, v.y, v.z };
        var m = _d.axisMap;
        return new Vector3(m.sign[0] * s[m.axis[0]], m.sign[1] * s[m.axis[1]], m.sign[2] * s[m.axis[2]]) * m.metreScale;
    }
}
