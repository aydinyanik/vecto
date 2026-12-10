# Bounds, clips and attach points: a blade rides the Arm's "Hand Tip" attach point while the
# Arm swings, and a probe asks which bounds shape (a hitbox drawn as a Guide in Vecto) is under
# it. The visor's glass is clipped by its mask; the node does that by itself.
extends Node2D

var last_hit := ""


func _ready() -> void:
	var follower := VectoBoneFollower.new()
	follower.target = "Hand Tip"
	$Hero.add_child(follower)
	var blade := Polygon2D.new()
	blade.polygon = PackedVector2Array([Vector2(0, -2), Vector2(30, 0), Vector2(0, 2)])
	follower.add_child(blade)
	$Hero.play("swing")


func _process(_delta: float) -> void:
	var part: String = $Hero.hit_test_bounds($Probe.global_position, VectoCharacter.SPACE_GLOBAL)
	if part != last_hit:
		last_hit = part
		print("Under the probe: ", part if part != "" else "no bounds")
