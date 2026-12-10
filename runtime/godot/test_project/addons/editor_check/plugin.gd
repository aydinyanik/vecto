# Test only: the GAME-050 editor check, run in a headless editor by check_godot.py.
#
# check_godot.py writes res://editor_check.tscn (a VectoCharacter with a child AnimationPlayer,
# Default Mix Time and a Mix Times row; one with a sibling AnimationPlayer; one whose player
# already has a global library), enables this plugin for one `--headless --editor` run and
# deletes the scene afterwards. The plugin opens the scene and checks
#
#   * the inspector: Godot's own editors in the designed order, with Action and the Mix Times
#     From / To as drop-downs, the rows inside Godot's array editor;
#   * the Preview: Preview Action and Playing play in the editor without touching action, time
#     or playing and without event signals; a one-shot stops and turns Preview Playing off;
#     Playing alone does not animate; changing the Action ends the Preview;
#   * the Animation Player: child and sibling players list the Actions, seeking one poses the
#     node, a player with its own global library keeps it and the node warns;
#   * saving: the .tscn has no preview_ value and no generated animation library, the Mix
#     Times rows are saved, and the library is back after the save;
#   * the bone colours a debug run uses equal the editor's default bone settings.
#
# Prints "EDITOR CHECK PASSED" and quits with 0, or quits with 1.
@tool
extends EditorPlugin

const SCENE := "res://editor_check.tscn"
const TIMEOUT_SECONDS := 10.0
# The bone style vecto_character_debug_draw.cpp uses outside the editor.
const BONE_DEFAULTS := {
	"editors/2d/bone_color1": Color(1.0, 1.0, 1.0, 0.7),
	"editors/2d/bone_color2": Color(0.6, 0.6, 0.6, 0.7),
	"editors/2d/bone_outline_color": Color(0.35, 0.35, 0.35, 0.5),
	"editors/2d/bone_width": 5.0,
}

var _failures := 0
var _events := 0


func _enter_tree() -> void:
	_run.call_deferred()


func _run() -> void:
	var file_system := EditorInterface.get_resource_filesystem()
	while file_system.is_scanning():
		await get_tree().process_frame
	EditorInterface.open_scene_from_path(SCENE)
	await _frames(5)
	var scene := EditorInterface.get_edited_scene_root()
	var hero = scene.get_node_or_null("Hero") if scene != null else null
	if hero == null or hero.character == null:
		_finish("editor_check.tscn did not open with its character")
		return
	hero.event.connect(func(_name, _integer, _number, _text): _events += 1)

	await _check_inspector(hero)
	await _check_preview(hero)
	await _check_players(scene)
	await _check_save(scene)
	_check_bone_defaults()
	_finish("")


func _check_inspector(hero) -> void:
	EditorInterface.edit_node(hero)
	await _frames(10)
	var order := []
	var editors := {}
	var in_array := {}
	for property in EditorInterface.get_inspector().find_children("*", "EditorProperty", true, false):
		var name: String = property.get_edited_property()
		order.append(name)
		editors[name] = property.get_class()
		in_array[name] = _inside(property, "EditorInspectorArray")
	var wanted := ["character", "action", "skin", "playing", "time", "speed", "deformation", "atlas_size",
			"animation_player", "preview_action", "preview_skin", "preview_time", "preview_playing",
			"default_mix_time", "mix_0/from", "mix_0/to", "mix_0/time", "debug_bones", "debug_bounds",
			"debug_meshes", "debug_clips", "debug_points", "secondary_preroll"]
	var last := -1
	for name in wanted:
		var at := order.find(name)
		if at < 0:
			_fail("inspector: no editor for %s (editors: %s)" % [name, order])
			return
		if at < last:
			_fail("inspector: %s is out of order: %s" % [name, order])
		last = at
	for name in ["action", "skin", "preview_action", "mix_0/from", "mix_0/to"]:
		if editors[name] != "EditorPropertyTextEnum":
			_fail("inspector: %s uses %s, not the drop-down" % [name, editors[name]])
	for name in ["mix_0/from", "mix_0/to", "mix_0/time"]:
		if not in_array[name]:
			_fail("inspector: %s is not inside Godot's array editor" % name)
	if in_array["default_mix_time"]:
		_fail("inspector: Default Mix Time sits inside the Mix Times array")
	print("Inspector: %d editors in order; Mix Times rows in %s." % [order.size(), "EditorInspectorArray"])


