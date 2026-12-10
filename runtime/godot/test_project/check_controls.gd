# GAME-022: headless check of a face whose control game code sets.
#
# Run by check_godot.py after it generated characters/face_pose.vchar (`vchar convert` of the
# sample runtime/samples/face_pose.vchar.json), its atlas page and expected_controls.json: for
# each listed value, the output of
# `vchar pose face_pose.vchar <action> 0 --control <control> <value>` (node lines "name a b c d tx ty").
#
#   godot --headless --path runtime/godot/test_project --script res://check_controls.gd
#
# The node calls set_control(control, value) and every character node's world transform must
# equal vchar's; the pose changes with the value. Exits 0 when every check passes.
extends SceneTree

const TOLERANCE := 1e-4

var _failures := 0


func _initialize() -> void:
	var text := FileAccess.get_file_as_string("res://characters/expected_controls.json")
	var expected = JSON.parse_string(text)
	if typeof(expected) != TYPE_DICTIONARY:
		_fail("expected_controls.json is missing or not JSON")
		quit(1)
		return
	var data = load("res://characters/face_pose.vchar")
	if data == null or not data.is_valid():
		_fail("face_pose.vchar did not load as a valid VectoCharacterData")
		quit(1)
		return
	var node = ClassDB.instantiate("VectoCharacter")
	node.character = data
	root.add_child(node)
	node.action = expected["action"]
	node.time = 0.0
	var control: String = expected["control"]
	if not node.get_control_names().has(control):
		_fail("get_control_names() does not list %s: %s" % [control, node.get_control_names()])
	var limits: Dictionary = node.get_control_range(control)
	if limits.get("kind", "") != "slider" or not is_equal_approx(limits["max"].x, expected["range"][1]):
		_fail("get_control_range(%s) is %s" % [control, limits])
	if node.set_control("no such control", 1.0):
		_fail("set_control accepted an unknown control")
	var shapes := []
	for pose in expected["poses"]:
		var value: float = pose["value"]
		if not node.set_control(control, value):
			_fail("set_control(%s, %s) returned false" % [control, value])
			continue
		if not is_equal_approx(node.get_control(control), value):
			_fail("get_control(%s) is %s after set_control(%s)" % [control, node.get_control(control), value])
		var transforms: Dictionary = pose["transforms"]
		var shape := []
		for name in transforms:
			var values: Array = transforms[name]
			var want := Transform2D(Vector2(values[0], values[1]), Vector2(values[2], values[3]),
				Vector2(values[4], values[5]))
			var got: Transform2D = node.get_character_node_transform(name)
			if not _close_transform(got, want):
				_fail("control %s: node %s world transform %s, vchar pose gives %s" % [value, name, got, want])
			shape.append(got)
		shapes.append(shape)
	if shapes.size() >= 2 and shapes[0] == shapes[shapes.size() - 1]:
		_fail("the pose did not change with the control")
	node.clear_controls()
	if _failures == 0:
		print("VectoCharacter control check passed: %d control values match vchar pose." % expected["poses"].size())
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
