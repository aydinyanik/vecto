# GAME-044: headless check of atlas Sizes and straight alpha (the Vecto exports
# runtime/samples/atlas_sizes.*, written with Sizes 1x and 2x, and straight_alpha.*, written
# with Alpha Straight; runtime/spec/format.md section 21).
#
# Run by check_godot.py after it generated characters/atlas_sizes.vchar, straight_alpha.vchar
# and their pages and imported the project:
#
#   godot --headless --path runtime/godot/test_project --script res://check_atlas.gd
#
# The importer imports the pages of both Sizes; the node lists the Sizes, draws the main Size by
# default and the Size its atlas_size property picks (nearest by factors of two, a tie takes the
# larger); the 2x page is twice the 1x page. The straight-alpha character draws. Exits 0 when
# every check passes.
extends SceneTree

const FRAMES_TO_PLAY := 3

var _failures := 0
var _frames := 0
var _sizes
var _straight


func _initialize() -> void:
	var data = load("res://characters/atlas_sizes.vchar")
	var straight = load("res://characters/straight_alpha.vchar")
	if data == null or straight == null:
		_fail("the samples did not load")
		quit(1)
		return
	var pages: Array = data.get_pages()
	if pages.size() != 2:
		_fail("atlas_sizes has %d page textures; expected the 1x and the 2x page" % pages.size())
	elif pages[0] == null or pages[1] == null:
		_fail("a page of atlas_sizes did not import")
	elif pages[1].get_width() != pages[0].get_width() * 2 or pages[1].get_height() != pages[0].get_height() * 2:
		_fail("the 2x page is not twice the 1x page")
	_sizes = ClassDB.instantiate("VectoCharacter")
	_sizes.character = data
	root.add_child(_sizes)
	_straight = ClassDB.instantiate("VectoCharacter")
	_straight.character = straight
	root.add_child(_straight)


func _process(_delta: float) -> bool:
	_frames += 1
	if _frames < FRAMES_TO_PLAY:
		return false
	if _sizes.get_atlas_sizes() != PackedFloat64Array([1.0, 2.0]):
		_fail("atlas_sizes lists the Sizes %s; expected [1, 2]" % str(_sizes.get_atlas_sizes()))
	if _sizes.atlas_size != 1.0 or _sizes.get_drawn_atlas_size() != 0:
		_fail("by default the node draws the main Size")
	for case in [[2.0, 1], [0.5, 0], [1.5, 1], [1.2, 0], [4.0, 1], [1.0, 0]]:
		_sizes.atlas_size = case[0]
		if _sizes.get_drawn_atlas_size() != case[1]:
			_fail("atlas_size %s draws Size %d; expected %d" % [str(case[0]), _sizes.get_drawn_atlas_size(), case[1]])
	if _sizes.get_pose_bounds().size.x <= 0.0:
		_fail("atlas_sizes draws nothing")
	if _straight.get_pose_bounds().size.x <= 0.0:
		_fail("straight_alpha draws nothing")
	if _failures == 0:
		print("VectoCharacter atlas check passed: both Sizes import, atlas_size picks the drawn Size, straight alpha draws.")
	quit(0 if _failures == 0 else 1)
	return true


func _fail(message: String) -> void:
	_failures += 1
	push_error(message)
	printerr("FAILED: ", message)
