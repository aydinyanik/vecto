# GAME-052: headless check of the VectoCharacter code API: node and Bone queries, set_bone,
# flip, bounds, hit tests and the deformation mode in effect.
#
# Run by check_godot.py after it generated characters/ and expected_api.json from `vchar pose`
# (node lines "name a b c d tx ty", in character space):
#   walk      hero.vchar walk at frame 12: every node's world transform and every draw's quad
#   bone      the same pose with `--bone <node> <tx> <ty> <degrees> <sx> <sy> <weight>`
#   hits      points (character space) and the slot a topmost-quad test finds there ("" none)
#   ik        ik_arm.vchar with its End Target at (x, y) in character space
#   mesh_point  a vertex of the weighted_arm mesh at frame 6 of bend, which must hit its slot
#
#   godot --headless --path runtime/godot/test_project --script res://check_api.gd
#
# Exits 0 when every check passes.
extends SceneTree

const TOLERANCE := 1e-4
const SPACE_LOCAL := 0
const SPACE_CHARACTER := 1
const SPACE_NODE := 2
const SPACE_GLOBAL := 3

var _failures := 0
var _expected: Dictionary
var _ready_for_tree := false  # GAME-050


func _initialize() -> void:
	var parsed = JSON.parse_string(FileAccess.get_file_as_string("res://characters/expected_api.json"))
	if typeof(parsed) != TYPE_DICTIONARY:
		_fail("expected_api.json is missing or not JSON")
		quit(1)
		return
	_expected = parsed
	var hero = _make("hero.vchar")
	if hero == null:
		quit(1)
		return
	var walk: Dictionary = _expected["walk"]
	hero.action = walk["action"]
	hero.time = walk["time"]
	_check_queries(hero, walk)
	_check_set_bone(hero, walk)
	_check_hits(hero)
	_check_flip(hero, walk)
	_check_targets_flipped()
	_check_mesh_hit()
	_check_deformation()
	_check_flipped_control_and_path()  # GAME-022 integration
	_check_inspector_layout(hero)
	# GAME-050: the editor experience as a game sees it.
	_check_start_state()
	_check_mix_times()
	_ready_for_tree = true  # the rest needs the scene tree, which the root enters after _initialize


# GAME-050: the first frame, once the root is inside the tree.
func _process(_delta: float) -> bool:
	if not _ready_for_tree:
		return false
	_ready_for_tree = false
	_check_animation_player()
	_check_debug_draw()
	if _failures == 0:
		print("VectoCharacter API check passed: queries, set_bone, flip, bounds, hit tests, deformation modes"
				+ " and the editor properties.")
	quit(0 if _failures == 0 else 1)
	return false


func _make(file: String):
	var data = load("res://characters/" + file)
	if data == null or not data.is_valid():
		_fail(file + " did not load as a valid VectoCharacterData")
		return null
	var node = ClassDB.instantiate("VectoCharacter")
	node.character = data
	root.add_child(node)
	return node


