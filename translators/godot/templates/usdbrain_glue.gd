extends Node
## usdBrain translation glue, written by brainxlate (the Godot translator).
##
## The AnimationTree's state machine holds the brain's states and
## transitions; its advance expressions read this node's properties (one
## per blackboard slot) and call gate(), which keeps the brain's own
## rules the Godot state machine does not have: one transition per tick,
## the source state's minimum duration, and non-interruptible blends.
## This node also computes what Godot has no node for: layer weights
## (written as the AnimationTree's blend amounts), events (emitted as the
## brain_event signal) and capsule velocity (handed to the body).
##
## Drive it at the brain's fixed step: with autotick on, every physics
## frame is one tick, so set Engine.physics_ticks_per_second to DATA's
## tick_rate. Game code writes channels with push_channel() before the
## tick and parameters fed by runtime-only prims (taps, sensors, logic)
## with set_parameter().
##
## Regenerated on every export: edit the AnimationTree and the scene, not
## this file.

signal brain_event(event_name: StringName, phase: StringName)
signal state_changed(from_state: StringName, to_state: StringName)

@export var autotick := true
@export var tree_path := NodePath("../AnimationTree")
@export var body_path := NodePath("..")

var tick := 0
var _data: Dictionary = {}
var _tree: AnimationTree
var _playback: AnimationNodeStateMachinePlayback
var _body: Node
var _pending := {}
var _f32 := PackedFloat32Array([0.0])
var _state := -1
var _start_state := -1
var _entered := {}
var _xf_active := false
var _xf_from := -1
var _xf_elapsed := 0
var _xf_ticks := 0
var _xf_curve := 1
var _xf_interruptible := true
var _exit_pulse := {}
var _layer_level := []
var _layer_step := []
var _layer_writing := []
var _event_prev := []
var _event_open := []
var _event_last := []
var _event_expr := []
var _guard_expr := []
var _velocity := []
var _state_index := {}


## The per-brain data; the generated subclass returns it.
func _brain_data() -> Dictionary:
    return {}


func _ready() -> void:
    _data = _brain_data()
    _tree = get_node_or_null(tree_path) as AnimationTree
    _body = get_node_or_null(body_path)
    for i in _data["states"].size():
        _state_index[StringName(_data["states"][i]["name"])] = i
    for t in _data["transitions"]:
        _guard_expr.append(_compile(t["guard"]))
    for e in _data["events"]:
        _event_expr.append(_compile(e["trigger"]))
        _event_prev.append(false)
        _event_open.append(false)
        _event_last.append(0)
    for l in _data["layers"]:
        _layer_level.append(0.0)
        _layer_step.append(0)
        _layer_writing.append(false)
    for m in _data["locomotion"]:
        _velocity.append(Vector3.ZERO)
    for p in _data["params"]:
        set(p["name"], _value(p["type"], p["initial"]))
    if _tree != null:
        _tree.callback_mode_process = AnimationMixer.ANIMATION_CALLBACK_MODE_PROCESS_MANUAL
        _tree.active = true
        _playback = _tree.get("parameters/States/playback")
    _state = int(_data["initial"])
    if _state >= 0:
        for label in _data["states"][_state]["chain"]:
            _entered[label] = 1
        if _playback != null:
            _playback.start(StringName(_data["states"][_state]["name"]), true)
            _tree.advance(0.0)
    for i in _data["layers"].size():
        _write_layer(i, 0.0)


func _physics_process(_delta: float) -> void:
    if autotick:
        brain_tick()


## Queues a channel value for the next tick, as the brain's PushInput: a
## channel nobody pushed takes its default.
func push_channel(channel: StringName, value) -> void:
    _pending[channel] = value


## Writes a parameter fed by a runtime-only prim (a tap, a sensor, logic)
## or an external condition.
func set_parameter(param: StringName, value) -> void:
    for p in _data["params"]:
        if StringName(p["name"]) == param:
            set(p["name"], _convert(p["type"], value))
            return
    push_error("usdBrain: no parameter " + str(param))


## The leaf state the brain is in, by its Godot name.
func current_state() -> StringName:
    return StringName(_data["states"][_state]["name"]) if _state >= 0 else &""


## The brain label of the current leaf state.
func current_state_label() -> String:
    return _data["states"][_state]["label"] if _state >= 0 else ""


## Called by the advance expressions: whether transition \p i may be taken
## on this tick.
func gate(i: int) -> bool:
    var t: Dictionary = _data["transitions"][i]
    if _start_state != int(t["from"]):
        return false
    if tick - int(_entered.get(t["gate"], tick)) < int(t["min_ticks"]):
        return false
    if _xf_active and not _xf_interruptible:
        return false
    return true


