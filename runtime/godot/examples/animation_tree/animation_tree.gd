# An AnimationTree blends two Actions with a Blend2 node. The tree is built in code here so
# the example stays small; a tree made in the editor works the same way.
extends Node2D

var elapsed := 0.0


func _ready() -> void:
	var tree: AnimationTree = $Hero/AnimationTree
	tree.add_animation_library("", $Hero.character.get_animation_library())

	var walk := AnimationNodeAnimation.new()
	walk.animation = "walk"
	var idle := AnimationNodeAnimation.new()
	idle.animation = "idle"
	var blend := AnimationNodeBlend2.new()
	var root := AnimationNodeBlendTree.new()
	root.add_node("walk", walk)
	root.add_node("idle", idle)
	root.add_node("blend", blend)
	root.connect_node("blend", 0, "walk")
	root.connect_node("blend", 1, "idle")
	root.connect_node("output", 0, "blend")
	tree.tree_root = root
	tree.active = true


func _process(delta: float) -> void:
	elapsed += delta
	# 0 shows walk, 1 shows idle; values between blend the two.
	$Hero/AnimationTree.set("parameters/blend/blend_amount", 0.5 + 0.5 * sin(elapsed))