func _check_queries(hero, walk: Dictionary) -> void:
	var transforms: Dictionary = walk["transforms"]
	var names: PackedStringArray = hero.get_character_node_names()
	if Array(names) != walk["names"]:
		_fail("get_character_node_names() %s, vchar lists %s" % [names, walk["names"]])
	if hero.get_character_node_count() != names.size():
		_fail("get_character_node_count() %d for %d names" % [hero.get_character_node_count(), names.size()])
	if Array(hero.get_bone_names()) != walk["bones"]:
		_fail("get_bone_names() %s, expected %s" % [hero.get_bone_names(), walk["bones"]])
	if hero.get_character_node_index("no such node") != -1:
		_fail("get_character_node_index of an unknown node is not -1")
	for index in names.size():
		var name: String = names[index]
		var want := _transform(transforms[name])
		if hero.get_character_node_index(name) != index:
			_fail("get_character_node_index(%s) is %d, not %d" % [name, hero.get_character_node_index(name), index])
		for space in [SPACE_CHARACTER, SPACE_NODE, SPACE_GLOBAL]:
			var got: Transform2D = hero.get_bone_transform(name, space)
			if not _close_transform(got, want):
				_fail("get_bone_transform(%s, %d) %s, vchar pose gives %s" % [name, space, got, want])
		if not _close_transform(hero.get_bone_transform(index, SPACE_CHARACTER), want):
			_fail("get_bone_transform by index %d differs from vchar" % index)
		if not _close_transform(hero.get_character_node_transform(name), want):
			_fail("get_character_node_transform(%s) differs from vchar" % name)
		# Local: the parent's frame times the local transform gives the world transform.
		var parent: int = hero.get_character_node_parent(name)
		var parent_index: int = walk["parents"][index]
		if parent != parent_index:
			_fail("get_character_node_parent(%s) %d, expected %d" % [name, parent, parent_index])
		var local: Transform2D = hero.get_bone_transform(name, SPACE_LOCAL)
		var parent_frame := Transform2D.IDENTITY if parent < 0 else _transform(transforms[names[parent]])
		# Only a Bone under a Bone hangs on the joint frame; the rest on the carried frame,
		# whose X axis carries the parent's stretch (the hero has Preserve Area 0).
		if parent >= 0 and not (hero.is_bone(name) and hero.is_bone(parent)):
			parent_frame.x *= float(walk["stretch"][parent])
		if not _close_transform(parent_frame * local, want):
			_fail("parent frame * get_bone_transform(%s, SPACE_LOCAL) %s, world %s" % [name, parent_frame * local, want])
		if hero.is_bone(name) != walk["bones"].has(name):
			_fail("is_bone(%s) is %s" % [name, hero.is_bone(name)])
		var length: float = walk["lengths"][index]
		if not _close(hero.get_bone_length(name), length):
			_fail("get_bone_length(%s) %f, the file has %f" % [name, hero.get_bone_length(name), length])
		if hero.is_bone(name):
			var tip: Vector2 = hero.get_bone_tip(name, SPACE_CHARACTER)
			var want_tip := want.origin + want.x * length * float(walk["stretch"][index])
			if not _close_vector(tip, want_tip):
				_fail("get_bone_tip(%s) %s, expected %s" % [name, tip, want_tip])
	# The node moves: global space follows it, node and character space do not.
	hero.position = Vector2(40, -25)
	var first: String = names[0]
	var global: Transform2D = hero.get_bone_transform(first, SPACE_GLOBAL)
	if not _close_transform(global, hero.get_global_transform() * _transform(transforms[first])):
		_fail("SPACE_GLOBAL does not follow the node's global transform")
	hero.position = Vector2.ZERO
	# Bounds of the pose, rest and culling.
	var bounds: Rect2 = hero.get_pose_bounds()
	if not _close_rect(bounds, _rect(walk["bounds"])):
		_fail("get_pose_bounds() %s, vchar's quads give %s" % [bounds, _rect(walk["bounds"])])
	if not _close_rect(hero.get_rest_bounds(), _rect(walk["rest_bounds"])):
		_fail("get_rest_bounds() %s, the file has %s" % [hero.get_rest_bounds(), _rect(walk["rest_bounds"])])
	var culling: Rect2 = hero.get_culling_rect()
	if not culling.encloses(bounds):
		_fail("the culling rectangle %s does not hold the pose bounds %s" % [culling, bounds])


func _check_set_bone(hero, walk: Dictionary) -> void:
	var bone: Dictionary = _expected["bone"]
	var node: String = bone["node"]
	var position := Vector2(bone["position"][0], bone["position"][1])
	var scale := Vector2(bone["scale"][0], bone["scale"][1])
	if hero.set_bone("no such node", position, 0.0, scale):
		_fail("set_bone accepted an unknown node")
	if hero.set_bone(node, Vector2(NAN, 0), 0.0, scale):
		_fail("set_bone accepted a value that is not finite")
	if hero.is_bone_overridden(node):
		_fail("a refused set_bone left an override")
	if not hero.set_bone(node, position, bone["degrees"], scale, bone["weight"]):
		_fail("set_bone(%s) returned false" % node)
	if not hero.is_bone_overridden(node):
		_fail("is_bone_overridden(%s) is false after set_bone" % node)
	_compare_transforms(hero, bone["transforms"], "after set_bone")
	# The override survives a reload of the character.
	var data = hero.character
	hero.character = null
	hero.character = data
	hero.action = walk["action"]
	hero.time = walk["time"]
	_compare_transforms(hero, bone["transforms"], "after set_bone and a reload")
	if not hero.clear_bone(node) or hero.is_bone_overridden(node):
		_fail("clear_bone(%s) did not clear the override" % node)
	_compare_transforms(hero, walk["transforms"], "after clear_bone")
	hero.set_bone_rotation(node, 10.0)
	hero.set_bone_position(node, Vector2(1, 2), 0.25)
	hero.set_bone_scale(node, Vector2(2, 2), 0.0)
	hero.clear_bones()
	_compare_transforms(hero, walk["transforms"], "after clear_bones")


