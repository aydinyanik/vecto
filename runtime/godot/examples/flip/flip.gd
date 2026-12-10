# Flip: the arm moves left and right and points where it goes.
extends Node2D

var direction := 1.0


func _ready() -> void:
	$Arm.play()


func _process(delta: float) -> void:
	$Arm.position.x += direction * 120.0 * delta
	if $Arm.position.x > 700.0 or $Arm.position.x < 260.0:
		direction = -direction
	# Mirror the whole character about its origin while it moves to the left.
	$Arm.flip_h = direction < 0.0
