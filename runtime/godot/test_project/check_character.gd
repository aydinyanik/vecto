# Headless check of the imported sample character against the runtime's own tool.
#
# Run by check_godot.py after it generated characters/ (hero.vchar, hero.vchar.json,
# the atlas page and expected_walk_12.txt, the output of
# `vchar pose hero.vchar walk 12 --vertices`) and imported the project:
#
#   godot --headless --path runtime/godot/test_project --script res://check_character.gd
#
# For the imported .vchar (and the .vchar.json where this build reads JSON) it compares,
# at frame 12 of "walk", the node's pose bounds and every character node's world
# transform with the expected values. It then runs character.tscn and checks that
# play() advances the action. Exits 0 when every check passes.
extends SceneTree

const TOLERANCE := 1e-4
const FRAME_RATE := 24.0
const FRAME := 12.0
const FRAMES_TO_PLAY := 10

var _failures := 0
var _frames := 0
var _scene_hero
var _start_transform: Transform2D


func _initialize() -> void:
	var expected := _read_expected("res://characters/expected_walk_12.txt")
	if expected.is_empty():
		_fail("expected_walk_12.txt is missing or empty")
		quit(1)
		return
	_check_resource("res://characters/hero.vchar", expected)
	# GAME-030: the mixer.
	_check_mixer("res://characters/hero.vchar")
	# GAME-031: events.
	_check_events("res://characters/hero.vchar")
	if ResourceLoader.get_recognized_extensions_for_type("VectoCharacterData").has("json"):
		_check_resource("res://characters/hero.vchar.json", expected)
	else:
		print("This build reads no .vchar.json; JSON check skipped.")

	var scene: PackedScene = load("res://character.tscn")
	if scene == null:
		_fail("character.tscn did not load")
		quit(1)
		return
	var main := scene.instantiate()
	root.add_child(main)
	_scene_hero = main.get_node("Hero")
	_start_transform = _scene_hero.get_character_node_transform("root")


func _process(_delta: float) -> bool:
	_frames += 1
	if _frames < FRAMES_TO_PLAY:
		return false
	# The scene's _ready (play()) runs once the tree starts, after _initialize.
	if not _scene_hero.is_playing():
		_fail("character.tscn: play() in _ready did not start the action")
	if _scene_hero.get_time() <= 0.0:
		_fail("playing: time did not advance (%f)" % _scene_hero.get_time())
	var now: Transform2D = _scene_hero.get_character_node_transform("root")
	if now.origin.is_equal_approx(_start_transform.origin):
		_fail("playing: the root node did not move")
	if _failures == 0:
		print("VectoCharacter check passed: imported character matches vchar pose and plays.")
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
	if not data.get_action_names().has("walk"):
		_fail("%s has no walk action" % path)
	var pages: Array = data.get_pages()
	if pages.size() != 1 or pages[0] == null:
		_fail("%s: atlas page texture missing" % path)

	var node = ClassDB.instantiate("VectoCharacter")
	node.character = data
	root.add_child(node)
	node.play("walk")
	node.stop()
	node.action = "walk"
	node.time = FRAME / FRAME_RATE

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
	print("%s: bounds %s and %d node transforms match vchar pose at frame %d of walk."
		% [path, bounds, transforms.size(), int(FRAME)])
	node.queue_free()