func _check_hits(hero) -> void:
	var count := 0
	for entry in _expected["hits"]:
		var point := Vector2(entry["point"][0], entry["point"][1])
		var hit: Dictionary = hero.hit_test(point)
		var slot: String = hit.get("slot", "")
		if slot != entry["slot"]:
			_fail("hit_test(%s) hit '%s', expected '%s'" % [point, slot, entry["slot"]])
		if not hit.is_empty() and hit["kind"] != "drawn":
			_fail("hit_test kind %s" % hit["kind"])
		if not hit.is_empty():
			var all: Array = hero.hit_test_all(point)
			if all.is_empty() or all[0]["slot"] != slot:
				_fail("hit_test_all(%s) does not start with the topmost hit" % point)
			count += 1
	if count == 0:
		_fail("no hit test point hit anything")


func _check_flip(hero, walk: Dictionary) -> void:
	var transforms: Dictionary = walk["transforms"]
	var bounds := _rect(walk["bounds"])
	for flips in [[true, false], [false, true], [true, true]]:
		hero.flip_h = flips[0]
		hero.flip_v = flips[1]
		var mirror := Transform2D(Vector2(-1.0 if flips[0] else 1.0, 0), Vector2(0, -1.0 if flips[1] else 1.0), Vector2.ZERO)
		if not _close_transform(hero.get_character_to_node_transform(), mirror):
			_fail("get_character_to_node_transform() %s with flip %s" % [hero.get_character_to_node_transform(), flips])
		if not _close_vector(hero.character_to_node(Vector2(3, 4)), mirror * Vector2(3, 4)):
			_fail("character_to_node with flip %s" % [flips])
		if not _close_vector(hero.node_to_character(mirror * Vector2(3, 4)), Vector2(3, 4)):
			_fail("node_to_character with flip %s" % [flips])
		for name in transforms:
			var world := _transform(transforms[name])
			if not _close_transform(hero.get_bone_transform(name, SPACE_CHARACTER), world):
				_fail("flip %s changed %s in character space" % [flips, name])
			if not _close_transform(hero.get_bone_transform(name, SPACE_NODE), mirror * world):
				_fail("flip %s: %s in node space is not the mirrored world" % [flips, name])
		if not _close_rect(hero.get_pose_bounds(SPACE_NODE), mirror * bounds):
			_fail("flip %s: pose bounds %s, expected %s" % [flips, hero.get_pose_bounds(SPACE_NODE), mirror * bounds])
		if not _close_rect(hero.get_pose_bounds(SPACE_CHARACTER), bounds):
			_fail("flip %s changed the character-space pose bounds" % [flips])
		if not hero.get_culling_rect().encloses(hero.get_pose_bounds()):
			_fail("flip %s: the culling rectangle does not hold the pose" % [flips])
		for entry in _expected["hits"]:
			var point := Vector2(entry["point"][0], entry["point"][1])
			var slot: String = hero.hit_test(mirror * point).get("slot", "")
			if slot != entry["slot"]:
				_fail("flip %s: hit_test at the mirrored %s hit '%s', expected '%s'" % [flips, point, slot, entry["slot"]])
			if hero.hit_test(point, SPACE_CHARACTER).get("slot", "") != entry["slot"]:
				_fail("flip %s: hit_test in character space at %s" % [flips, point])
	hero.flip_h = false
	hero.flip_v = false


