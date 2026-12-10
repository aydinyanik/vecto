# GAME-010: headless check of a character with a skinned mesh attachment (the Vecto export
# runtime/samples/weighted_arm.*: a rectangle bound Weighted to two Bones).
#
# Run by check_godot.py after it generated characters/arm.vchar, arm.vchar.json, the atlas
# page and expected_bend_6.txt (`vchar pose arm.vchar bend 6 --vertices`) and imported the
# project:
#
#   godot --headless --path runtime/godot/test_project --script res://check_mesh.gd
#
# For the imported .vchar (and the .vchar.json where this build reads JSON) it compares, at
# frame 6 of "bend", the node's pose bounds (the skinned mesh vertices) and every character
# node's world transform with vchar's. Then a node plays "bend" in the tree for a few frames,
# so the mesh items are built and their vertices uploaded. Exits 0 when every check passes.
#
# GAME-011: user arguments `++ <name> <action> <frame>` check characters/<name>.vchar the same
# way against expected_<action>_<frame>.txt (check_godot.py runs it for live_arm, a Live Mesh
# character, at frame 6 of "poses").
extends SceneTree

const TOLERANCE := 1e-4
const FRAMES_TO_PLAY := 10

var ACTION := "bend"
var FRAME := 6.0
var _name := "arm"
var _deformation := 0  # GAME-013
var _failures := 0
var _frames := 0
var _player
var _frame_rate := 30.0


func _initialize() -> void:
	var arguments := OS.get_cmdline_user_args()
	if arguments.size() >= 3:
		_name = arguments[0]
		ACTION = arguments[1]
		FRAME = arguments[2].to_float()
	var expected_file := "expected_%s_%d.txt" % [ACTION, int(FRAME)]
	# GAME-013: `++ <name> <action> <frame> <deformation>` sets the node's deformation (0
	# Automatic, 1 Live Mesh, 2 Corrections) against expected_<name>_<action>_<frame>_<deformation>.txt.
	if arguments.size() == 4:
		_deformation = arguments[3].to_int()
		expected_file = "expected_%s_%s_%d_%d.txt" % [_name, ACTION, int(FRAME), _deformation]
	var expected := _read_expected("res://characters/" + expected_file)
	if expected.is_empty():
		_fail(expected_file + " is missing or empty")
		quit(1)
		return
	_check_resource("res://characters/%s.vchar" % _name, expected)
	if ResourceLoader.get_recognized_extensions_for_type("VectoCharacterData").has("json"):
		_check_resource("res://characters/%s.vchar.json" % _name, expected)
	else:
		print("This build reads no .vchar.json; JSON check skipped.")
	_player = ClassDB.instantiate("VectoCharacter")
	_player.character = load("res://characters/%s.vchar" % _name)
	_player.deformation = _deformation  # GAME-013
	root.add_child(_player)
	_player.play(ACTION)


func _process(_delta: float) -> bool:
	_frames += 1
	if _frames < FRAMES_TO_PLAY:
		return false
	if not _player.is_playing() or _player.get_time() <= 0.0:
		_fail("playing bend: the action did not advance")
	if _player.get_pose_bounds().size.x <= 0.0:
		_fail("playing bend: the mesh draws nothing")
	if _failures == 0:
		print("VectoCharacter mesh check passed: the %s mesh matches vchar pose and plays." % _name)
		quit(0)
	else:
		quit(1)
	return true


func _check_resource(path: String, expected: Dictionary) -> void:
	var data = load(path)
	if data == null or data.get_class() != "VectoCharacterData":
		_fail("%s did not load as VectoCharacterData" % path)
		return
	if not data.is_valid():
		_fail("%s is invalid: %s" % [path, data.get_load_error()])
		return
	if not data.get_action_names().has(ACTION):
		_fail("%s has no %s action" % [path, ACTION])
	var node = ClassDB.instantiate("VectoCharacter")
	node.character = data
	node.deformation = _deformation  # GAME-013
	root.add_child(node)
	node.action = ACTION
	node.time = FRAME / _frame_rate
	var bounds: Rect2 = node.get_pose_bounds()
	var want: Rect2 = expected["bounds"]
	if not _close_rect(bounds, want):
		_fail("%s: pose bounds %s, vchar pose gives %s" % [path, bounds, want])
	var transforms: Dictionary = expected["transforms"]
	for name in transforms:
		var got: Transform2D = node.get_character_node_transform(name)
		var reference: Transform2D = transforms[name]
		if not _close_transform(got, reference):
			_fail("%s: node %s world transform %s, vchar pose gives %s" % [path, name, got, reference])
	print("%s: bounds %s and %d node transforms match vchar pose at frame %d of %s (deformation %d)."
		% [path, bounds, transforms.size(), int(FRAME), ACTION, _deformation])
	node.queue_free()


# Parses `vchar pose <file> bend 6 --vertices` (as check_character.gd) and a last line
# "rate <frames per second>".
func _read_expected(path: String) -> Dictionary:
	var file := FileAccess.open(path, FileAccess.READ)
	if file == null:
		return {}
	var transforms := {}
	var have_bounds := false
	var low := Vector2.ZERO
	var high := Vector2.ZERO
	while not file.eof_reached():
		var line := file.get_line()
		if line.is_empty() or line.begins_with("#") or line.begins_with("draw "):
			continue
		var parts := line.strip_edges().split(" ", false)
		if line.begins_with(" "):
			var point := Vector2(parts[0].to_float(), parts[1].to_float())
			if not have_bounds:
				low = point
				high = point
				have_bounds = true
			low = low.min(point)
			high = high.max(point)
		elif parts.size() == 7:
			transforms[parts[0]] = Transform2D(
				Vector2(parts[1].to_float(), parts[2].to_float()),
				Vector2(parts[3].to_float(), parts[4].to_float()),
				Vector2(parts[5].to_float(), parts[6].to_float()))
		elif parts.size() == 2 and parts[0] == "rate":
			# Added by check_godot.py: the action's frame rate.
			_frame_rate = parts[1].to_float()
	if transforms.is_empty() or not have_bounds:
		return {}
	return {"transforms": transforms, "bounds": Rect2(low, high - low)}


func _close(a: float, b: float) -> bool:
	return absf(a - b) <= TOLERANCE * maxf(1.0, absf(b))


func _close_vector(a: Vector2, b: Vector2) -> bool:
	return _close(a.x, b.x) and _close(a.y, b.y)


func _close_rect(a: Rect2, b: Rect2) -> bool:
	return _close_vector(a.position, b.position) and _close_vector(a.size, b.size)


func _close_transform(a: Transform2D, b: Transform2D) -> bool:
	return _close_vector(a.x, b.x) and _close_vector(a.y, b.y) and _close_vector(a.origin, b.origin)


func _fail(message: String) -> void:
	_failures += 1
	printerr("FAILED: " + message)
