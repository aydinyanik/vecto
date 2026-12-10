# Controls: the face has a "squint" slider that blends its poses. Game code sets it.
extends Node2D

var elapsed := 0.0
var released := false


func _ready() -> void:
	for control in $Face.get_control_names():
		print(control, " ", $Face.get_control_range(control))
	$Face.play("faces")


func _process(delta: float) -> void:
	elapsed += delta
	if elapsed < 1.5:
		# 0 is the neutral face, 1 the full squint; values are clamped to the range.
		$Face.set_control("squint", 0.5 + 0.5 * sin(elapsed * 3.0))
	elif not released:
		released = true
		$Face.clear_control("squint")  # back to what the Action plays