# A flipped IK arm takes its target in node space and solves the same arm in character space.
func _check_targets_flipped() -> void:
	var ik: Dictionary = _expected["ik"]
	var arm = _make("ik_arm.vchar")
	if arm == null:
		return
	arm.action = ik["action"]
	arm.time = 0.0
	arm.flip_h = true
	var target: String = ik["target"]
	if not arm.set_target(target, Vector2(-float(ik["x"]), float(ik["y"]))):
		_fail("set_target on the flipped arm returned false")
	var transforms: Dictionary = ik["transforms"]
	for name in transforms:
		var want := _transform(transforms[name])
		if not _close_transform(arm.get_bone_transform(name, SPACE_CHARACTER), want):
			_fail("flipped IK arm: %s %s, vchar pose gives %s" % [name, arm.get_bone_transform(name, SPACE_CHARACTER), want])
	var tip: Vector2 = arm.get_bone_tip(ik["end_bone"], SPACE_NODE)
	var want_tip: Vector2 = arm.character_to_node(arm.get_bone_tip(ik["end_bone"], SPACE_CHARACTER))
	if not _close_vector(tip, want_tip):
		_fail("flipped IK arm: the tip in node space %s is not the mirrored tip %s" % [tip, want_tip])
	# The culling rectangle is bounded, and it holds the target the game set and the pose.
	var culling: Rect2 = arm.get_culling_rect()
	if culling.size.x > 1.0e5 or culling.size.y > 1.0e5:
		_fail("the IK arm's culling rectangle is unbounded: %s" % culling)
	# The rectangle holds its edges (has_point leaves out the right and bottom ones).
	if not culling.grow(1e-3).has_point(Vector2(-float(ik["x"]), float(ik["y"]))) or not culling.encloses(arm.get_pose_bounds()):
		_fail("the IK arm's culling rectangle %s misses its target or pose" % culling)
	arm.set_target(target, Vector2(-5000, 3000))
	if not arm.get_culling_rect().grow(1e-3).has_point(Vector2(-5000, 3000)):
		_fail("the culling rectangle did not grow to a far target: %s" % arm.get_culling_rect())
	arm.queue_free()


func _check_mesh_hit() -> void:
	var mesh: Dictionary = _expected["mesh_point"]
	var arm = _make("arm.vchar")
	if arm == null:
		return
	arm.action = mesh["action"]
	arm.time = mesh["time"]
	var point := Vector2(mesh["point"][0], mesh["point"][1])
	var hit: Dictionary = arm.hit_test(point)
	if hit.get("slot", "") != mesh["slot"] or hit.get("attachment", "") != mesh["attachment"]:
		_fail("hit_test on the mesh vertex %s gave %s, expected slot %s attachment %s" % [point, hit, mesh["slot"], mesh["attachment"]])
	if not arm.hit_test(point + Vector2(1.0e4, 0)).is_empty():
		_fail("hit_test far beside the mesh hit something")
	arm.queue_free()


func _check_deformation() -> void:
	# file, requested mode, mode in effect (0 none, 1 Live Mesh, 2 Corrections, 3 Skinning only)
	var cases := [["hero.vchar", 0, 0], ["arm.vchar", 0, 3], ["arm.vchar", 2, 3], ["live_arm.vchar", 0, 1],
		["live_arm.vchar", 2, 1], ["live_arm.vchar", 3, 1], ["corrected_arm.vchar", 1, 2], ["both_arm.vchar", 0, 1],
		["both_arm.vchar", 1, 1], ["both_arm.vchar", 2, 2], ["both_arm.vchar", 3, 3]]
	for entry in cases:
		var node = _make(entry[0])
		if node == null:
			continue
		node.deformation = entry[1]
		if node.get_deformation_in_effect() != entry[2]:
			_fail("%s with deformation %d: in effect %d, expected %d" % [entry[0], entry[1], node.get_deformation_in_effect(), entry[2]])
		node.queue_free()


