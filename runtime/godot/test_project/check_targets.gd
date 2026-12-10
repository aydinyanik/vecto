# GAME-020: headless check of an IK arm whose target game code moves.
#
# Run by check_godot.py after it generated characters/ik_arm.vchar (`vchar convert` of the
# sample runtime/samples/ik_arm.vchar.json), its atlas page and expected_targets.json: for
# each listed position, the output of
# `vchar pose ik_arm.vchar <action> 0 --target <target> <x> <y>` (node lines "name a b c d tx ty").
#
#   godot --headless --path runtime/godot/test_project --script res://check_targets.gd
#
# The node calls set_target(target, position) and every character node's world transform
# must equal vchar's; the end Bone's tip moves with the target. Exits 0 when every check passes.
extends SceneTree

const TOLERANCE := 1e-4

var _failures := 0


func _initialize() -> void:
	var text := FileAccess.get_file_as_string("res://characters/expected_targets.json")
	var expected = JSON.parse_string(text)
	if typeof(expected) != TYPE_DICTIONARY:
		_fail("expected_targets.json is missing or not JSON")
		quit(1)
		return
	var data = load("res://characters/ik_arm.vchar")
	if data == null or not data.is_valid():
		_fail("ik_arm.vchar did not load as a valid VectoCharacterData")
		quit(1)
		return
	var node = ClassDB.instantiate("VectoCharacter")
	node.character = data
	root.add_child(node)
	node.action = expected["action"]
	node.time = 0.0
	var target: String = expected["target"]
	if not node.get_target_names().has(target):
		_fail("get_target_names() does not list %s: %s" % [target, node.get_target_names()])
	if node.set_target("no such node", Vector2.ZERO):
		_fail("set_target accepted an unknown node")
	var tips := []
	for pose in expected["poses"]:
		var position := Vector2(pose["x"], pose["y"])
		if not node.set_target(target, position):
			_fail("set_target(%s, %s) returned false" % [target, position])
			continue
		var transforms: Dictionary = pose["transforms"]
		for name in transforms:
			var values: Array = transforms[name]
			var want := Transform2D(Vector2(values[0], values[1]), Vector2(values[2], values[3]),
				Vector2(values[4], values[5]))
			var got: Transform2D = node.get_character_node_transform(name)
			if not _close_transform(got, want):
				_fail("target %s: node %s world transform %s, vchar pose gives %s" % [position, name, got, want])
		tips.append(node.get_character_node_transform(expected["end_bone"]).origin)
	if tips.size() >= 2 and tips[0].is_equal_approx(tips[1]):
		_fail("the arm did not move with its target")
	node.clear_targets()
	if _failures == 0:
		print("VectoCharacter target check passed: %d target positions match vchar pose." % expected["poses"].size())
	quit(0 if _failures == 0 else 1)


func _close(a: float, b: float) -> bool:
	return absf(a - b) <= TOLERANCE * maxf(1.0, absf(b))


func _close_vector(a: Vector2, b: Vector2) -> bool:
	return _close(a.x, b.x) and _close(a.y, b.y)


func _close_transform(a: Transform2D, b: Transform2D) -> bool:
	return _close_vector(a.x, b.x) and _close_vector(a.y, b.y) and _close_vector(a.origin, b.origin)


func _fail(message: String) -> void:
	_failures += 1
	printerr("FAILED: " + message)
