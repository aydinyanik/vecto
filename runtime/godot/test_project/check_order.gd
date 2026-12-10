# GAME-012: headless check of a keyed In Front in a Live Mesh character (the Vecto export
# runtime/samples/fold_arm.*: one rectangle bound with the Mesh method to a two-Bone arm
# whose Forearm folds back and has its In Front keyed at −40, 10 and 60).
#
# Run by check_godot.py after it generated characters/fold_arm.vchar, the atlas page and
# expected_order_<frame>.txt (`vchar pose fold_arm.vchar fold <frame> --indices` and a last
# line "rate <frames per second>") for frames 0 to 3, and imported the project:
#
#   godot --headless --path runtime/godot/test_project --script res://check_order.gd
#
# At each frame it sets the node's time and reads the mesh item's index buffer back from the
# RenderingServer (get_mesh_draw_indices): it must equal vchar's triangle order exactly, and
# the keyed depths must give different orders, so the binding really rewrote its index
# buffer. Then an AnimationPlayer drives the character through its animation library (the
# runtime mixer's driven mode, which blends In Front) and the same orders must come back.
# Exits 0 when every check passes.
extends SceneTree

const FRAMES := [0, 1, 2, 3, 1, 0]
const SLOT := "Arm Art"

var _failures := 0
var _frames := 0
var _player
var _frame_rate := 30.0


func _initialize() -> void:
	_player = ClassDB.instantiate("VectoCharacter")
	_player.character = load("res://characters/fold_arm.vchar")
	root.add_child(_player)
	_player.set_action("fold")


func _process(_delta: float) -> bool:
	_frames += 1
	if _frames < 2:
		return false
	var seen := {}
	for frame in FRAMES:
		var expected := _read_expected("res://characters/expected_order_%d.txt" % frame)
		if expected.is_empty():
			_fail("expected_order_%d.txt is missing or has no order for %s" % [frame, SLOT])
			continue
		_player.set_time(float(frame) / _frame_rate)
		var got: PackedInt32Array = _player.get_mesh_draw_indices(SLOT)
		if got != expected:
			_fail("frame %d: the mesh item draws %d indices in another order than vchar pose (%d)"
				% [frame, got.size(), expected.size()])
		seen[frame] = got
	if _failures == 0 and (seen[1] == seen[3] or seen[0] == seen[1]):
		_fail("the keyed In Front values did not change the index buffer")
	_check_animation_player()
	if _failures == 0:
		print("VectoCharacter order check passed: the fold_arm index buffer follows the keyed In Front.")
		quit(0)
	else:
		quit(1)
	return true


# GAME-012 with GAME-051: an AnimationPlayer driving the character through its animation
# library (the mixer's driven mode) draws the same index buffer as vchar at every frame.
func _check_animation_player() -> void:
	var data = load("res://characters/fold_arm.vchar")
	var node = ClassDB.instantiate("VectoCharacter")
	node.character = data
	root.add_child(node)
	var player := AnimationPlayer.new()
	player.callback_mode_process = AnimationMixer.ANIMATION_CALLBACK_MODE_PROCESS_MANUAL
	node.add_child(player)
	player.add_animation_library("", data.get_animation_library())
	if not player.has_animation("fold"):
		_fail("the animation library has no fold")
		node.queue_free()
		return
	player.play("fold")
	player.advance(0.0)
	var seen := {}
	for frame in FRAMES:
		var expected := _read_expected("res://characters/expected_order_%d.txt" % frame)
		player.seek(float(frame) / _frame_rate, true)
		var got: PackedInt32Array = node.get_mesh_draw_indices(SLOT)
		if got != expected:
			_fail("AnimationPlayer at frame %d: the mesh item draws another order than vchar pose" % frame)
		seen[frame] = got
	if _failures == 0 and seen[1] == seen[3]:
		_fail("AnimationPlayer: the keyed In Front values did not change the index buffer")
	if _failures == 0:
		print("AnimationPlayer: the index buffer matches vchar pose at frames %s of fold." % [FRAMES])
	node.queue_free()


# The "indices <slot> i0 i1 ..." line of `vchar pose ... --indices` for SLOT, and the last
# line "rate <frames per second>" added by check_godot.py.
func _read_expected(path: String) -> PackedInt32Array:
	var file := FileAccess.open(path, FileAccess.READ)
	var out := PackedInt32Array()
	if file == null:
		return out
	while not file.eof_reached():
		var line := file.get_line()
		if line.begins_with("rate "):
			_frame_rate = line.substr(5).to_float()
		elif line.begins_with("indices " + SLOT + " "):
			for token in line.substr(("indices " + SLOT + " ").length()).split(" ", false):
				out.append(token.to_int())
	return out


func _fail(message: String) -> void:
	_failures += 1
	printerr("FAILED: " + message)
