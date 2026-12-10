# GAME-051: headless check of the character's animation library with Godot's AnimationPlayer
# and AnimationTree (runtime/godot/src/animation_library.hpp, driven_layers.hpp).
#
# Run by check_godot.py after it generated characters/ (hero.vchar and
# expected_walk_<frame>.txt, the output of `vchar pose hero.vchar walk <frame> --vertices`)
# and imported the project:
#
#   godot --headless --path runtime/godot/test_project --script res://check_animation.gd
#
# 1. The library has one Animation per Action with the Action's length, step and Loop.
# 2. An AnimationPlayer playing "walk" poses the node like `vchar pose` at sampled frames,
#    by playing and by seeking (forward and back).
# 3. An AnimationTree Blend2 between walk and idle at 0, 0.5 and 1 poses the node like the
#    core mixer with the same shares (walk under idle at weight 0.5 for 0.5).
# 4. Events: the method track fires `event` over a loop; in a blend only an Action whose
#    share is at least the threshold fires; seek(t, true, true) fires nothing.
# Exits 0 when every check passes.
extends SceneTree

const TOLERANCE := 1e-4
const FRAME_RATE := 24.0
const FRAMES := [0, 7, 12, 19]
const LEFT := ["footstep", 0, 1.0, "left"]
const RIGHT := ["footstep", 1, 1.0, "right"]

var _failures := 0
var _events: Array = []
var _data


func _initialize() -> void:
	_run()


func _run() -> void:
	# Deferred calls (the default for method tracks) made inside _initialize, before the
	# first frame, were not delivered in Godot 4.7; start from a running frame.
	await process_frame
	_data = load("res://characters/hero.vchar")
	if _data == null or not _data.is_valid():
		_fail("hero.vchar did not load")
		quit(1)
		return
	_check_library()
	_check_player()
	_check_blend()
	await _check_events()
	if _failures == 0:
		print("VectoCharacter animation check passed: library, AnimationPlayer, AnimationTree blend and events.")
		quit(0)
	else:
		quit(1)


func _check_library() -> void:
	var library: AnimationLibrary = _data.get_animation_library()
	if library == null:
		_fail("get_animation_library() returned null")
		return
	var names: Array[String] = []
	for name in library.get_animation_list():
		names.append(String(name))
	names.sort()
	if names != ["idle", "walk"]:
		_fail("library animations %s, expected one per Action (idle, walk)" % [names])
		return
	var walk := library.get_animation("walk")
	var idle := library.get_animation("idle")
	if not _close(walk.length, 1.0) or not _close(walk.step, 1.0 / 24.0) or walk.loop_mode != Animation.LOOP_LINEAR:
		_fail("walk: length %f, step %f, loop %d" % [walk.length, walk.step, walk.loop_mode])
	if not _close(idle.length, 1.0) or not _close(idle.step, 1.0 / 12.0) or idle.loop_mode != Animation.LOOP_NONE:
		_fail("idle: length %f, step %f, loop %d" % [idle.length, idle.step, idle.loop_mode])
	# Value tracks for both Actions plus walk's event track (2 keys).
	if walk.get_track_count() != 5 or idle.get_track_count() != 4:
		_fail("track counts walk %d, idle %d (expected 5 and 4)" % [walk.get_track_count(), idle.get_track_count()])
	var method_track := walk.find_track(NodePath("."), Animation.TYPE_METHOD)
	if method_track < 0 or walk.track_get_key_count(method_track) != 2:
		_fail("walk has no method track with its 2 event keys")
	if _data.get_animation_library() != library:
		_fail("get_animation_library() made a second library")
	print("Library: one Animation per Action with length, step, loop and event keys.")


func _hero() -> Node:
	var hero = ClassDB.instantiate("VectoCharacter")
	hero.character = _data
	root.add_child(hero)
	return hero


