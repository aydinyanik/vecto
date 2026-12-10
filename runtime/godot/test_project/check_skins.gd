# GAME-032: headless check of skins (runtime/samples/skins_minimal.vchar.json: a "hat" slot with
# the drawings Cap, Helmet and Crown and a "weapon" slot with Sword and Axe; the skins knight
# (the setup skin: Helmet, Sword) and farmer (Cap, Axe); the Action "change" keys Active Skin).
#
# Run by check_godot.py after it generated characters/skins.vchar and its atlas page and imported
# the project:
#
#   godot --headless --path runtime/godot/test_project --script res://check_skins.gd
#
# It checks the skin names, the setup skin, set_skin, a combined skin (add_skin), no skin,
# set_attachment and set_slot_color through the pose bounds, and that the Action's Active Skin
# key shows farmer. Exits 0 when every check passes.
extends SceneTree

const TOLERANCE := 1e-4

var _failures := 0


func _initialize() -> void:
	var data = load("res://characters/skins.vchar")
	if data == null or data.get_class() != "VectoCharacterData" or not data.is_valid():
		_fail("skins.vchar did not load as a valid VectoCharacterData")
		quit(1)
		return
	var node = ClassDB.instantiate("VectoCharacter")
	node.character = data
	root.add_child(node)

	if node.get_skin_names() != PackedStringArray(["knight", "farmer"]):
		_fail("skin names %s, expected knight and farmer" % [node.get_skin_names()])
	if node.get_skins() != PackedStringArray(["knight"]):
		_fail("the node starts with %s, expected the setup skin knight" % [node.get_skins()])
	# knight: Helmet (8 wide at x 0) and Sword (8 wide at x 2); farmer: Cap and Axe (at x -2).
	var knight: Rect2 = node.get_pose_bounds()
	_expect(knight.size.x, 10.0, "knight width")
	if not node.set_skin("farmer"):
		_fail("set_skin(farmer) failed")
	var farmer: Rect2 = node.get_pose_bounds()
	_expect(farmer.size.x, 10.0, "farmer width")
	_expect(knight.position.x - farmer.position.x, 2.0, "knight and farmer offset")
	# A combined skin: knight over farmer shows knight's drawings in both slots.
	if not node.add_skin("knight") or node.get_skins() != PackedStringArray(["farmer", "knight"]):
		_fail("add_skin(knight) did not combine the skins: %s" % [node.get_skins()])
	_expect(node.get_pose_bounds().position.x, knight.position.x, "combined skin left edge")
	# No skin: the weapon shows nothing, the hat its setup Cap.
	node.set_skin("")
	var none: Rect2 = node.get_pose_bounds()
	_expect(none.size.x, 8.0, "no skin width")
	# The Crown sits 4 lower than the Cap.
	if not node.set_attachment("hat", "Crown"):
		_fail("set_attachment(hat, Crown) failed")
	_expect(node.get_pose_bounds().size.y, none.size.y, "Crown height")
	if is_equal_approx(node.get_pose_bounds().position.y, none.position.y):
		_fail("set_attachment(hat, Crown) did not move the hat")
	if node.set_attachment("hat", "Axe"):
		_fail("set_attachment accepted a drawing of another slot")
	node.clear_attachment("hat")
	if not node.set_slot_color("hat", Color(1, 0, 0, 0.5)):
		_fail("set_slot_color(hat) failed")
	if node.set_slot_color("cape", Color.WHITE):
		_fail("set_slot_color accepted an unknown slot")
	node.clear_slot_color("hat")
	node.reset_skins()
	if node.get_skins() != PackedStringArray(["knight"]):
		_fail("reset_skins did not return to knight")
	# The Action "change" keys farmer at frame 0, over the node's knight.
	node.action = "change"
	node.time = 0.1  # frame 0.4 at 4 frames per second
	_expect(node.get_pose_bounds().position.x, farmer.position.x, "Active Skin key left edge")
	node.queue_free()
	if _failures == 0:
		print("VectoCharacter skins check passed: setup, chosen, combined and no skin, set_attachment, slot color and the Active Skin key.")
		quit(0)
	else:
		quit(1)


func _expect(got: float, want: float, what: String) -> void:
	if absf(got - want) > TOLERANCE:
		_fail("%s is %f, expected %f" % [what, got, want])


func _fail(message: String) -> void:
	_failures += 1
	push_error(message)
	printerr("FAILED: ", message)
