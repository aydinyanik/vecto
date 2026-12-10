# GAME-033: headless check of a character with a sequence attachment (the Vecto export
# runtime/samples/drawing_swap.*: a Drawing Layer "Mouth" whose cels Closed, Open and a copy of
# Closed play on held, repeated and blank exposures above a Body cutout).
#
# Run by check_godot.py after it generated characters/swap.vchar, swap.vchar.json, the atlas
# page and expected_swap_<frame>.txt (`vchar pose swap.vchar "face Clip" <frame> --vertices`)
# and imported the project:
#
#   godot --headless --path runtime/godot/test_project --script res://check_sequence.gd
#
# For the imported .vchar (and the .vchar.json where this build reads JSON) it compares, at
# frames 0 (Closed), 2 (Open), 6 (Closed again) and 8 (blank), the node's pose bounds and every
# character node's world transform with vchar's. Then a node plays the Action in the tree for a
# few frames, so the quads are built and uploaded. Exits 0 when every check passes.
extends SceneTree

const TOLERANCE := 1e-4
const ACTION := "face Clip"
const FRAMES := [0, 2, 6, 8]
const FRAMES_TO_PLAY := 10

var _failures := 0
var _frames := 0
var _player
var _frame_rate := 30.0


func _initialize() -> void:
	var expected := {}
	for frame in FRAMES:
		var poses := _read_expected("res://characters/expected_swap_%d.txt" % frame)
		if poses.is_empty():
			_fail("expected_swap_%d.txt is missing or empty" % frame)
			quit(1)
			return
		expected[frame] = poses
	if expected[0]["bounds"].is_equal_approx(expected[2]["bounds"]):
		_fail("the Closed and Open cels give the same bounds; the check would see no swap")
	_check_resource("res://characters/swap.vchar", expected)
	if ResourceLoader.get_recognized_extensions_for_type("VectoCharacterData").has("json"):
		_check_resource("res://characters/swap.vchar.json", expected)
	else:
		print("This build reads no .vchar.json; JSON check skipped.")
	_check_animation_player(expected)
	_player = ClassDB.instantiate("VectoCharacter")
	_player.character = load("res://characters/swap.vchar")
	root.add_child(_player)
	_player.play(ACTION)


func _process(_delta: float) -> bool:
	_frames += 1
	if _frames < FRAMES_TO_PLAY:
		return false
	if not _player.is_playing() or _player.get_time() <= 0.0:
		_fail("playing %s: the action did not advance" % ACTION)
	if _player.get_pose_bounds().size.x <= 0.0:
		_fail("playing %s: the character draws nothing" % ACTION)
	if _failures == 0:
		print("VectoCharacter sequence check passed: every cel matches vchar pose and the swap plays.")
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
	root.add_child(node)
	node.action = ACTION
	for frame in FRAMES:
		# The middle of the frame: step keys at whole frames hold for the whole frame.
		node.time = (frame + 0.5) / _frame_rate
		var bounds: Rect2 = node.get_pose_bounds()
		var want: Rect2 = expected[frame]["bounds"]
		if not _close_rect(bounds, want):
			_fail("%s: frame %d pose bounds %s, vchar pose gives %s" % [path, frame, bounds, want])
		var transforms: Dictionary = expected[frame]["transforms"]
		for name in transforms:
			var got: Transform2D = node.get_character_node_transform(name)
			var reference: Transform2D = transforms[name]
			if not _close_transform(got, reference):
				_fail("%s: frame %d node %s world transform %s, vchar pose gives %s" % [path, frame, name, got, reference])
	print("%s: bounds and node transforms match vchar pose at frames %s of %s." % [path, FRAMES, ACTION])
	node.queue_free()


# GAME-051 with GAME-033: an AnimationPlayer driving the character with its animation library
# shows the same cel as vchar at every checked frame (seeking forward, then back).
func _check_animation_player(expected: Dictionary) -> void:
	var data = load("res://characters/swap.vchar")
	var node = ClassDB.instantiate("VectoCharacter")
	node.character = data
	root.add_child(node)
	var player := AnimationPlayer.new()
	player.callback_mode_process = AnimationMixer.ANIMATION_CALLBACK_MODE_PROCESS_MANUAL
	node.add_child(player)
	player.add_animation_library("", data.get_animation_library())
	if not player.has_animation(ACTION):
		_fail("the animation library has no %s" % ACTION)
		node.queue_free()
		return
	player.play(ACTION)
	player.advance(0.0)
	var order: Array = FRAMES.duplicate()
	order.append_array([6, 0])
	for frame in order:
		player.seek((frame + 0.5) / _frame_rate, true)
		var bounds: Rect2 = node.get_pose_bounds()
		var want: Rect2 = expected[frame]["bounds"]
		if not _close_rect(bounds, want):
			_fail("AnimationPlayer at frame %d: pose bounds %s, vchar pose gives %s" % [frame, bounds, want])
	print("AnimationPlayer: the cel shown matches vchar pose at frames %s of %s." % [order, ACTION])
	node.queue_free()


# Parses `vchar pose <file> <action> <frame> --vertices` (as check_mesh.gd) and a last line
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