# A flipped face with a control set from script, and a flipped Path Follow: character space is
# what vchar computes, node space its mirror.
func _check_flipped_control_and_path() -> void:
	var control: Dictionary = _expected["control"]
	var face = _make("face_pose.vchar")
	if face != null:
		face.action = control["action"]
		face.time = 0.0
		face.flip_h = true
		if not face.set_control(control["control"], control["value"]):
			_fail("set_control on the flipped face returned false")
		_compare_transforms(face, control["transforms"], "flipped face with %s set" % control["control"])
		_compare_mirrored(face, control["transforms"], "flipped face with a control")
		if not face.get_culling_rect().encloses(face.get_pose_bounds()):
			_fail("the face's culling rectangle %s does not hold its pose" % face.get_culling_rect())
		face.queue_free()
	var path: Dictionary = _expected["path_follow"]
	var rail = _make("rail_ride.vchar")
	if rail != null:
		rail.action = path["action"]
		rail.time = path["time"]
		rail.flip_v = true
		_compare_transforms(rail, path["transforms"], "flipped Path Follow")
		_compare_mirrored(rail, path["transforms"], "flipped Path Follow")
		rail.queue_free()


func _compare_mirrored(node, transforms: Dictionary, label: String) -> void:
	var mirror: Transform2D = node.get_character_to_node_transform()
	for name in transforms:
		var want: Transform2D = mirror * _transform(transforms[name])
		if not _close_transform(node.get_bone_transform(name, SPACE_NODE), want):
			_fail("%s: %s in node space is not the mirrored world" % [label, name])


# The inspector: the main properties at the top, then the groups, each holding its own.
func _check_inspector_layout(node) -> void:
	# GAME-050: the starting state, Animation Player, then Preview, Mixing and Debug.
	var main := ["character", "action", "skin", "playing", "time", "speed", "deformation", "atlas_size",
			"animation_player"]
	var expected := {
		"character": "", "action": "", "skin": "", "playing": "", "time": "", "speed": "", "deformation": "",
		"atlas_size": "", "animation_player": "",
		"preview_action": "Preview", "preview_skin": "Preview", "preview_time": "Preview",
		"preview_playing": "Preview", "default_mix_time": "Mixing", "mix_count": "Mixing",
		"debug_bones": "Debug", "debug_bounds": "Debug", "debug_meshes": "Debug", "debug_clips": "Debug",
		"debug_points": "Debug",
		"secondary_preroll": "Secondary Motion", "world_gravity": "Secondary Motion",
		"teleport_distance": "Secondary Motion", "flip_h": "Flip", "flip_v": "Flip",
		"update_interval": "Level of Detail", "update_rate": "Level of Detail",
		"pause_when_off_screen": "Level of Detail",
	}
	var group := ""
	var seen := []
	for property in node.get_property_list():
		if property["usage"] & PROPERTY_USAGE_CATEGORY:
			group = ""
			continue
		if property["usage"] & PROPERTY_USAGE_GROUP:
			group = property["name"]
			continue
		if expected.has(property["name"]):
			seen.append(property["name"])
			if expected[property["name"]] != group:
				_fail("inspector: %s sits in group '%s', expected '%s'" % [property["name"], group, expected[property["name"]]])
	if seen.size() != expected.size():
		_fail("inspector: found %s of %s" % [seen, expected.keys()])
	elif seen.slice(0, main.size()) != main:
		_fail("inspector: the main properties do not come first: %s" % [seen])
	elif seen.find("preview_action") > seen.find("default_mix_time") or seen.find("mix_count") > seen.find("debug_bones") \
			or seen.find("debug_points") > seen.find("secondary_preroll"):
		_fail("inspector: the groups are not Preview, Mixing, Debug, Secondary Motion: %s" % [seen])


