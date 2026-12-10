# GAME-061: assigning a VectoCharacter property, control, target, bone override or mixer track
# setting to the value it already has changes nothing: no extra pose, no clock restart, no
# upload. Each case runs two nodes side by side for FRAMES process frames; the second one gets
# every assignment, to its current value, every frame. Their pose counters (GAME-052) and
# runtime work counters (get_debug_work) must be equal at the end.
#
# Run by check_godot.py after it generated characters/ and imported the project:
#
#   godot --headless --path runtime/godot/test_project --fixed-fps 60 --script res://check_setters.gd
extends SceneTree

const FRAMES := 60

# name, character, setup ("plain", "target", "control", "interval", "rate", "mixer", "bone").
const CASES := [
	["springs", "spring_hair", "plain"],
	["target", "ik_arm", "target"],
	["control", "face_pose", "control"],
	["interval", "live_arm", "interval"],
	["rate", "cutout", "rate"],
	["mixer", "cutout", "mixer"],
	["bone", "arm", "bone"],
]

var _failures := 0
var _frames := 0
var _pairs := []


func _fail(message: String) -> void:
	printerr("check_setters: " + message)
	_failures += 1


func _initialize() -> void:
	for entry in CASES:
		var file: String = "hero" if entry[1] == "cutout" else entry[1]
		var data = load("res://characters/%s.vchar" % file)
		if data == null or not data.is_valid():
			_fail("characters/%s.vchar did not load" % file)
			continue
		var pair := []
		for copy in 2:
			var node = ClassDB.instantiate("VectoCharacter")
			node.character = data
			root.add_child(node)
			_setup(node, entry[2], data)
			pair.append(node)
		_pairs.append([entry, pair[0], pair[1]])


func _setup(node, setup: String, data) -> void:
	var action: String = data.get_action_names()[0]
	match setup:
		"interval":
			node.update_interval = 2
		"rate":
			node.update_rate = 10.0
	if setup == "mixer":
		node.play(action, 0, 0.2)
	else:
		node.play(action)
	match setup:
		"target":
			node.set_target(node.get_target_names()[0], Vector2(200, 100))
		"control":
			node.set_control(node.get_control_names()[0], 0.5)
		"bone":
			node.set_bone_rotation(node.get_bone_names()[0], 10.0, 1.0)


func _assign(node, setup: String) -> void:
	node.deformation = node.deformation
	node.flip_h = node.flip_h
	node.flip_v = node.flip_v
	node.pause_when_off_screen = node.pause_when_off_screen
	node.update_interval = node.update_interval
	node.update_rate = node.update_rate
	node.secondary_preroll = node.secondary_preroll
	node.world_gravity = node.world_gravity
	node.teleport_distance = node.teleport_distance
	node.speed = node.speed
	node.set_event_threshold(node.get_event_threshold())
	# GAME-050: the editor properties.
	node.playing = node.playing
	node.skin = node.skin
	node.default_mix_time = node.default_mix_time
	node.mix_count = node.mix_count
	node.animation_player = node.animation_player
	node.debug_bones = node.debug_bones
	node.debug_points = node.debug_points
	if setup == "mixer":
		node.set_track_weight(0, node.get_track_weight(0))
		node.set_track_time_scale(0, node.get_track_time_scale(0))
		node.set_track_additive(0, node.is_track_additive(0))
		node.set_default_mix_time(node.get_default_mix_time())
	else:
		# Outside the mixer: the action and time it already plays.
		node.action = node.action
		node.time = node.time
	match setup:
		"target":
			node.set_target(node.get_target_names()[0], Vector2(200, 100))
		"control":
			node.set_control(node.get_control_names()[0], 0.5)
		"bone":
			node.set_bone_rotation(node.get_bone_names()[0], 10.0, 1.0)


func _process(_delta: float) -> bool:
	_frames += 1
	for pair in _pairs:
		_assign(pair[2], pair[0][2])
	if _frames < FRAMES:
		return false
	for pair in _pairs:
		var plain = pair[1]
		var assigned = pair[2]
		var expected: Dictionary = plain.get_debug_work()
		var got: Dictionary = assigned.get_debug_work()
		if plain.get_debug_pose_count() != assigned.get_debug_pose_count() or str(expected) != str(got):
			_fail("%s: %d poses and %s without the assignments, %d poses and %s with them" % [
				pair[0][0], plain.get_debug_pose_count(), expected, assigned.get_debug_pose_count(), got])
	if _failures == 0:
		print("VectoCharacter setter check passed: %d cases, every unchanged assignment is free." % _pairs.size())
		quit(0)
	else:
		quit(1)
	return true
