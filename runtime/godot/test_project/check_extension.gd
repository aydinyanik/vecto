# Headless load check for the Vecto Character extension.
#
#   godot --headless --path runtime/godot/test_project --import
#   godot --headless --path runtime/godot/test_project --script res://check_extension.gd
#
# Exits 0 when the VectoCharacter class is registered and a node runs for a few
# frames inside the main scene; exits 1 otherwise.
extends SceneTree

const FRAMES_TO_RUN := 10

var _frames := 0


func _initialize() -> void:
	if not ClassDB.class_exists("VectoCharacter"):
		printerr("VectoCharacter is not registered: the extension did not load.")
		quit(1)
		return
	if ClassDB.get_parent_class("VectoCharacter") != "Node2D":
		printerr("VectoCharacter does not derive from Node2D.")
		quit(1)
		return
	var scene: PackedScene = load("res://main.tscn")
	if scene == null:
		printerr("main.tscn did not load.")
		quit(1)
		return
	var main := scene.instantiate()
	root.add_child(main)
	if main.get_node_or_null("VectoCharacter") == null:
		printerr("The VectoCharacter node in main.tscn did not instantiate.")
		quit(1)


func _process(_delta: float) -> bool:
	_frames += 1
	if _frames >= FRAMES_TO_RUN:
		print("VectoCharacter extension loaded and ran %d frames." % _frames)
		quit(0)
	return false