# GAME-050: Action, Skin and Time drop-downs and ranges from the file, `playing`, and no Preview
# outside the editor.
func _check_start_state() -> void:
	var node = _make("hero.vchar")
	var names: PackedStringArray = node.character.get_action_names()
	if _property(node, "action").get("hint_string") != "," + ",".join(names):
		_fail("start state: the action drop-down is %s" % [_property(node, "action")])
	node.action = "walk"
	var length: float = node.character.get_animation_library().get_animation("walk").length
	if _property(node, "time").get("hint_string") != "0,%s,0.001,suffix:s" % String.num(length):
		_fail("start state: the time range is %s, expected 0 to %s" % [_property(node, "time"), length])
	for name in ["preview_action", "preview_skin", "preview_time", "preview_playing"]:
		var usage: int = _property(node, name).get("usage", 0)
		if usage & (PROPERTY_USAGE_EDITOR | PROPERTY_USAGE_STORAGE):
			_fail("start state: %s is shown or stored outside the editor (usage %d)" % [name, usage])
	node.preview_action = "idle"
	if node.preview_action != "" or node.action != "walk":
		_fail("start state: a Preview Action took effect outside the editor")
	node.playing = true
	if not node.is_playing():
		_fail("start state: playing = true does not play")
	node.time = 0.25
	node.playing = false
	if node.is_playing() or not _close(node.time, 0.25):
		_fail("start state: playing = false did not pause at 0.25 (time %s)" % node.time)
	node.queue_free()

	var skins = _make("skins.vchar")
	var setup: PackedStringArray = skins.get_skins()
	var skin_names: PackedStringArray = skins.get_skin_names()
	if _property(skins, "skin").get("hint_string") != "," + ",".join(skin_names):
		_fail("start state: the skin drop-down is %s" % [_property(skins, "skin")])
	skins.skin = skin_names[0]
	if skins.skin != skin_names[0] or skins.get_skins() != PackedStringArray([skin_names[0]]):
		_fail("start state: skin = %s shows %s" % [skin_names[0], skins.get_skins()])
	skins.skin = ""
	if skins.skin != "" or skins.get_skins() != setup:
		_fail("start state: an empty skin did not return to the setup skins (%s)" % [skins.get_skins()])
	skins.queue_free()


# GAME-050: Default Mix Time and Mix Times rows reach the mixer after loading and reimporting, a
# plain play() crossfades by them, a row naming a missing Action stays, and the scene keeps them.
func _check_mix_times() -> void:
	var holder := Node2D.new()
	holder.name = "MixHolder"
	root.add_child(holder)
	var node = ClassDB.instantiate("VectoCharacter")
	node.name = "Hero"
	holder.add_child(node)
	node.owner = holder
	node.character = load("res://characters/hero.vchar")
	var plain = _make("hero.vchar")
	node.default_mix_time = 0.1
	node.mix_count = 3
	node.set("mix_0/from", "walk")
	node.set("mix_0/to", "idle")
	node.set("mix_0/time", 0.2)
	node.set("mix_1/from", "idle")
	node.set("mix_1/to", "walk")
	node.set("mix_1/time", 0.4)
	node.set("mix_2/from", "sprint")
	node.set("mix_2/to", "walk")
	node.set("mix_2/time", 0.3)
	if not _close(node.get_default_mix_time(), 0.1):
		_fail("mix times: default_mix_time reads %s" % node.get_default_mix_time())
	var names: PackedStringArray = node.character.get_action_names()
	if _property(node, "mix_0/from").get("hint_string") != "," + ",".join(names) \
			or _property(node, "mix_2/from").get("hint_string") != "," + ",".join(names) + ",sprint":
		_fail("mix times: the From drop-downs are %s and %s" % [_property(node, "mix_0/from"), _property(node, "mix_2/from")])
	if not "Mix Times row 3: no Action 'sprint'." in node._get_warnings_for_check():
		_fail("mix times: no warning for the missing Action (%s)" % [node._get_warnings_for_check()])
	_check_crossfade(node, plain, "walk", "idle", 0.2, "after loading")
	_check_crossfade(node, plain, "idle", "walk", 0.4, "second row")
	var data = node.character
	data.set_data(data.get_data())  # what a reimport does
	if not _close(node.get_default_mix_time(), 0.1):
		_fail("mix times: default_mix_time after a reimport reads %s" % node.get_default_mix_time())
	_check_crossfade(node, plain, "walk", "idle", 0.2, "after a reimport")
	# Without Mix Times, a plain play() still switches at once (single-action playback).
	plain.action = "walk"
	plain.play("walk")
	plain.play("idle")
	if plain.get_track_action(0) != "" or plain.action != "idle":
		_fail("mix times: a node without Mix Times entered the mixer on play()")

	var scene := PackedScene.new()
	scene.pack(holder)
	var path := "user://mix_times_check.tscn"
	ResourceSaver.save(scene, path)
	var text := FileAccess.get_file_as_string(path)
	if "preview_" in text or not "mix_2/from = \"sprint\"" in text or not "default_mix_time = 0.1" in text:
		_fail("mix times: the saved scene is\n" + text)
	var copy = (ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_IGNORE) as PackedScene).instantiate()
	var loaded = copy.get_node("Hero")
	if loaded.mix_count != 3 or loaded.get("mix_1/to") != "walk" or not _close(loaded.get("mix_1/time"), 0.4) \
			or loaded.get("mix_2/from") != "sprint" or not _close(loaded.default_mix_time, 0.1):
		_fail("mix times: the loaded scene has %d rows, row 2 %s -> %s %s" % [loaded.mix_count, loaded.get("mix_1/from"),
				loaded.get("mix_1/to"), loaded.get("mix_1/time")])
	copy.free()
	holder.queue_free()
	plain.queue_free()


