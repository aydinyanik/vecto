# Runs every example scene headless for some frames, then the demo.
#
#   godot --headless --path runtime/godot/examples --fixed-fps 60 --script res://run_examples.gd
#
# run_examples.py sets the project up first. A scene fails when it cannot be loaded, when a
# VectoCharacter in it has no valid character, or when one never posed (a character paused
# off screen is allowed not to pose). Script errors and missing nodes print ERROR lines,
# which run_examples.py treats as failures.
extends SceneTree

const FRAMES := 120
const DEMO_FRAMES := 600
const EXAMPLES := [
	"res://getting_started/getting_started.tscn",
	"res://playback/playback.tscn",
	"res://mixer/mixer.tscn",
	"res://animation_player/animation_player.tscn",
	"res://animation_tree/animation_tree.tscn",
	"res://events/events.tscn",
	"res://ik_target/ik_target.tscn",
	"res://secondary_motion/secondary_motion.tscn",
	"res://controls/controls.tscn",
	"res://bone_queries/bone_queries.tscn",
	"res://flip/flip.tscn",
	"res://deformation/deformation.tscn",
	"res://sequences/sequences.tscn",
	"res://in_front/in_front.tscn",
	"res://level_of_detail/level_of_detail.tscn",
	"res://bounds_and_points/bounds_and_points.tscn",  # GAME-034
]
const DEMO := "res://demo/demo.tscn"

var _failures := 0


func _initialize() -> void:
	for path in EXAMPLES:
		await _run_scene(path, FRAMES)
	await _run_scene(DEMO, DEMO_FRAMES)
	if _failures == 0:
		print("Examples passed: %d example scenes and the demo." % EXAMPLES.size())
		quit(0)
	else:
		quit(1)


func _run_scene(path: String, frames: int) -> void:
	var packed = load(path)
	if packed == null or not packed is PackedScene:
		_fail("%s did not load as a scene" % path)
		return
	var scene: Node = packed.instantiate()
	root.add_child(scene)
	for frame in frames:
		await process_frame
	var characters := scene.find_children("*", "VectoCharacter", true, false)
	if characters.is_empty():
		_fail("%s has no VectoCharacter" % path)
	var posed := 0
	for node in characters:
		if node.character == null or not node.character.is_valid():
			_fail("%s: %s has no valid character" % [path, node.name])
		elif node.get_debug_pose_count() > 0:
			posed += 1
		elif not node.pause_when_off_screen:
			_fail("%s: %s never posed" % [path, node.name])
	print("Example %s: %d frames, %d of %d characters posed." % [path.get_file(), frames, posed, characters.size()])
	scene.queue_free()
	await process_frame


func _fail(message: String) -> void:
	_failures += 1
	printerr("FAILED: " + message)