## One brain tick: sample channels, step the state machine through the
## AnimationTree, then layers, locomotion and events.
func brain_tick() -> void:
    tick += 1
    var dt := 1.0 / float(_data["tick_rate"])
    for a in _data["actions"]:
        var v = _pending.get(StringName(a["name"]), null)
        if v == null:
            v = a["default"]
        set(a["param"], _clamp(a, _convert(a["type"], v)))
    _pending.clear()
    _exit_pulse.clear()
    if _xf_active:
        _xf_elapsed += 1
        if _xf_elapsed >= _xf_ticks:
            _xf_active = false
    _start_state = _state
    if _tree != null:
        # Godot takes no transition while it cross-fades; the brain does
        # when the blend is interruptible. Start that state directly.
        if _playback.get_fading_from_node() != &"" and _state >= 0:
            for i in _data["check_order"][_state]:
                var t: Dictionary = _data["transitions"][i]
                if gate(i) and _eval(_guard_expr[i]):
                    if int(t["to"]) != _state:
                        _playback.start(StringName(_data["states"][int(t["to"])]["name"]), true)
                    break
        _tree.advance(dt)
        var now: StringName = _playback.get_current_node()
        var next := int(_state_index.get(now, _state))
        if next != _state:
            _take(_state, next)
    _activation_and_outputs(dt)


func _take(from: int, to: int) -> void:
    var taken := -1
    for i in _data["check_order"][from]:
        var t: Dictionary = _data["transitions"][i]
        if int(t["to"]) == to and _eval(_guard_expr[i]):
            taken = i
            break
    if taken < 0:
        for i in _data["check_order"][from]:
            if int(_data["transitions"][i]["to"]) == to:
                taken = i
                break
    var old_chain: Array = _data["states"][from]["chain"]
    var new_chain: Array = _data["states"][to]["chain"]
    for label in old_chain:
        if not new_chain.has(label):
            _exit_pulse[label] = true
            _entered.erase(label)
    for label in new_chain:
        if not old_chain.has(label):
            _entered[label] = tick
    var blend_ticks := 0
    if taken >= 0:
        blend_ticks = int(_data["transitions"][taken]["blend_ticks"])
    if blend_ticks > 0:
        _xf_active = true
        _xf_from = from
        _xf_elapsed = 0
        _xf_ticks = blend_ticks
        _xf_curve = int(_data["transitions"][taken]["curve"])
        _xf_interruptible = bool(_data["transitions"][taken]["interruptible"])
    else:
        _xf_active = false
    _state = to
    state_changed.emit(StringName(_data["states"][from]["name"]), StringName(_data["states"][to]["name"]))


func _curve(kind: int, t: float) -> float:
    match kind:
        0:
            return t
        1:
            return t * t * (3.0 - 2.0 * t)
        2:
            return t * t
        3:
            return 1.0 - (1.0 - t) * (1.0 - t)
    return t


## Activation of a holder list: the maximum weight of the states holding
## it, 1 for an output no state names or a state exiting on this tick.
func _activation(h: Dictionary) -> float:
    if h["always"]:
        return 1.0
    for label in h["on_exit"]:
        if _exit_pulse.has(label):
            return 1.0
    var chain: Array = _data["states"][_state]["chain"] if _state >= 0 else []
    if not _xf_active:
        for label in h["hold"]:
            if chain.has(label):
                return 1.0
        return 0.0
    var c := _f(_curve(_xf_curve, float(_xf_elapsed) / float(_xf_ticks)))
    var from_chain: Array = _data["states"][_xf_from]["chain"]
    var best := 0.0
    var in_new := false
    var in_old := false
    for label in h["hold"]:
        var a := chain.has(label)
        var b := from_chain.has(label)
        if a and b:
            return 1.0
        if a:
            in_new = true
        if b:
            in_old = true
    if in_new and in_old:
        return 1.0
    if in_old:
        best = maxf(best, _f(1.0 - c))
    if in_new:
        best = maxf(best, c)
    return best


func _activation_and_outputs(dt: float) -> void:
    var moved := false
    for i in _data["locomotion"].size():
        var m: Dictionary = _data["locomotion"][i]
        var act := _activation(m["holders"])
        if not act > 0.0:
            _velocity[i] = Vector3.ZERO
            continue
        var move = get(m["move"]) if m["move"] != "" else Vector2.ZERO
        var speed_max := _f(m["max_speed"])
        var want := Vector3.ZERO
        if move is Vector2:
            want = Vector3(_f(move.x * speed_max), 0.0, _f(move.y * speed_max))
        else:
            want = Vector3(_f(move.x * speed_max), _f(move.y * speed_max), _f(move.z * speed_max))
        var speed := _f(sqrt(_f(_f(_f(want.x * want.x) + _f(want.y * want.y)) + _f(want.z * want.z))))
        if speed > speed_max:
            var s := _f(speed_max / speed)
            want = Vector3(_f(want.x * s), _f(want.y * s), _f(want.z * s))
        var vel: Vector3 = _velocity[i]
        var dv := Vector3(_f(want.x - vel.x), _f(want.y - vel.y), _f(want.z - vel.z))
        var dist := _f(sqrt(_f(_f(_f(dv.x * dv.x) + _f(dv.y * dv.y)) + _f(dv.z * dv.z))))
        var step := _f(_f(m["max_accel"]) * _f(dt))
        if dist > step:
            var s2 := _f(step / dist)
            vel = Vector3(_f(vel.x + _f(dv.x * s2)), _f(vel.y + _f(dv.y * s2)), _f(vel.z + _f(dv.z * s2)))
        else:
            vel = want
        _velocity[i] = vel
        # The first active capsule moves the body, as the runtime's host
        # sees the first MoveCapsule of a tick.
        if m["mode"] == "capsule" and not moved and _body != null and _body.has_method("brain_move"):
            _body.brain_move(_to_engine(vel), dt)
            moved = true
    if not moved and _body != null and _body.has_method("brain_stop"):
        _body.brain_stop()
    for i in _data["layers"].size():
        _step_layer(i)
    for i in _data["events"].size():
        _step_event(i)