# play(to) from `from` crossfades over `mix` seconds: halfway the pose differs from `to` alone,
# after the mix it equals it.
func _check_crossfade(node, plain, from: String, to: String, mix: float, label: String) -> void:
	node.action = from
	node.time = 0.0
	node.play(from)  # the Action already showing continues
	if node.get_track_action(0) != "":
		_fail("mix times (%s): play() of the Action showing entered the mixer" % label)
	node.play(to)
	if node.get_track_action(0) != to:
		_fail("mix times (%s): play(%s) did not go through the mixer" % [label, to])
		return
	node.advance(mix * 0.5)
	plain.action = to
	plain.time = mix * 0.5
	if _same_pose(node, plain):
		_fail("mix times (%s): no crossfade halfway through %s s" % [label, mix])
	node.advance(mix)
	plain.time = mix * 1.5
	if not _same_pose(node, plain):
		_fail("mix times (%s): %s -> %s still fades after %s s" % [label, from, to, mix])
	node.stop()


# GAME-050: Animation Player gives a sibling (before its autoplay) and a child the Actions as the
# global library, leaves a player with its own global library alone, and leaves with the node.
func _check_animation_player() -> void:
	var holder := Node2D.new()
	var player := AnimationPlayer.new()
	player.name = "Player"
	player.autoplay = "walk"
	holder.add_child(player)  # before the character: its _ready (autoplay) runs first
	var hero = ClassDB.instantiate("VectoCharacter")
	hero.name = "Hero"
	hero.character = load("res://characters/hero.vchar")
	hero.animation_player = NodePath("../Player")
	holder.add_child(hero)
	var child_hero = ClassDB.instantiate("VectoCharacter")
	child_hero.name = "ChildHero"
	child_hero.character = hero.character
	var child := AnimationPlayer.new()
	child.name = "Child"
	child_hero.add_child(child)
	child_hero.animation_player = NodePath("Child")
	holder.add_child(child_hero)
	var taken := AnimationPlayer.new()
	taken.name = "Taken"
	var own := AnimationLibrary.new()
	taken.add_animation_library("", own)
	holder.add_child(taken)
	var taken_hero = ClassDB.instantiate("VectoCharacter")
	taken_hero.character = hero.character
	taken_hero.animation_player = NodePath("../Taken")
	holder.add_child(taken_hero)
	root.add_child(holder)

	if not player.has_animation("walk") or player.current_animation != "walk" or not player.is_playing():
		_fail("animation player: the sibling's autoplay did not start walk (%s)" % player.current_animation)
	elif player.get_animation("walk").track_get_path(0) != NodePath("Hero:actions/walk/time"):
		_fail("animation player: sibling track path %s" % player.get_animation("walk").track_get_path(0))
	if not child.has_animation("walk") or child.get_animation("walk").track_get_path(0) != NodePath(".:actions/walk/time"):
		_fail("animation player: the child player did not get the Actions")
	if taken.get_animation_library("") != own:
		_fail("animation player: a player's own global library was replaced")
	if not "Animation Player already has a global library." in taken_hero._get_warnings_for_check():
		_fail("animation player: no warning for a player with its own library (%s)" % [taken_hero._get_warnings_for_check()])
	var reference = _make("hero.vchar")
	reference.action = "walk"
	reference.time = 0.5
	player.seek(0.5, true)
	if not _same_pose(hero, reference):
		_fail("animation player: seeking walk to 0.5 s does not pose the character")
	reference.queue_free()
	root.remove_child(holder)
	if player.has_animation_library("") or child.has_animation_library(""):
		_fail("animation player: the library stayed after the character left the tree")
	holder.free()