func _check_preview(hero) -> void:
	var node_name: String = hero.character.get_node_names()[0]
	var start: Transform2D = _pose(hero)
	hero.preview_action = "walk"
	hero.preview_playing = true
	if not await _until(func(): return hero.preview_time > 0.2):
		_fail("preview: Preview Time did not advance (%s)" % hero.preview_time)
	hero.preview_playing = false
	if _pose(hero).is_equal_approx(start):
		_fail("preview: the pose did not change while the Preview played (%s)" % node_name)
	if hero.action != "walk" or hero.time != 0.0 or hero.playing:
		_fail("preview: the starting state changed: %s at %s, playing %s" % [hero.action, hero.time, hero.playing])

	hero.preview_action = "idle"  # a one-shot
	var length: float = hero.character.get_animation_library().get_animation("idle").length
	hero.preview_time = length - 0.1
	hero.preview_playing = true
	if not await _until(func(): return not hero.preview_playing):
		_fail("preview: a one-shot did not turn Preview Playing off")
	elif not is_equal_approx(hero.preview_time, length):
		_fail("preview: a one-shot stopped at %s, not at its end %s" % [hero.preview_time, length])

	hero.action = "walk"  # the game's Action, picked again: the Preview ends
	if hero.preview_action != "" or hero.preview_playing or hero.preview_skin != "":
		_fail("preview: changing the Action did not end the Preview")
	if not _pose(hero).is_equal_approx(start):
		_fail("preview: after the Preview ended the node does not show the starting pose")

	hero.playing = true
	await _seconds(0.4)
	if hero.time != 0.0 or not _pose(hero).is_equal_approx(start):
		_fail("preview: Playing alone animated the node in the editor (time %s)" % hero.time)
	hero.playing = false
	if _events != 0:
		_fail("preview: %d event signals in the editor" % _events)
	print("Preview: plays and scrubs without changing the starting state; a one-shot stops at its end.")


func _check_players(scene) -> void:
	var hero = scene.get_node("Hero")
	var child: AnimationPlayer = scene.get_node("Hero/Player")
	var sibling = scene.get_node("Sibling")
	var sibling_player: AnimationPlayer = scene.get_node("SiblingPlayer")
	var taken = scene.get_node("Taken")
	var taken_player: AnimationPlayer = scene.get_node("TakenPlayer")
	if not child.has_animation("walk") or child.get_animation("walk").track_get_path(0) != NodePath(".:actions/walk/time"):
		_fail("players: the child AnimationPlayer has no walk with node path '.'")
	if not sibling_player.has_animation("walk") \
			or sibling_player.get_animation("walk").track_get_path(0) != NodePath("Sibling:actions/walk/time"):
		_fail("players: the sibling AnimationPlayer has no walk with node path 'Sibling'")
	var before: Transform2D = _pose(sibling)
	sibling_player.assigned_animation = "walk"
	sibling_player.seek(0.5, true)
	if _pose(sibling).is_equal_approx(before):
		_fail("players: seeking walk in the sibling AnimationPlayer did not pose the character")
	if taken_player.has_animation("walk"):
		_fail("players: a player's own global library was replaced")
	if not "Animation Player already has a global library." in taken._get_warnings_for_check():
		_fail("players: no configuration warning for the player with its own library")
	if hero.get("mix_0/from") != "walk" or not is_equal_approx(hero.default_mix_time, 0.1):
		_fail("players: the Mix Times row or Default Mix Time did not load")
	sibling_player.stop()
	await _frames(2)
	print("Animation Player: child and sibling list the Actions; seeking poses the node.")


func _check_save(scene) -> void:
	var error := EditorInterface.save_scene()
	if error != OK:
		_fail("save: save_scene returned %s" % error)
		return
	var text := FileAccess.get_file_as_string(SCENE)
	if "preview_" in text:
		_fail("save: the scene file holds a Preview value")
	if "actions/walk/time" in text:
		_fail("save: the scene file holds the generated animation library")
	if not "mix_0/from = \"walk\"" in text or not "animation_player = NodePath(\"Player\")" in text:
		_fail("save: the scene file lost the Mix Times row or Animation Player:\n" + text)
	var child: AnimationPlayer = scene.get_node("Hero/Player")
	if not child.has_animation("walk"):
		_fail("save: the library did not come back after saving")
	print("Save: no Preview value and no animation library in the file; the library is back.")


func _check_bone_defaults() -> void:
	var settings := EditorInterface.get_editor_settings()
	for name in BONE_DEFAULTS:
		var default_value = settings.property_get_revert(name)
		var expected = BONE_DEFAULTS[name]
		var same: bool = default_value.is_equal_approx(expected) if expected is Color \
				else is_equal_approx(float(default_value), expected)
		if not same:
			_fail("debug colours: %s defaults to %s in the editor, the debug run uses %s" % [name, default_value, expected])


func _pose(node) -> Transform2D:
	var total := Transform2D(Vector2.ZERO, Vector2.ZERO, Vector2.ZERO)
	for name in node.character.get_node_names():
		var transform: Transform2D = node.get_character_node_transform(name)
		total = Transform2D(total.x + transform.x, total.y + transform.y, total.origin + transform.origin)
	return total


func _inside(node: Node, type: String) -> bool:
	var parent := node.get_parent()
	while parent != null:
		if parent.get_class() == type:
			return true
		parent = parent.get_parent()
	return false


func _frames(count: int) -> void:
	for i in count:
		await get_tree().process_frame


func _seconds(seconds: float) -> void:
	await get_tree().create_timer(seconds).timeout


func _until(condition: Callable) -> bool:
	var started := Time.get_ticks_msec()
	while not condition.call():
		if Time.get_ticks_msec() - started > TIMEOUT_SECONDS * 1000.0:
			return false
		await get_tree().process_frame
	return true


func _fail(message: String) -> void:
	_failures += 1
	printerr("EDITOR CHECK FAILED: " + message)


func _finish(message: String) -> void:
	if not message.is_empty():
		_fail(message)
	if _failures == 0:
		print("EDITOR CHECK PASSED")
	get_tree().quit(0 if _failures == 0 else 1)
