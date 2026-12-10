# GAME-051: checks the Godot behaviour that VectoCharacter's driven properties rely on
# (runtime/godot/src/driven_layers.hpp), with plain script properties and no extension, so
# it also runs where the extension is not built. Measured first in Godot 4.7; CI runs it
# against the oldest supported Godot.
#
#   godot --headless --path runtime/godot/test_project --script res://check_blend_rules.gd
#
# Two Animations "a" (1 s, looping) and "b" (2 s) each key, on a target node, every
# Action's time and weight: their own time 0 -> length and weight 1, the other's time 0
# and weight 0 (as animation_library.cpp generates them). Checked:
#
# 1. AnimationTree Blend2 at 0, 0.25, 0.5, 0.75 and 1, deterministic and not: each weight
#    is the Action's blend share and time / weight its play time.
# 2. The blend starts from 0, not from the property's current value.
# 3. A Transition crossfade: time / weight stays each side's play time.
# 4. AnimationPlayer: playing "a" after "b" leaves b's weight at 0.
# 5. Method tracks fire on both sides of a blend at any share above 0 (so the node itself
#    applies the event threshold), and seek(t, true, true) fires nothing.
# Exits 0 when every check passes.
extends SceneTree

const TARGET_SOURCE := """extends Node
var a_time := 0.0
var a_weight := 0.0
var b_time := 0.0
var b_weight := 0.0
var calls: Array = []
func ev(action):
	calls.append(action)
"""

var _failures := 0
var _target: Node


func _initialize() -> void:
	_run()


func _run() -> void:
	# Deferred calls made inside _initialize, before the first frame, were not delivered in
	# Godot 4.7; start from a running frame.
	await process_frame
	print("Godot ", Engine.get_version_info().string)
	for deterministic in [true, false]:
		_check_blend2(deterministic)
		_check_transition(deterministic)
	_check_player()
	await _check_methods()
	if _failures == 0:
		print("Blend rules check passed: blended time / weight gives each Action's play time and share.")
		quit(0)
	else:
		quit(1)


func _animation(length: float, own: String, other: String) -> Animation:
	var animation := Animation.new()
	animation.length = length
	for spec in [[own, true], [other, false]]:
		var time := animation.add_track(Animation.TYPE_VALUE)
		animation.track_set_path(time, NodePath("T:%s_time" % spec[0]))
		animation.track_set_interpolation_loop_wrap(time, false)
		animation.track_insert_key(time, 0.0, 0.0)
		if spec[1]:
			animation.track_insert_key(time, length, length)
		var weight := animation.add_track(Animation.TYPE_VALUE)
		animation.track_set_path(weight, NodePath("T:%s_weight" % spec[0]))
		animation.track_insert_key(weight, 0.0, 1.0 if spec[1] else 0.0)
	var calls := animation.add_track(Animation.TYPE_METHOD)
	animation.track_set_path(calls, NodePath("T"))
	animation.track_insert_key(calls, 0.5, {"method": "ev", "args": [own]})
	return animation


# A root node holding the target "T", an AnimationTree and an AnimationPlayer (manual).
func _setup(deterministic: bool) -> Array:
	var holder := Node.new()
	root.add_child(holder)
	var script := GDScript.new()
	script.source_code = TARGET_SOURCE
	script.reload()
	_target = Node.new()
	_target.set_script(script)
	_target.name = "T"
	holder.add_child(_target)
	var library := AnimationLibrary.new()
	var a := _animation(1.0, "a", "b")
	a.loop_mode = Animation.LOOP_LINEAR
	library.add_animation("a", a)
	library.add_animation("b", _animation(2.0, "b", "a"))
	var tree := AnimationTree.new()
	tree.deterministic = deterministic
	tree.callback_mode_process = AnimationMixer.ANIMATION_CALLBACK_MODE_PROCESS_MANUAL
	holder.add_child(tree)
	tree.add_animation_library("", library)
	var player := AnimationPlayer.new()
	player.deterministic = deterministic
	player.callback_mode_process = AnimationMixer.ANIMATION_CALLBACK_MODE_PROCESS_MANUAL
	holder.add_child(player)
	player.add_animation_library("", library)
	return [holder, tree, player]


func _blend_tree(tree: AnimationTree, middle: AnimationNode, port_name: String) -> void:
	var blend_tree := AnimationNodeBlendTree.new()
	var a := AnimationNodeAnimation.new()
	a.animation = "a"
	var b := AnimationNodeAnimation.new()
	b.animation = "b"
	blend_tree.add_node("a", a)
	blend_tree.add_node("b", b)
	blend_tree.add_node(port_name, middle)
	blend_tree.connect_node(port_name, 0, "a")
	blend_tree.connect_node(port_name, 1, "b")
	blend_tree.connect_node("output", 0, port_name)
	tree.tree_root = blend_tree
	tree.active = true
	tree.advance(0.0)


