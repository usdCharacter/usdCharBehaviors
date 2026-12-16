extends Node
## usdBrain input contexts, written by brainxlate (the Godot translator).
##
## Godot's InputMap has no mapping contexts, so the brain's input profile
## becomes this small script: every binding is its own InputMap action
## (project_input.godot), and once per tick this node reads the bindings
## of the contexts that are active, higher priority first, lets a
## consuming context block lower ones on the same device control, applies
## the binding's trigger and modifiers, and pushes the result into the
## brain node's channels.
##
## Regenerated on every export.

@export var autotick := true
@export var brain_path := NodePath("../Brain")

var _data: Dictionary = {}
var _brain: Node
var _active := []
var _held := {}


func _input_data() -> Dictionary:
    return {}


func _ready() -> void:
    _data = _input_data()
    _brain = get_node_or_null(brain_path)
    for c in _data["contexts"]:
        _active.append(bool(c["active"]))
    # Run before the brain node in the same physics frame.
    process_physics_priority = -1


func _physics_process(delta: float) -> void:
    if autotick:
        sample(delta)


## Whether context \p name is active; game code may switch a context that
## follows no channel.
func set_context_active(name: StringName, on: bool) -> void:
    for i in _data["contexts"].size():
        if StringName(_data["contexts"][i]["name"]) == name:
            _active[i] = on


func sample(delta: float) -> void:
    if _brain == null:
        return
    for i in _data["contexts"].size():
        var param: String = _data["contexts"][i]["active_when"]
        if param != "":
            _active[i] = bool(_brain.get(param))
    var consumed := {}
    for a in _data["actions"]:
        var value = null
        for b in a["bindings"]:
            var ctx := int(b["context"])
            if ctx >= 0 and not _active[ctx]:
                continue
            var prio := int(b["priority"])
            if consumed.has(b["device"]) and int(consumed[b["device"]]) > prio:
                continue
            if ctx >= 0 and bool(_data["contexts"][ctx]["consumes"]):
                consumed[b["device"]] = prio
            var v = _read(a, b, delta)
            if v != null:
                value = v
                break
        if value != null:
            _brain.push_channel(StringName(a["name"]), value)


func _read(a: Dictionary, b: Dictionary, delta: float):
    var names: Array = b["actions"]
    var v = null
    match a["type"]:
        "float2":
            v = Input.get_vector(names[0], names[1], names[2], names[3])
            if v == Vector2.ZERO:
                return null
        "float":
            var s := Input.get_action_strength(names[0])
            if s == 0.0:
                return null
            v = s
        _:
            v = _button(names[0], b, delta)
            if not v:
                return null
    for m in b["modifiers"]:
        match m:
            "negate":
                v = -v if not v is bool else v
            "swizzleYX":
                if v is Vector2:
                    v = Vector2(v.y, v.x)
            "normalize":
                if v is Vector2 or v is Vector3:
                    v = v.normalized()
    return v


func _button(action: String, b: Dictionary, delta: float) -> bool:
    var down := Input.is_action_pressed(action)
    var t := float(_held.get(action, 0.0))
    var result := false
    match b["trigger"]:
        "pressed":
            result = Input.is_action_just_pressed(action)
        "released":
            result = Input.is_action_just_released(action)
        "held":
            result = down and t + delta >= float(b["hold_time"])
        "tap":
            result = Input.is_action_just_released(action) and t <= float(b["tap_time"])
        _:
            result = down
    _held[action] = t + delta if down else 0.0
    return result
