# Technical demo with placeholder characters: a Live Mesh hero whose reaching arm follows a
# moving point by IK, a crowd drawn with corrections and a level of detail by distance, and
# walkers whose footstep events drive a counter. When the scene ends it prints frame times.
#
# The characters are samples of the runtime's test suite standing in for real artwork:
# live_arm (Live Mesh) is the hero's body, ik_arm its reaching arm, both_arm (Live Mesh and
# corrections) the crowd, cutout_minimal (footstep events) the walkers.
extends Node2D

const CROWD_CHARACTER := preload("res://characters/both_arm.vchar")
const WALKER_CHARACTER := preload("res://characters/cutout_minimal.vchar")
const CROWD_COLUMNS := 8
const CROWD_ROWS := 6
const WALKERS := 4

var elapsed := 0.0
var footsteps := 0
var frame_start := 0
var frame_times: Array[float] = []


func _ready() -> void:
	# Frame clock: the tree's process_frame signal comes before any node processes, and
	# this node processes after every other one, so the span covers all characters.
	process_priority = 1000000
	get_tree().process_frame.connect(_on_frame_started)

	$Hero.play("poses", 0, 0.0)
	$Hero.set_track_loop(0, true)
	for row in CROWD_ROWS:
		for column in CROWD_COLUMNS:
			var member := VectoCharacter.new()
			member.character = CROWD_CHARACTER
			member.deformation = VectoCharacter.DEFORMATION_CORRECTIONS
			member.position = Vector2(80 + column * 115, 330 + row * 40)
			member.scale = Vector2(0.4, 0.4)
			$Crowd.add_child(member)
			member.play("sweep", 0, 0.0)
			member.set_track_loop(0, true)
			member.set_track_time_scale(0, 0.8 + 0.05 * column)
	for index in WALKERS:
		var walker := VectoCharacter.new()
		walker.character = WALKER_CHARACTER
		# This sample's root sits at (100, 200) in character space; the offset centres it.
		walker.position = Vector2(120 + index * 220, 520) - Vector2(108, 171)
		$Walkers.add_child(walker)
		walker.event.connect(_on_walker_event)
		walker.play("walk")


func _on_frame_started() -> void:
	frame_start = Time.get_ticks_usec()


func _process(delta: float) -> void:
	elapsed += delta

	# The point the hero reaches for, and the IK target that follows it.
	$Goal.position = Vector2(600, 290) + Vector2(cos(elapsed * 1.5), sin(elapsed * 3.0)) * 50.0
	$Hero/ReachArm.set_target("hand_ik", $Hero/ReachArm.to_local($Goal.global_position))

	# Level of detail: the crowd poses less often the farther it is from the hero.
	for member in $Crowd.get_children():
		var distance: float = member.global_position.distance_to($Hero.global_position)
		var interval := 1 if distance < 250.0 else (2 if distance < 450.0 else 4)
		if member.update_interval != interval:
			member.update_interval = interval

	if frame_start > 0:
		frame_times.append((Time.get_ticks_usec() - frame_start) / 1000.0)


func _on_walker_event(event_name: String, _integer: int, _number: float, _text: String) -> void:
	if event_name == "footstep":
		footsteps += 1
		$Score.text = "Footsteps: %d" % footsteps


func _exit_tree() -> void:
	# The first frame also loads and factors the Live Mesh; report it apart.
	if frame_times.size() < 2:
		return
	var first: float = frame_times[0]
	var rest := frame_times.slice(1)
	rest.sort()
	var total := 0.0
	for value in rest:
		total += value
	var poses := 0
	for node in find_children("*", "VectoCharacter", true, false):
		poses += node.get_debug_pose_count()
	print("Demo: %d frames, %d characters, %d poses, %d footsteps." % [
		frame_times.size(), 2 + CROWD_COLUMNS * CROWD_ROWS + WALKERS, poses, footsteps])
	print("Demo frame time (all nodes' processing): first %.3f ms, then mean %.3f ms, 95th percentile %.3f ms, largest %.3f ms." % [
		first, total / rest.size(), rest[int(rest.size() * 0.95)], rest[rest.size() - 1]])