func _check_player() -> void:
	var hero := _hero()
	var player := AnimationPlayer.new()
	player.callback_mode_process = AnimationMixer.ANIMATION_CALLBACK_MODE_PROCESS_MANUAL
	hero.add_child(player)
	player.add_animation_library("", _data.get_animation_library())
	player.play("walk")
	player.advance(0.0)
	# Playing: 0.5 s is frame 12.
	player.advance(0.5)
	_expect_pose(hero, 12, "AnimationPlayer playing walk for 0.5 s")
	if hero.is_playing():
		_fail("AnimationPlayer: the node's own playback did not stop")
	# Seeking forward and back.
	for frame in [19, 7, 0, 12]:
		player.seek(frame / FRAME_RATE, true)
		_expect_pose(hero, frame, "AnimationPlayer seek")
	# Over the loop: 0.5 + 1.0 s is frame 12 again.
	player.seek(0.5, true)
	player.advance(1.0 - 1e-9)
	player.advance(1e-9)
	_expect_pose(hero, 12, "AnimationPlayer after one loop")
	# Setting time takes the pose back from the player.
	hero.action = "walk"
	hero.time = 7.0 / FRAME_RATE
	_expect_pose(hero, 7, "time set by hand after the AnimationPlayer")
	print("AnimationPlayer: walk poses like vchar pose at frames %s, playing, seeking and over the loop." % [FRAMES])
	hero.queue_free()


func _blend_tree(hero: Node, amount: float) -> AnimationTree:
	var tree := AnimationTree.new()
	tree.callback_mode_process = AnimationMixer.ANIMATION_CALLBACK_MODE_PROCESS_MANUAL
	hero.add_child(tree)
	tree.add_animation_library("", _data.get_animation_library())
	var blend_tree := AnimationNodeBlendTree.new()
	var walk := AnimationNodeAnimation.new()
	walk.animation = "walk"
	var idle := AnimationNodeAnimation.new()
	idle.animation = "idle"
	var blend := AnimationNodeBlend2.new()
	blend.sync = true  # both inputs advance at any amount
	blend_tree.add_node("walk", walk)
	blend_tree.add_node("idle", idle)
	blend_tree.add_node("blend", blend)
	blend_tree.connect_node("blend", 0, "walk")
	blend_tree.connect_node("blend", 1, "idle")
	blend_tree.connect_node("output", 0, "blend")
	tree.tree_root = blend_tree
	tree.set("parameters/blend/blend_amount", amount)
	tree.active = true
	tree.advance(0.0)
	return tree


func _check_blend() -> void:
	var largest := 0.0
	for amount in [0.0, 0.5, 1.0]:
		var hero := _hero()
		var tree := _blend_tree(hero, amount)
		tree.advance(0.25)  # walk frame 6, idle frame 3
		# The core mixer with the same shares: walk on track 0, idle over it on track 1.
		var reference := _hero()
		if amount < 1.0:
			reference.play("walk", 0, 0.0)
		if amount > 0.0:
			reference.play("idle", 1 if amount < 1.0 else 0, 0.0)
			if amount < 1.0:
				reference.set_track_weight(1, amount)
		reference.advance(0.25)
		for name in _data.get_node_names():
			var got: Transform2D = hero.get_character_node_transform(name)
			var want: Transform2D = reference.get_character_node_transform(name)
			largest = maxf(largest, _difference(got, want))
			if not _close_transform(got, want):
				_fail("AnimationTree blend %.2f: node %s %s, mixer gives %s" % [amount, name, got, want])
		hero.queue_free()
		reference.queue_free()
	print("AnimationTree: Blend2 of walk and idle at 0, 0.5 and 1 matches the mixer (largest difference %s)." % str(largest))


func _on_event(name: String, integer: int, number: float, text: String) -> void:
	_events.append([name, integer, number, text])