func _step_layer(i: int) -> void:
    var l: Dictionary = _data["layers"][i]
    var act := _activation(l["holders"])
    var fade := int(l["fade_ticks"])
    if act > 0.0:
        var v: float = _f(l["value"]) if l["source"] == "" else float(get(l["source"]))
        v = maxf(v, _f(l["range_min"]))
        v = minf(v, _f(l["range_max"]))
        _layer_level[i] = _f(v * act)
        if _layer_step[i] < fade:
            _layer_step[i] += 1
        _layer_writing[i] = true
    elif _layer_step[i] > 0:
        _layer_step[i] -= 1
    if _layer_writing[i] and not act > 0.0 and _layer_step[i] == 0:
        _layer_writing[i] = false
        _layer_level[i] = 0.0
    var influence := 0.0
    if not _layer_writing[i]:
        influence = 0.0
    elif _layer_step[i] >= fade:
        influence = _layer_level[i]
    else:
        influence = _f(_layer_level[i] * _f(float(_layer_step[i]) / float(fade)))
    _write_layer(i, influence)


func _write_layer(i: int, value: float) -> void:
    if _tree != null:
        _tree.set(_data["layers"][i]["parameter"], value)


func _step_event(i: int) -> void:
    var e: Dictionary = _data["events"][i]
    var window := int(e["window_ticks"])
    if _event_open[i] and tick - _event_last[i] >= window:
        _event_open[i] = false
        brain_event.emit(StringName(e["name"]), &"close")
    if not _activation(e["holders"]) > 0.0:
        _event_prev[i] = false
        return
    var trigger := _eval(_event_expr[i])
    var fire := false
    match e["edge"]:
        "rising":
            fire = trigger and not _event_prev[i]
        "falling":
            fire = not trigger and _event_prev[i]
        _:
            fire = trigger
    _event_prev[i] = trigger
    if not fire or _event_open[i]:
        return
    _event_last[i] = tick
    _event_open[i] = window > 0
    brain_event.emit(StringName(e["name"]), &"open" if _event_open[i] else &"fire")


func _compile(text: String) -> Expression:
    var expr := Expression.new()
    if expr.parse(text) != OK:
        push_error("usdBrain: cannot parse condition " + text + ": " + expr.get_error_text())
    return expr


func _eval(expr: Expression) -> bool:
    var result = expr.execute([], self)
    return bool(result) if not expr.has_execute_failed() else false


func _f(x: float) -> float:
    _f32[0] = x
    return _f32[0]


func _clamp(a: Dictionary, v):
    if not a["has_range"]:
        return v
    var lo := _f(a["range_min"])
    var hi := _f(a["range_max"])
    if v is float:
        return clampf(v, lo, hi)
    if v is Vector2:
        return Vector2(clampf(v.x, lo, hi), clampf(v.y, lo, hi))
    if v is Vector3:
        return Vector3(clampf(v.x, lo, hi), clampf(v.y, lo, hi), clampf(v.z, lo, hi))
    return v


func _value(type: String, v):
    return _convert(type, v)


func _convert(type: String, v):
    match type:
        "bool", "event":
            return bool(v)
        "int":
            return int(v)
        "float":
            return _f(float(v))
        "float2":
            if v is Vector2:
                return v
            return Vector2(float(v[0]), float(v[1]))
        "float3":
            if v is Vector3:
                return v
            return Vector3(float(v[0]), float(v[1]), float(v[2]))
        "quatf":
            if v is Quaternion:
                return v
            return Quaternion(float(v[0]), float(v[1]), float(v[2]), float(v[3]))
    return v


## A brain vector (the stage's axes, metres) in Godot's axes.
func _to_engine(v: Vector3) -> Vector3:
    var axis: Array = _data["axis_map"]["axis"]
    var sign: Array = _data["axis_map"]["sign"]
    var s := [v.x, v.y, v.z]
    return Vector3(sign[0] * s[axis[0]], sign[1] * s[axis[1]], sign[2] * s[axis[2]])
