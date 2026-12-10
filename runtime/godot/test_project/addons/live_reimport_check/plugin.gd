# Test only: the live reimport check, run in a headless editor by check_godot.py.
#
# It opens character.tscn, replaces characters/hero.vchar (and hero.vchar.json where this
# build reads JSON) with a variant whose root node sits 60 units lower, asks the editor's
# file system for changed sources (what the editor does when its window regains focus)
# and checks
# that the VectoCharacter nodes showing those files move with the new data, without
# reopening the scene. Prints "LIVE REIMPORT PASSED" and quits with 0, or quits with 1.
@tool
extends EditorPlugin

const SHIFT_Y := 60.0
const TIMEOUT_SECONDS := 30.0

var _reimported := false


func _enter_tree() -> void:
	_run.call_deferred()


func _run() -> void:
	var file_system := EditorInterface.get_resource_filesystem()
	file_system.resources_reimported.connect(func(_paths): _reimported = true)
	while file_system.is_scanning():
		await get_tree().process_frame

	EditorInterface.open_scene_from_path("res://character.tscn")
	for i in 5:
		await get_tree().process_frame
	var scene := EditorInterface.get_edited_scene_root()
	var hero = scene.get_node_or_null("Hero") if scene != null else null
	if hero == null or hero.character == null:
		_finish(false, "character.tscn did not open with its character")
		return
	var hero_before: Rect2 = hero.get_pose_bounds()

	var json_hero = null
	var json_before := Rect2()
	var reads_json := ResourceLoader.get_recognized_extensions_for_type("VectoCharacterData").has("json")
	if reads_json:
		json_hero = ClassDB.instantiate("VectoCharacter")
		json_hero.character = load("res://characters/hero.vchar.json")
		add_child(json_hero)
		json_before = json_hero.get_pose_bounds()

	# File times have a resolution of a second on some file systems.
	await get_tree().create_timer(1.5).timeout
	_replace("res://characters/hero_moved.vchar.bin", "res://characters/hero.vchar")
	print("Replaced hero.vchar with the moved variant; rescanning.")
	if reads_json:
		_replace("res://characters/hero_moved.vchar.json.src", "res://characters/hero.vchar.json")
	var started := Time.get_ticks_msec()
	# scan_sources() is EditorFileSystem::scan_changes(), the call the editor makes when its
	# window regains focus (for example after exporting from Vecto).
	file_system.scan_sources()

	while true:
		await get_tree().process_frame
		var waited := (Time.get_ticks_msec() - started) / 1000.0
		var moved: bool = _moved(hero, hero_before)
		if reads_json:
			moved = moved and _moved(json_hero, json_before)
		if _reimported and moved:
			print("LIVE REIMPORT PASSED after %.2f s: the open scene's node moved %s -> %s%s." % [
				waited, hero_before, hero.get_pose_bounds(),
				" and the .vchar.json node moved too" if reads_json else ""])
			_finish(true, "")
			return
		if waited > TIMEOUT_SECONDS:
			_finish(false, "no update within %d s (reimported: %s, .vchar node %s -> %s%s)" % [
				TIMEOUT_SECONDS, _reimported, hero_before, hero.get_pose_bounds(),
				", .vchar.json node %s -> %s" % [json_before, json_hero.get_pose_bounds()] if reads_json else ""])
			return


func _moved(node, before: Rect2) -> bool:
	var after: Rect2 = node.get_pose_bounds()
	return absf(after.position.y - before.position.y - SHIFT_Y) < 1e-3 \
		and absf(after.position.x - before.position.x) < 1e-3


func _replace(from: String, to: String) -> void:
	var error := DirAccess.copy_absolute(ProjectSettings.globalize_path(from), ProjectSettings.globalize_path(to))
	if error != OK:
		printerr("cannot copy %s to %s: %s" % [from, to, error_string(error)])


func _finish(passed: bool, message: String) -> void:
	if not passed:
		printerr("LIVE REIMPORT FAILED: " + message)
	get_tree().quit(0 if passed else 1)
