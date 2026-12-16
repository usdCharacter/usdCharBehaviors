extends SceneTree
## Headless smoke test of the usdBrain GDExtension. Run by
## plugins/godot/cmake/runGodotTest.cmake after an import pass:
##
##   godot --headless --path <copy> --script res://run_tests.gd
##
## Builds a scene in code: a CharacterBody3D with a BrainCharacter (the
## rolling-ball brain at 30 Hz against physics at 60 Hz), a Skeleton3D with
## a "Root" bone posed by BrainPoseModifier3D, and an "enemy" collider for
## the proximity sensor. Drives InputMap actions, steps physics frames and
## checks inputs, states, events (signals), root motion, sensors, the pose,
## rollback and the import-time rig check. Quits with 0 when every check
## passed, 1 otherwise.

const FRAMES := 150

var failures := 0
var frame := 0
var character: BrainCharacter
var body: CharacterBody3D
var skeleton: Skeleton3D
var events: Array = []
var per_event_signals: Array = []
var stepped_ticks := 0
var root_pose_seen := Transform3D()
var root_bone := -1
var snapshot_at_40 := PackedByteArray()
var tick_at_40 := 0


func check(condition: bool, what: String) -> void:
	if not condition:
		failures += 1
		printerr("FAIL: ", what)
	else:
		print("ok: ", what)


func _initialize() -> void:
	print("usdBrain headless test on Godot ", Engine.get_version_info().string)
	for type_name in ["BrainProgram", "RigProgram", "BrainCharacter", "BrainPoseModifier3D"]:
		check(ClassDB.class_exists(type_name), "class %s is registered" % type_name)

	# The importer's resources, and the rig check it made.
	var program: BrainProgram = load("res://ball.brainexec")
	check(program != null and program.is_valid(), "ball.brainexec imports as a valid BrainProgram")
	if program == null:
		return
	check(is_equal_approx(program.get_tick_rate(), 30.0), "the tick rate is 30 Hz")
	check(program.get_rig_path() == "res://ball.rigexec", "the importer stored the paired rig")
	check("Move" in program.get_channel_names(), "the Move channel is listed")
	check(program.get_event_names() == PackedStringArray(["Jumped", "StartedRolling"]),
		"the event outputs are listed: %s" % [program.get_event_names()])
	var sensor: Dictionary = program.get_sensor_info(0)
	check(sensor.get("kind") == BrainProgram.SENSOR_PROXIMITY and sensor.get("period_ticks") == 3,
		"the sensor table reads back: %s" % [sensor])
	var rig: RigProgram = load("res://ball.rigexec")
	check(rig != null and rig.is_valid(), "ball.rigexec imports as a valid RigProgram")
	check(program.check_rig(rig) == "", "the brain passes the rig check against its rig")
	check(rig.get_table_hash() == program.get_rig_hash(), "table hash equals the program's pin")
	var mock := BrainProgram.from_bytes(FileAccess.get_file_as_bytes("res://mock_brain.bytes"))
	check(mock.is_valid(), "the mock brain loads from bytes")
	var refused := mock.check_rig(rig)
	check(refused != "", "a brain compiled for another rig is refused: " + refused)
	var raw := BrainProgram.from_bytes(PackedByteArray([1, 2, 3, 4]))
	check(not raw.is_valid() and raw.get_load_error() != "", "garbage bytes are refused: " + raw.get_load_error())

	# Input actions.
	for action in ["move_left", "move_right", "move_forward", "move_back", "jump"]:
		InputMap.add_action(action)

	# The scene.
	var world := Node3D.new()
	world.name = "World"
	root.add_child(world)

	var enemy := StaticBody3D.new()
	enemy.name = "Enemy"
	enemy.collision_layer = 2
	enemy.position = Vector3(3, 0, 0)
	var enemy_shape := CollisionShape3D.new()
	enemy_shape.shape = SphereShape3D.new()
	enemy_shape.shape.radius = 0.25
	enemy.add_child(enemy_shape)
	world.add_child(enemy)

	body = CharacterBody3D.new()
	body.name = "Body"
	body.collision_mask = 0
	var capsule := CollisionShape3D.new()
	capsule.shape = CapsuleShape3D.new()
	body.add_child(capsule)
	world.add_child(body)

	character = BrainCharacter.new()
	character.name = "Brain"
	character.brain_program = program
	character.body_path = NodePath("..")
	character.sensor_tag_layers = {"enemy": 2}
	character.emit_event_signals = true
	character.skeleton_path = NodePath("Skeleton")
	skeleton = Skeleton3D.new()
	skeleton.name = "Skeleton"
	skeleton.add_bone("Root")
	root_bone = skeleton.find_bone("Root")
	character.add_child(skeleton)
	body.add_child(character)
	character.brain_event.connect(_on_brain_event)
	character.stepped.connect(func(_tick: int) -> void: stepped_ticks += 1)


func _on_brain_event(output_name: StringName, phase: int, payload: Array) -> void:
	events.append([character.get_tick_count(), String(output_name), phase, payload])


func _on_started_signal(phase: int, _payload: Array) -> void:
	per_event_signals.append(phase)


func _on_modification_processed() -> void:
	if root_bone >= 0:
		root_pose_seen = skeleton.get_bone_global_pose(root_bone)