# GAME-050: the five Debug drawings draw what the pose has (debug library: drawn).
func _check_debug_draw() -> void:
	var expected := {}
	for file in ["hero.vchar", "clip_points.vchar", "arm.vchar"]:
		var node = _make(file)
		for flag in ["debug_bones", "debug_bounds", "debug_meshes", "debug_clips", "debug_points"]:
			node.set(flag, true)
		var counts: Dictionary = node._get_debug_draw_counts()
		var bones := 0
		for name in node.get_bone_names():
			if node.get_bone_length(name) > 0.0:
				bones += 1
		if counts["bones"] != bones or counts["bounds"] != node.get_bounds_names().size() \
				or counts["clips"] != node.get_clip_names().size() or counts["points"] != node.get_attach_point_names().size():
			_fail("debug draw %s: %s for %d Bones, %s bounds, %s clips, %s points" % [file, counts, bones,
					node.get_bounds_names(), node.get_clip_names(), node.get_attach_point_names()])
		expected[file] = counts
		for flag in ["debug_bones", "debug_bounds", "debug_meshes", "debug_clips", "debug_points"]:
			node.set(flag, false)
		if node._get_debug_draw_counts().values().any(func(count): return count != 0):
			_fail("debug draw %s: drawings stayed after turning them off" % file)
		node.queue_free()
	if expected["arm.vchar"]["meshes"] == 0 or expected["clip_points.vchar"]["bounds"] == 0 \
			or expected["clip_points.vchar"]["clips"] == 0 or expected["clip_points.vchar"]["points"] == 0 \
			or expected["hero.vchar"]["bones"] + expected["arm.vchar"]["bones"] == 0:
		_fail("debug draw: a sample drew nothing: %s" % [expected])


func _property(node, name: String) -> Dictionary:
	for property in node.get_property_list():
		if property["name"] == name:
			return property
	return {}


func _same_pose(a, b) -> bool:
	for name in a.character.get_node_names():
		if not _close_transform(a.get_character_node_transform(name), b.get_character_node_transform(name)):
			return false
	return true


func _compare_transforms(node, transforms: Dictionary, label: String) -> void:
	for name in transforms:
		var want := _transform(transforms[name])
		var got: Transform2D = node.get_bone_transform(name, SPACE_CHARACTER)
		if not _close_transform(got, want):
			_fail("%s: %s world transform %s, vchar pose gives %s" % [label, name, got, want])


func _transform(values: Array) -> Transform2D:
	return Transform2D(Vector2(values[0], values[1]), Vector2(values[2], values[3]), Vector2(values[4], values[5]))


func _rect(values: Array) -> Rect2:
	return Rect2(values[0], values[1], values[2], values[3])


func _close(a: float, b: float) -> bool:
	return absf(a - b) <= TOLERANCE * maxf(1.0, absf(b))


func _close_vector(a: Vector2, b: Vector2) -> bool:
	return _close(a.x, b.x) and _close(a.y, b.y)


func _close_rect(a: Rect2, b: Rect2) -> bool:
	return _close_vector(a.position, b.position) and _close_vector(a.size, b.size)


func _close_transform(a: Transform2D, b: Transform2D) -> bool:
	return _close_vector(a.x, b.x) and _close_vector(a.y, b.y) and _close_vector(a.origin, b.origin)


func _fail(message: String) -> void:
	_failures += 1
	printerr("FAILED: " + message)