func _check_events() -> void:
	# AnimationPlayer over the loop, in process-sized steps (deferred method calls, the
	# default): frames 0 to 30 pass the keys at 0, 12 and 24 (frame 0 again).
	var hero := _hero()
	hero.event.connect(_on_event)
	var player := AnimationPlayer.new()
	player.callback_mode_process = AnimationMixer.ANIMATION_CALLBACK_MODE_PROCESS_MANUAL
	hero.add_child(player)
	player.add_animation_library("", _data.get_animation_library())
	player.play("walk")
	for step in 5:
		player.advance(0.25)
		await process_frame
	_expect_events("AnimationPlayer over the loop", [LEFT, RIGHT, LEFT])
	# A seek that only updates the pose fires nothing.
	player.seek(0.25, true, true)
	player.seek(0.75, true, true)
	await process_frame
	_expect_events("seek(t, true, true)", [])
	hero.queue_free()

	# AnimationTree blend: walk passes frame 12 at a share of 0.75 (fires) and 0.25 (does
	# not, below the threshold of 0.5); at threshold 0 both fire.
	for spec in [[0.25, 0.5, [RIGHT]], [0.75, 0.5, []], [0.75, 0.0, [RIGHT]]]:
		hero = _hero()
		hero.event.connect(_on_event)
		hero.set_event_threshold(spec[1])
		var tree := _blend_tree(hero, spec[0])
		tree.advance(0.25)
		await process_frame
		_events.clear()  # the key at frame 0 fires on the first step
		tree.advance(0.5)
		await process_frame
		_expect_events("AnimationTree blend %.2f, threshold %.1f" % [spec[0], spec[1]], spec[2])
		hero.queue_free()
	print("Events: the method track fires over the loop, by share in a blend, not on a silent seek.")


func _expect_pose(hero: Node, frame: int, what: String) -> void:
	var expected := _read_expected("res://characters/expected_walk_%d.txt" % frame)
	if expected.is_empty():
		_fail("expected_walk_%d.txt is missing or empty" % frame)
		return
	var transforms: Dictionary = expected["transforms"]
	for name in transforms:
		var got: Transform2D = hero.get_character_node_transform(name)
		if not _close_transform(got, transforms[name]):
			_fail("%s, frame %d: node %s %s, vchar pose gives %s" % [what, frame, name, got, transforms[name]])
	var bounds: Rect2 = hero.get_pose_bounds()
	if not _close_rect(bounds, expected["bounds"]):
		_fail("%s, frame %d: bounds %s, vchar pose gives %s" % [what, frame, bounds, expected["bounds"]])


func _expect_events(what: String, expected: Array) -> void:
	if _events.size() != expected.size():
		_fail("events, %s: %d fired %s, expected %d %s" % [what, _events.size(), _events, expected.size(), expected])
	else:
		for index in expected.size():
			var got: Array = _events[index]
			var want: Array = expected[index]
			if got[0] != want[0] or got[1] != want[1] or not _close(got[2], want[2]) or got[3] != want[3]:
				_fail("events, %s: event %d is %s, expected %s" % [what, index, got, want])
	_events.clear()


# Parses `vchar pose <file> walk <frame> --vertices` (as check_character.gd does).
func _read_expected(path: String) -> Dictionary:
	var file := FileAccess.open(path, FileAccess.READ)
	if file == null:
		return {}
	var transforms := {}
	var have_bounds := false
	var low := Vector2.ZERO
	var high := Vector2.ZERO
	while not file.eof_reached():
		var line := file.get_line()
		if line.is_empty() or line.begins_with("#") or line.begins_with("draw "):
			continue
		var parts := line.strip_edges().split(" ", false)
		if line.begins_with(" "):
			var point := Vector2(parts[0].to_float(), parts[1].to_float())
			if not have_bounds:
				low = point
				high = point
				have_bounds = true
			low = low.min(point)
			high = high.max(point)
		elif parts.size() == 7:
			transforms[parts[0]] = Transform2D(
				Vector2(parts[1].to_float(), parts[2].to_float()),
				Vector2(parts[3].to_float(), parts[4].to_float()),
				Vector2(parts[5].to_float(), parts[6].to_float()))
	if transforms.is_empty() or not have_bounds:
		return {}
	return {"transforms": transforms, "bounds": Rect2(low, high - low)}


func _difference(a: Transform2D, b: Transform2D) -> float:
	var largest := 0.0
	for pair in [[a.x, b.x], [a.y, b.y], [a.origin, b.origin]]:
		largest = maxf(largest, maxf(absf(pair[0].x - pair[1].x), absf(pair[0].y - pair[1].y)))
	return largest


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