## The scene's nodes are ready from the first frame on: bind there.
func _setup_bindings() -> void:
	check(character.is_bound(), "the character bound on ready: " + character.get_last_error())
	check(character.connect("event_StartedRolling", _on_started_signal) == OK,
		"the per-event signal exists")
	check(character.bind_vector("move_left", "move_right", "move_forward", "move_back", "Move"),
		"Move is bound to four actions")
	check(character.bind_action("jump", "Jump"), "Jump is bound to an action")
	check(not character.bind_action("jump", "NoSuchChannel"), "binding an unknown channel fails")
	check(not character.push_input("Move", "a string"), "a value of the wrong type is refused")
	check(character.channel_index(&"Move") >= 0, "channel_index resolves Move")
	check(character.get_joint_count() > 0, "the rig has joints: %s" % [character.get_joint_paths()])



## Added with call_deferred while the character bound: there from frame 2.
func _find_pose_modifier() -> void:
	# BrainCharacter.skeleton_path added a BrainPoseModifier3D to the
	# skeleton. A modifier's pose holds only until the frame's modifier pass
	# ends, so the bone is read when the modifier reports it processed.
	var modifier: BrainPoseModifier3D = null
	for child in skeleton.get_children():
		if child is BrainPoseModifier3D:
			modifier = child
	check(modifier != null, "skeleton_path added a BrainPoseModifier3D")
	if modifier != null:
		modifier.modification_processed.connect(_on_modification_processed)


func _physics_process(_delta: float) -> bool:
	frame += 1
	if character == null:
		failures += 1
		return _finish()
	if frame == 1:
		_setup_bindings()
	if frame == 3:
		_find_pose_modifier()
	if frame == 5:
		Input.action_press("move_right")
	if frame == 30:
		Input.action_press("jump")
	if frame == 31:
		Input.action_release("jump")
	if frame == 40:
		snapshot_at_40 = character.snapshot()
		tick_at_40 = character.get_tick_count()
	if frame >= FRAMES:
		return _finish()
	return false


func _finish() -> bool:
	if character == null:
		quit(1)
		return true
	var ticks := character.get_tick_count()
	# Physics at 60 Hz, brain at 30 Hz: one tick per two physics frames.
	check(abs(ticks - FRAMES / 2) <= 2, "%d ticks over %d physics frames" % [ticks, FRAMES])
	check(stepped_ticks == ticks, "stepped fired once per tick")
	check(character.get_dropped_steps() == 0, "no steps were dropped")
	check(not character.is_failed(), "the brain did not fail")

	# Move from the actions went to the rig and came back through the taps.
	var ball_pos = character.get_slot("ball:pos")
	check(ball_pos is Vector3 and is_equal_approx(ball_pos.x, 1.0), "the tap fed ball:pos = %s" % [ball_pos])
	check(character.get_active_state("Main") == "Rolling", "the machine is Rolling")
	check(character.get_out_channel("Rolling") == true, "the Rolling out channel is true")
	check(character.debug_active_states.get("Main") == "Rolling", "debug_active_states shows Rolling")
	check(character.debug_slots.has("near"), "debug_slots lists the slots")

	# Events: StartedRolling opened and closed 6 ticks later; Jumped fired once.
	var started := events.filter(func(e): return e[1] == "StartedRolling")
	check(started.size() == 2 and started[0][2] == BrainProgram.PHASE_OPEN and started[1][2] == BrainProgram.PHASE_CLOSE,
		"StartedRolling opened then closed: %s" % [started])
	if started.size() == 2:
		check(started[1][0] - started[0][0] == 6, "its window is 6 ticks")
		check(started[0][3].size() == 2, "it carries its two payload values")
	check(per_event_signals == [BrainProgram.PHASE_OPEN, BrainProgram.PHASE_CLOSE], "event_StartedRolling fired too")
	var jumped := events.filter(func(e): return e[1] == "Jumped")
	check(jumped.size() == 1 and jumped[0][2] == BrainProgram.PHASE_FIRE, "Jumped fired once: %s" % [jumped])

	# Root motion: the capsule moved the body along +x at 2 m/s, and the
	# Position channel wrote it back.
	check(body.global_position.x > 1.0, "the body moved: %s" % [body.global_position])
	var written = character.get_slot("body:pos")
	check(written is Vector3 and absf(written.x - body.global_position.x) < 0.2,
		"Position was written back: %s vs %s" % [written, body.global_position])

	# The proximity sensor saw the enemy (layer 2) and answered a distance.
	var near = character.get_slot("near")
	check(near is float and near > 0.0 and near < 4.0, "the sensor answered %s" % [near])

	# The pose bridge posed the Root bone at the rig's translation.
	check(is_equal_approx(root_pose_seen.origin.x, 1.0) or absf(root_pose_seen.origin.x - 1.0) < 0.05,
		"the Root bone follows the rig: %s" % [root_pose_seen.origin])
	var alpha := character.get_interpolation_alpha()
	check(alpha >= 0.0 and alpha <= 1.0, "interpolation alpha %f" % alpha)

	# Rollback.
	check(not snapshot_at_40.is_empty(), "a snapshot was taken")
	check(character.restore(snapshot_at_40), "the snapshot restores")
	check(character.get_tick_count() == tick_at_40, "the tick count went back to %d" % tick_at_40)
	check(not character.restore(PackedByteArray([0, 1, 2])), "garbage does not restore")

	print("%d failure(s)" % failures)
	quit(0 if failures == 0 else 1)
	return true