func _expect(what: String, a_share: float, a_time: float, b_share: float, b_time: float) -> void:
	var got := [_target.a_weight, _target.b_weight]
	var ok := absf(_target.a_weight - a_share) < 1e-4 and absf(_target.b_weight - b_share) < 1e-4
	if ok and a_share > 1e-4:
		ok = absf(_target.a_time / _target.a_weight - a_time) < 1e-4
	if ok and b_share > 1e-4:
		ok = absf(_target.b_time / _target.b_weight - b_time) < 1e-4
	if not ok:
		_fail("%s: weights %s times %s, expected shares %f, %f and play times %f, %f"
			% [what, got, [_target.a_time, _target.b_time], a_share, b_share, a_time, b_time])


func _check_blend2(deterministic: bool) -> void:
	var setup := _setup(deterministic)
	var tree: AnimationTree = setup[1]
	var blend := AnimationNodeBlend2.new()
	blend.sync = true
	_blend_tree(tree, blend, "blend")
	tree.advance(0.4)
	for amount in [0.0, 0.25, 0.5, 0.75, 1.0]:
		tree.set("parameters/blend/blend_amount", amount)
		tree.advance(0.0)
		_expect("Blend2 %.2f deterministic %s" % [amount, deterministic], 1.0 - amount, 0.4, amount, 0.4)
	# The blend starts from 0, not from what the property holds.
	_target.b_weight = 5.0
	_target.b_time = 7.0
	tree.set("parameters/blend/blend_amount", 0.5)
	tree.advance(0.0)
	_expect("Blend2 after setting b by hand, deterministic %s" % deterministic, 0.5, 0.4, 0.5, 0.4)
	setup[0].queue_free()


func _check_transition(deterministic: bool) -> void:
	var setup := _setup(deterministic)
	var tree: AnimationTree = setup[1]
	var transition := AnimationNodeTransition.new()
	transition.xfade_time = 1.0
	transition.input_count = 2
	_blend_tree(tree, transition, "switch")
	tree.advance(0.25)
	tree.set("parameters/switch/transition_request", "state_1")
	tree.advance(0.0)
	# Each step: both sides advance, b's share grows linearly over the 1 s crossfade.
	var a_time := 0.25
	var b_time := 0.0
	tree.advance(0.25)
	a_time += 0.25
	b_time += 0.25
	for step in 3:
		tree.advance(0.25)
		a_time = fmod(a_time + 0.25, 1.0)
		b_time += 0.25
		var b_share: float = _target.b_weight
		if b_share <= 0.0 or b_share >= 1.0 or absf(_target.a_weight + b_share - 1.0) > 1e-4:
			_fail("Transition step %d: shares %f + %f, expected a crossfade" % [step, _target.a_weight, b_share])
		_expect("Transition step %d deterministic %s" % [step, deterministic], 1.0 - b_share, a_time, b_share, b_time)
	setup[0].queue_free()


func _check_player() -> void:
	var setup := _setup(true)
	var player: AnimationPlayer = setup[2]
	player.play("b")
	player.advance(0.0)
	player.advance(0.6)
	_expect("AnimationPlayer b", 0.0, 0.0, 1.0, 0.6)
	player.play("a")
	player.advance(0.3)
	_expect("AnimationPlayer a after b", 1.0, 0.3, 0.0, 0.0)
	player.seek(0.8, true)
	_expect("AnimationPlayer seek", 1.0, 0.8, 0.0, 0.0)
	setup[0].queue_free()


func _check_methods() -> void:
	var setup := _setup(true)
	var tree: AnimationTree = setup[1]
	var player: AnimationPlayer = setup[2]
	var blend := AnimationNodeBlend2.new()
	blend.sync = true
	_blend_tree(tree, blend, "blend")
	tree.set("parameters/blend/blend_amount", 0.25)
	tree.advance(0.25)
	tree.advance(0.5)  # both pass 0.5
	await process_frame
	var calls: Array = _target.calls.duplicate()
	calls.sort()
	if calls != ["a", "b"]:
		_fail("method tracks in a Blend2 at 0.25 called %s, expected both sides" % [_target.calls])
	_target.calls.clear()
	tree.active = false
	player.play("a")
	player.advance(0.0)
	player.seek(0.2, true, true)
	player.seek(0.8, true, true)
	await process_frame
	if not _target.calls.is_empty():
		_fail("seek(t, true, true) across a method key called %s" % [_target.calls])
	setup[0].queue_free()


func _fail(message: String) -> void:
	_failures += 1
	printerr("FAILED: " + message)
