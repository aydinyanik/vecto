# GAME-034: headless check of bounds, clips, attach points and VectoBoneFollower on
# runtime/samples/clip_points (a Body square on the root; a Glass square on the Visor node,
# clipped by the diamond "Visor Mask"; bounds "Hitbox" on the root and "Hand Box" on the Arm
# Bone; the attach point "Hand Tip" at the Arm's end; the Action "swing" turns the Arm from 0 to
# 90 degrees over frames 0 to 10).
#
# Run by check_godot.py after it generated characters/clip_points.vchar and its atlas page:
#
#   godot --headless --path runtime/godot/test_project --script res://check_clip.gd
#
# Every expected value comes from the sample's numbers (the runtime test
# runtime/tests/clip_tests.cpp checks the same ones). Exits 0 when every check passes.
extends SceneTree

const TOLERANCE := 1e-3

var _failures := 0
var _frames := 0
var _node
var _follower


func _initialize() -> void:
	var data = load("res://characters/clip_points.vchar")
	if data == null or not data.is_valid():
		_fail("clip_points.vchar did not load")
		quit(1)
		return
	_node = ClassDB.instantiate("VectoCharacter")
	_node.character = data
	root.add_child(_node)
	_check_names()
	_check_rest()
	_node.action = "swing"
	_node.time = 10.0 / 30.0
	_check_swung()
	# The follower rides the Hand Tip; it moves in its own process frames.
	_follower = ClassDB.instantiate("VectoBoneFollower")
	_follower.target = "Hand Tip"
	_node.add_child(_follower)


func _process(_delta: float) -> bool:
	_frames += 1
	if _frames < 3:
		return false
	_check_follower()
	if _failures == 0:
		print("VectoCharacter clip check passed: bounds, clips, attach points and the follower match the sample.")
		quit(0)
	else:
		quit(1)
	return true


func _check_names() -> void:
	if _node.get_bounds_names() != PackedStringArray(["Hitbox", "Hand Box"]):
		_fail("bounds names %s" % [_node.get_bounds_names()])
	if _node.get_clip_names() != PackedStringArray(["Visor Mask"]):
		_fail("clip names %s" % [_node.get_clip_names()])
	if _node.get_attach_point_names() != PackedStringArray(["Hand Tip"]):
		_fail("attach point names %s" % [_node.get_attach_point_names()])


# Setup pose: the Arm lies along +X from (0, 30); the Visor sits at (40, 0).
func _check_rest() -> void:
	if _node.hit_test_bounds(Vector2(0, 0)) != "Hitbox":
		_fail("the root's centre should hit Hitbox, got '%s'" % _node.hit_test_bounds(Vector2(0, 0)))
	if _node.hit_test_bounds(Vector2(40, 30)) != "Hand Box":
		_fail("(40, 30) should hit Hand Box at rest")
	if _node.hit_test_bounds(Vector2(100, 100)) != "":
		_fail("(100, 100) should hit nothing")
	var tip: Transform2D = _node.get_attach_point_transform("Hand Tip")
	if not tip.origin.is_equal_approx(Vector2(40, 30)):
		_fail("Hand Tip at rest is at %s, expected (40, 30)" % tip.origin)
	# The Glass square covers (24..56, -16..16) but draws only inside the diamond around (40, 0).
	if not _slots_hit(Vector2(55, 0)).has("Glass"):
		_fail("(55, 0) is inside the diamond: Glass should be hit")
	if _slots_hit(Vector2(55, 12)).has("Glass"):
		_fail("(55, 12) is outside the diamond: the clipped Glass must not be hit")
	var kinds := {}
	for hit in _node.hit_test_all(Vector2(0, 0)):
		kinds[hit["kind"]] = true
	if not kinds.has("drawn") or not kinds.has("bounds"):
		_fail("hit_test_all at the centre lists %s; it needs a drawn and a bounds entry" % [kinds.keys()])


# Frame 10: the Arm turned 90 degrees clockwise.
func _check_swung() -> void:
	var tip: Transform2D = _node.get_attach_point_transform("Hand Tip")
	if not tip.origin.is_equal_approx(Vector2(0, 70)) or absf(tip.get_rotation() - PI / 2) > TOLERANCE:
		_fail("Hand Tip at frame 10 is %s, expected (0, 70) turned 90 degrees" % tip)
	if not _node.is_point_in_bounds("Hand Box", Vector2(0, 70)):
		_fail("(0, 70) should be in Hand Box at frame 10")
	if _node.is_point_in_bounds("Hand Box", Vector2(40, 30)):
		_fail("(40, 30) should have left Hand Box at frame 10")
	var global_tip: Transform2D = _node.get_attach_point_transform("Hand Tip", 3)  # SPACE_GLOBAL
	if not global_tip.origin.is_equal_approx(_node.get_global_transform() * Vector2(0, 70)):
		_fail("the global attach point frame does not follow the node")


func _check_follower() -> void:
	var at: Vector2 = _follower.global_position
	var want: Vector2 = _node.get_global_transform() * Vector2(0, 70)
	if not at.is_equal_approx(want):
		_fail("the follower is at %s, expected %s" % [at, want])
	if absf(_follower.global_rotation - PI / 2) > TOLERANCE:
		_fail("the follower's rotation is %f, expected PI / 2" % _follower.global_rotation)
	_follower.follow_rotation = false
	_follower.rotation = 0.0
	_follower.update_follow()
	if absf(_follower.global_rotation) > TOLERANCE:
		_fail("with follow_rotation off the follower keeps its own rotation")


func _slots_hit(point: Vector2) -> Array:
	var slots := []
	for hit in _node.hit_test_all(point):
		if hit["kind"] == "drawn":
			slots.append(hit["slot"])
	return slots


func _fail(message: String) -> void:
	_failures += 1
	printerr("FAILED: " + message)
