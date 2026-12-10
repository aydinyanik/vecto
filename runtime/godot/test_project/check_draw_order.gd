# GAME-035: headless check of Draw Order (runtime/samples/draw_order_minimal.vchar.json: the
# slots body, sword and hand; the Action "swing" keys the sword's Draw Order to -1 from frame 10
# to 17, so it passes behind the body; the Action "behind" keys the arm Group (sword and hand)
# to -1, so both draw behind the body).
#
# Run by check_godot.py after it generated characters/draw_order.vchar and its atlas page and
# imported the project:
#
#   godot --headless --path runtime/godot/test_project --script res://check_draw_order.gd
#
# At each checked frame it sets the node's time and reads the order the slots' canvas items
# draw in (get_slot_draw_order): it must be the order runtime/spec/format.md section 24.2 gives.
# Exits 0 when every check passes.
extends SceneTree

const RATE := 24.0
const SWING := [
	[0, ["body", "sword", "hand"]],
	[12, ["sword", "body", "hand"]],
	[18, ["body", "sword", "hand"]],
]
const BEHIND := ["sword", "hand", "body"]

var _failures := 0
var _frames := 0
var _player


func _initialize() -> void:
	var data = load("res://characters/draw_order.vchar")
	if data == null or data.get_class() != "VectoCharacterData" or not data.is_valid():
		_fail("draw_order.vchar did not load as a valid VectoCharacterData")
		quit(1)
		return
	_player = ClassDB.instantiate("VectoCharacter")
	_player.character = data
	root.add_child(_player)
	_player.set_action("swing")


func _process(_delta: float) -> bool:
	_frames += 1
	if _frames < 2:
		return false
	for entry in SWING:
		_player.set_time(float(entry[0]) / RATE)
		_expect("swing frame %d" % entry[0], entry[1])
	_player.set_action("behind")
	_player.set_time(0.0)
	_expect("behind", BEHIND)
	if _failures == 0:
		print("VectoCharacter draw order check passed: the slots draw in their keyed Draw Order.")
		quit(0)
	else:
		quit(1)
	return true


func _expect(label: String, expected: Array) -> void:
	var got: PackedStringArray = _player.get_slot_draw_order()
	if got != PackedStringArray(expected):
		_fail("%s: the slots draw as %s, expected %s" % [label, got, expected])


func _fail(message: String) -> void:
	_failures += 1
	push_error("draw order check: " + message)
	printerr("draw order check: " + message)
