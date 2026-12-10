# GAME-021: headless check of secondary motion (Spring Chain hair) when game code moves the
# character.
#
# Run by check_godot.py after it generated characters/spring_hair.vchar (`vchar convert` of
# the sample runtime/samples/spring_hair.vchar.json), its atlas page and
# expected_secondary.json: the output of `vchar pose spring_hair.vchar <action> 0`, a fresh
# instance, so the hair at rest after its Pre-roll (node lines "name a b c d tx ty").
#
#   godot --headless --path runtime/godot/test_project --script res://check_secondary.gd
#
# The node shows that pose after reset_secondary_motion(); moving the node makes the hair lag
# behind; standing still lets it settle again; a jump past teleport_distance and an explicit
# reset both start it at rest without a whip; world_gravity keeps the hair hanging toward the
# world's down when the character rotates. Exits 0 when every check passes.
extends SceneTree

const TOLERANCE := 1e-4
const STEP := 1.0 / 60.0

var _failures := 0
var _node
var _names := []


func _initialize() -> void:
	var expected = JSON.parse_string(FileAccess.get_file_as_string("res://characters/expected_secondary.json"))
	if typeof(expected) != TYPE_DICTIONARY:
		_fail("expected_secondary.json is missing or not JSON")
		quit(1)
		return
	var data = load("res://characters/spring_hair.vchar")
	if data == null or not data.is_valid():
		_fail("spring_hair.vchar did not load as a valid VectoCharacterData")
		quit(1)
		return
	_node = ClassDB.instantiate("VectoCharacter")
	_node.character = data
	root.add_child(_node)
	_node.action = expected["action"]
	_node.time = 0.0
	var rest: Dictionary = expected["transforms"]
	_names = rest.keys()
	var tip: String = expected["tip"]
	if not _node.has_secondary_motion():
		_fail("has_secondary_motion() is false for a character with Spring Chains")

	# At rest after a reset: vchar's fresh pose.
	_node.reset_secondary_motion()
	_compare(_pose(), rest, "after reset_secondary_motion()")

	# Moving the character: the hair lags behind.
	for frame in 20:
		_node.position.x += 12.0
		_node.advance_secondary_motion(STEP)
	var lagging := _pose()
	if _distance(lagging, rest, tip) < 1.0:
		_fail("moving the character did not swing the hair (tip moved %f)" % _distance(lagging, rest, tip))

	# Standing still, it settles back to its hanging pose.
	_node.secondary_preroll = 10.0
	_node.reset_secondary_motion()
	var settled := _pose()
	_node.secondary_preroll = -1.0
	for frame in 20:
		_node.position.x += 12.0
		_node.advance_secondary_motion(STEP)
	for frame in 600:
		_node.advance_secondary_motion(STEP)
	if _distance(_pose(), settled, tip) > 0.05:
		_fail("the hair did not settle after the move (tip %f from its hanging place)" % _distance(_pose(), settled, tip))

	# A jump past teleport_distance starts the hair at rest: no whip.
	_node.teleport_distance = 100.0
	_node.position.x += 1000.0
	_node.advance_secondary_motion(STEP)
	_compare(_pose(), rest, "after a jump past teleport_distance")
	_node.teleport_distance = 0.0

	# An explicit reset after a small move does the same.
	for frame in 5:
		_node.position.y += 15.0
		_node.advance_secondary_motion(STEP)
	if _distance(_pose(), rest, tip) < 0.5:
		_fail("a small move did not swing the hair")
	_node.reset_secondary_motion()
	_compare(_pose(), rest, "after a move and reset_secondary_motion()")

	# A rotated character: gravity turns with it, unless world_gravity is on.
	_node.secondary_preroll = 10.0
	_node.rotation_degrees = 90.0
	_node.reset_secondary_motion()
	_node.advance_secondary_motion(STEP)
	var turned := _pose()
	if _distance(turned, settled, tip) > 1e-3:
		_fail("in character space, gravity should turn with the character (tip %f off)" % _distance(turned, settled, tip))
	_node.world_gravity = true
	_node.reset_secondary_motion()
	_node.advance_secondary_motion(STEP)
	if _distance(_pose(), settled, tip) < 1.0:
		_fail("world_gravity did not change where the rotated hair hangs")
	_node.world_gravity = false
	_node.secondary_preroll = -1.0
	_node.rotation_degrees = 0.0

	if _failures == 0:
		print("VectoCharacter secondary motion check passed: reset, a moved character, a teleport and world gravity.")
	quit(0 if _failures == 0 else 1)


func _pose() -> Dictionary:
	var out := {}
	for name in _names:
		out[name] = _node.get_character_node_transform(name)
	return out


func _distance(a: Dictionary, b, tip: String) -> float:
	var want = b[tip]
	var origin: Vector2 = want.origin if typeof(want) == TYPE_TRANSFORM2D else Vector2(want[4], want[5])
	return a[tip].origin.distance_to(origin)


func _compare(got: Dictionary, want: Dictionary, label: String) -> void:
	for name in want:
		var values: Array = want[name]
		var expected := Transform2D(Vector2(values[0], values[1]), Vector2(values[2], values[3]),
			Vector2(values[4], values[5]))
		if not _close_transform(got[name], expected):
			_fail("%s: node %s world transform %s, vchar pose gives %s" % [label, name, got[name], expected])


func _close(a: float, b: float) -> bool:
	return absf(a - b) <= TOLERANCE * maxf(1.0, absf(b))


func _close_vector(a: Vector2, b: Vector2) -> bool:
	return _close(a.x, b.x) and _close(a.y, b.y)


func _close_transform(a: Transform2D, b: Transform2D) -> bool:
	return _close_vector(a.x, b.x) and _close_vector(a.y, b.y) and _close_vector(a.origin, b.origin)


func _fail(message: String) -> void:
	_failures += 1
	printerr("FAILED: " + message)