# GAME-030: the mixer on the imported character, stepped with advance() so the values are
# exact (runtime/spec/format.md section 12). walk: 24 fps, root x 100 + 2 per frame, body
# -90 to -80 over frames 0 to 12; idle: 12 fps, 1 s, body -90 then -85 from frame 6.
func _check_mixer(path: String) -> void:
	var node = ClassDB.instantiate("VectoCharacter")
	node.character = load(path)
	root.add_child(node)
	node.play("walk")
	node.stop()
	# A crossfade from walk (carried into track 0) to idle over 0.5 s, half way through:
	# walk frame 6 (body -85, root 112) and idle frame 3 (body -90, root at rest 100).
	node.play("idle", 0, 0.5)
	node.advance(0.25)
	_expect_mixed(node, "crossfade", -87.5, 106.0)
	if node.action != "idle":
		_fail("mixer: action reports %s, not idle" % node.action)
	# A queued action starts when idle (1 s, one-shot) ends, carrying the time past the end.
	node.play("idle", 0, 0.0)
	if not node.queue("walk", 0, 0.0):
		_fail("mixer: queue(walk) was refused")
	node.advance(1.1)
	if node.get_track_action(0) != "walk" or absf(node.get_track_time(0) - 0.1) > 1e-6:
		_fail("mixer: queued walk shows %s at %f" % [node.get_track_action(0), node.get_track_time(0)])
	# An additive track: walk at frame 12 adds +10 to the body and +24 to the root over
	# idle at frame 6 (-85).
	node.play("idle", 0, 0.0)
	node.play("walk", 1, 0.0)
	node.set_track_additive(1, true)
	node.advance(0.5)
	_expect_mixed(node, "additive", -75.0, 124.0)
	node.set_track_weight(1, 0.5)
	_expect_mixed(node, "additive at weight 0.5", -80.0, 112.0)
	# stop() returns to single-action playback with track 0's action.
	node.stop()
	if node.is_playing() or node.action != "idle" or node.time != 0.0:
		_fail("mixer: stop() left %s at %f, playing %s" % [node.action, node.time, node.is_playing()])
	print("%s: mixer crossfade, queue and additive track match the expected values." % path)
	node.queue_free()


# GAME-031: the event signal (runtime/spec/format.md section 13), stepped with advance().
# walk has "footstep" keys at frame 0 (integer 0, number 1, text "left") and frame 12
# (integer 1, text "right").
var _events: Array = []


func _on_event(name: String, integer: int, number: float, text: String) -> void:
	_events.append([name, integer, number, text])


func _check_events(path: String) -> void:
	var node = ClassDB.instantiate("VectoCharacter")
	node.character = load(path)
	root.add_child(node)
	node.event.connect(_on_event)
	var left := ["footstep", 0, 1.0, "left"]
	var right := ["footstep", 1, 1.0, "right"]
	# Single action over the loop point: frames 0 to 30 pass 0, 12 and 24 (frame 0 again).
	node.action = "walk"
	node.time = 0.0
	node.advance(1.25)
	_expect_events("loop", [left, right, left])
	# A seek fires nothing.
	node.time = 0.6
	_expect_events("seek", [])
	# A crossfade from walk at frame 6 to walk from its start over 1 s, 0.375 s in: the
	# outgoing side passes frame 12 at weight 0.684, the incoming side frame 0 at 0.316.
	# Threshold 0 fires both, oldest first; the default 0.5 only the side showing more.
	for threshold in [0.0, 0.5]:
		node.stop()
		node.action = "walk"
		node.time = 0.25
		node.set_event_threshold(threshold)
		node.play("walk", 0, 1.0)
		node.advance(0.375)
		_expect_events("crossfade at threshold %s" % threshold, [right, left] if threshold == 0.0 else [right])
	if node.get_event_threshold() != 0.5:
		_fail("events: threshold reads %f, not 0.5" % node.get_event_threshold())
	print("%s: events fire once per pass over a loop and from both sides of a crossfade." % path)
	node.queue_free()


func _expect_events(what: String, expected: Array) -> void:
	if _events.size() != expected.size():
		_fail("events, %s: %d fired %s, expected %d %s" % [what, _events.size(), _events, expected.size(), expected])
	else:
		for index in expected.size():
			var got: Array = _events[index]
			var want: Array = expected[index]
			if got[0] != want[0] or got[1] != want[1] or not _close(got[2], want[2]) or got[3] != want[3]:
				_fail("events, %s: event %d is %s, expected %s" % [what, index, got, want])
	_events.clear()


func _expect_mixed(node, what: String, body_degrees: float, root_x: float) -> void:
	var body: Transform2D = node.get_character_node_transform("body")
	var root_node: Transform2D = node.get_character_node_transform("root")
	if not _close(rad_to_deg(body.get_rotation()), body_degrees) or not _close(root_node.origin.x, root_x):
		_fail("mixer %s: body %f degrees and root x %f, expected %f and %f"
			% [what, rad_to_deg(body.get_rotation()), root_node.origin.x, body_degrees, root_x])


# Parses `vchar pose <file> walk 12 --vertices`: node lines "name a b c d tx ty",
# vertex lines "  x y u v r g b a"; '#' and "draw" lines are headers.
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
