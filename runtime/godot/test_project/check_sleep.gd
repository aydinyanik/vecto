# GAME-061: headless check of the runtime's sleep check through the node. A character that
# plays at speed 0 poses every frame (GAME-052's pose counter and the runtime's work counters
# agree) but writes no new output and uploads no buffer; it still answers queries and hit tests
# from the drawn pose; flipping it, changing its mode and moving its time draw it again.
#
# Run by check_godot.py after it generated characters/ and imported the project:
#
#   godot --headless --path runtime/godot/test_project --script res://check_sleep.gd
extends SceneTree

const NAMES := ["live_arm", "corrected_arm", "hero"]
const HELD_FRAMES := 10

var _failures := 0
var _frames := 0
var _nodes := {}
var _marks := {}


func _fail(message: String) -> void:
	printerr("check_sleep: " + message)
	_failures += 1


func _initialize() -> void:
	for name in NAMES:
		var data = load("res://characters/%s.vchar" % name)
		if data == null or not data.is_valid():
			_fail("characters/%s.vchar did not load" % name)
			continue
		var node = ClassDB.instantiate("VectoCharacter")
		node.character = data
		root.add_child(node)
		node.set_action(data.get_action_names()[0])
		_nodes[name] = node


func _process(_delta: float) -> bool:
	_frames += 1
	if _frames == 3:
		# Drawn: now hold every node on one time while it keeps playing (speed 0).
		for name in _nodes:
			var node = _nodes[name]
			node.set_time(0.1)
			node.speed = 0.0
			node.play()
		return false
	if _frames == 4:
		for name in _nodes:
			var node = _nodes[name]
			var bounds: Rect2 = node.get_pose_bounds()
			_marks[name] = [node.get_debug_work(), node.get_debug_pose_count(), bounds, _hits(node, bounds)]
		return false
	if _frames < 4 + HELD_FRAMES:
		return false
	for name in _nodes:
		_check(name, _nodes[name])
	if _failures == 0:
		print("VectoCharacter sleep check passed: held poses upload nothing, queries answer, flip and mode redraw.")
		quit(0)
	else:
		quit(1)
	return true


# Hit tests at a 5 x 5 grid inside `bounds` (node space); `mirror` walks each row from the
# right, so a horizontally flipped character is probed at the mirrored points in the same order.
func _hits(node, bounds: Rect2, mirror := false) -> Array:
	var result := []
	for row in 5:
		for column in 5:
			var share_x := (column + 0.5) / 5.0
			if mirror:
				share_x = 1.0 - share_x
			var point := bounds.position + Vector2(bounds.size.x * share_x, bounds.size.y * (row + 0.5) / 5.0)
			result.append(node.hit_test(point))
	return result


func _check(name: String, node) -> void:
	var first: Dictionary = _marks[name][0]
	var held: Dictionary = node.get_debug_work()
	var counted: int = node.get_debug_pose_count() - _marks[name][1]
	if counted < HELD_FRAMES - 1:
		_fail("%s: a playing character posed %d times in %d frames" % [name, counted, HELD_FRAMES])
	if counted != held["poses"] - first["poses"]:
		_fail("%s: pose counter %d and work counter %d disagree" % [name, counted, held["poses"] - first["poses"]])
	if held["outputs"] != first["outputs"] or held["uploads"] != first["uploads"]:
		_fail("%s: held poses wrote output or uploaded (%s -> %s)" % [name, first, held])
	if held["mesh_solves"] != first["mesh_solves"] or held["meshes"] != first["meshes"]:
		_fail("%s: held poses solved or deformed meshes (%s -> %s)" % [name, first, held])
	var bounds: Rect2 = _marks[name][2]
	if node.get_pose_bounds() != bounds:
		_fail("%s: the held pose's bounds changed" % name)
	# Hit tests answer from the drawn pose: the same answers as before the held frames, and at
	# least one probe hits a slot.
	var hits: Array = _hits(node, bounds)
	if str(hits) != str(_marks[name][3]):
		_fail("%s: hit tests changed while the pose was held (%s -> %s)" % [name, _marks[name][3], hits])
	var hit_any := false
	for hit in hits:
		hit_any = hit_any or not hit.is_empty()
	if not hit_any:
		_fail("%s: no probe of the held pose hits a slot" % name)
	# Flip: the same pose, drawn again; hit tests mirror about the node's origin.
	node.flip_h = true
	var flipped: Dictionary = node.get_debug_work()
	if flipped["uploads"] != held["uploads"] + 1:
		_fail("%s: flipping a sleeping character did not redraw it (%s -> %s)" % [name, held, flipped])
	var mirrored := Rect2(Vector2(-bounds.end.x, bounds.position.y), bounds.size)
	var flipped_hits: Array = _hits(node, mirrored, true)
	if str(flipped_hits) != str(hits):
		_fail("%s: the flipped hit tests do not mirror the drawn pose (%s, %s)" % [name, hits, flipped_hits])
	node.flip_h = false
	# Mode: another deformation mode draws again.
	var before_mode: Dictionary = node.get_debug_work()
	node.deformation = 3
	if node.get_debug_work()["uploads"] <= before_mode["uploads"]:
		_fail("%s: changing the mode did not redraw" % name)
	node.deformation = 0
	# A new time poses and uploads again.
	var before_time: Dictionary = node.get_debug_work()
	node.set_time(0.15)
	var moved: Dictionary = node.get_debug_work()
	if moved["outputs"] <= before_time["outputs"] or moved["uploads"] <= before_time["uploads"]:
		_fail("%s: a new time did not draw (%s -> %s)" % [name, before_time, moved])
