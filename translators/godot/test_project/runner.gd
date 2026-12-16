extends SceneTree
## Loads a translated brain, checks the resources Godot built from it, and
## drives it with a recorded input, one sample per tick, writing the trace
## the conformance test compares with brainRuntime's.
##
## godot --headless --path <project> --script res://runner.gd -- \
##     <scene res path> <input.json> <trace.json>

var _events := []
var _errors := []


var _done := false


func _initialize() -> void:
    # Nodes added here are not ready until the main loop runs: the work
    # happens on the first process frame.
    pass


func _process(_delta: float) -> bool:
    if _done:
        return true
    _done = true
    var args := OS.get_cmdline_user_args()
    if args.size() != 3:
        printerr("runner: want <scene> <input.json> <trace.json>")
        quit(2)
        return true
    var trace := _run(args[0], args[1])
    var file := FileAccess.open(args[2], FileAccess.WRITE)
    file.store_string(JSON.stringify(trace, "  ", false) + "\n")
    file.close()
    for e in _errors:
        printerr("runner: " + e)
    quit(1 if _errors.size() > 0 else 0)
    return true


func _check(ok: bool, what: String) -> void:
    if not ok:
        _errors.append(what)


func _check_input(input_node: Node, brain: Node) -> void:
    for a in input_node.DATA["actions"]:
        for b in a["bindings"]:
            if b["trigger"] != "value" or b["modifiers"].size() > 0:
                continue
            var ctx := int(b["context"])
            if ctx >= 0 and not input_node.DATA["contexts"][ctx]["active"]:
                continue
            var names: Array = b["actions"]
            var press: String = names[1] if names.size() == 4 else names[0]
            Input.action_press(press, 1.0)
            input_node.sample(1.0 / 60.0)
            Input.action_release(press)
            var pushed = brain._pending.get(StringName(a["name"]), null)
            _check(pushed != null, "pressing %s pushed nothing into channel %s" % [press, a["name"]])
            if a["type"] == "float2" and pushed != null:
                _check(pushed.x > 0.9, "pressing %s pushed %s into %s" % [press, pushed, a["name"]])
            brain._pending.clear()
            return


func _run(scene_path: String, input_path: String) -> Dictionary:
    var trace := {"trace": 1, "producer": "godot " + Engine.get_version_info()["string"], "ticks": [], "errors": _errors}
    var packed = load(scene_path)
    _check(packed is PackedScene, "the scene did not load as a PackedScene")
    if not packed is PackedScene:
        return trace
    var root: Node = packed.instantiate()
    var brain: Node = root.get_node_or_null("Brain")
    var input_node: Node = root.get_node_or_null("Input")
    var tree := root.get_node_or_null("AnimationTree") as AnimationTree
    _check(brain != null and input_node != null and tree != null, "the scene lacks Brain, Input or AnimationTree")
    if brain == null or tree == null:
        return trace
    brain.autotick = false
    if input_node != null:
        input_node.autotick = false
    get_root().add_child(root)
    var data: Dictionary = brain.DATA
    trace["brain"] = data["brain"]

    # What Godot built from the files.
    var bt := tree.tree_root as AnimationNodeBlendTree
    _check(bt != null, "tree_root is not an AnimationNodeBlendTree")
    var sm: AnimationNodeStateMachine = bt.get_node("States") if bt != null and bt.has_node("States") else null
    _check(sm != null, "the blend tree has no States state machine")
    if sm != null:
        for s in data["states"]:
            _check(sm.has_node(s["name"]), "state machine lacks state " + s["name"])
            _check(tree.has_animation("brain/" + s["name"]), "library lacks clip brain/" + s["name"])
        for i in sm.get_transition_count():
            var from := String(sm.get_transition_from(i))
            var to := String(sm.get_transition_to(i))
            var t := sm.get_transition(i)
            _check(t.advance_mode == AnimationNodeStateMachineTransition.ADVANCE_MODE_AUTO, "transition %s>%s is not auto" % [from, to])
            if from != "Start":
                var e := Expression.new()
                _check(e.parse(t.advance_expression) == OK, "expression of %s>%s does not parse: %s" % [from, to, t.advance_expression])
    for l in data["layers"]:
        _check(bt != null and bt.has_node("Layer_" + l["name"]), "blend tree lacks Layer_" + l["name"])
    if input_node != null:
        for a in input_node.DATA["actions"]:
            for b in a["bindings"]:
                for action in b["actions"]:
                    _check(InputMap.has_action(action), "InputMap lacks action " + action)
                    if InputMap.has_action(action):
                        _check(InputMap.action_get_events(action).size() == 1, "action %s has no event" % action)
    var body := root as CharacterBody3D
    if data["locomotion"].size() > 0 and data["locomotion"][0]["mode"] == "capsule":
        _check(body != null and body.has_method("brain_move"), "the root is not the movement CharacterBody3D")

    # The input contexts script: press the first value binding of an action
    # in an active context and see the channel pushed into the brain node.
    if input_node != null:
        _check_input(input_node, brain)

    brain.brain_event.connect(func(n, p): _events.append([n, p]))
    var action_of := {}
    for a in data["actions"]:
        action_of[a["label"]] = a["name"]
    var param_of := {}
    for p in data["params"]:
        param_of[p["label"]] = p["name"]
    var layer_label := {}
    for l in data["layers"]:
        layer_label[l["parameter"]] = l["label"]
    var event_label := {}
    for e in data["events"]:
        event_label[e["name"]] = e["label"]
    var axis: Array = data["axis_map"]["axis"]
    var sign: Array = data["axis_map"]["sign"]

    var input = JSON.parse_string(FileAccess.get_file_as_string(input_path))
    _check(input is Dictionary, "cannot read " + input_path)
    if not input is Dictionary:
        return trace
    for t in range(1, int(input["ticks"]) + 1):
        for step in input["steps"]:
            if t < int(step["from"]) or t > int(step["to"]):
                continue
            var channels: Dictionary = step.get("channels", {})
            for label in channels:
                _check(action_of.has(label), "no action for channel " + label)
                if action_of.has(label):
                    brain.push_channel(StringName(action_of[label]), channels[label])
            var slots: Dictionary = step.get("slots", {})
            for label in slots:
                _check(param_of.has(label), "no parameter for slot " + label)
                if param_of.has(label):
                    brain.set_parameter(StringName(param_of[label]), slots[label])
        _events.clear()
        brain.brain_tick()
        var record := {"t": t, "state": brain.current_state_label()}
        # The state Godot's own playback reports must be the one the brain
        # node follows.
        var playback: AnimationNodeStateMachinePlayback = tree.get("parameters/States/playback")
        if data["states"].size() > 0:
            _check(String(playback.get_current_node()) == String(brain.current_state()), "tick %d: playback is in %s, brain node in %s" % [t, playback.get_current_node(), brain.current_state()])
        var layers := {}
        for parameter in layer_label:
            layers[layer_label[parameter]] = float(tree.get(parameter))
        record["layers"] = layers
        var events := []
        for e in _events:
            events.append([event_label[String(e[0])], String(e[1])])
        record["events"] = events
        var v := Vector3.ZERO
        if body != null:
            v = body.velocity
        # Back to the brain's axes: engine[i] = sign[i] * stage[axis[i]].
        var back := [0.0, 0.0, 0.0]
        var ev := [v.x, v.y, v.z]
        for i in 3:
            back[axis[i]] = sign[i] * ev[i]
        record["velocity"] = back
        trace["ticks"].append(record)
    return trace
