# An IK target: the arm's hand_ik node follows a point that moves in a circle.
extends Node2D

var elapsed := 0.0


func _ready() -> void:
	print("Targets this character takes: ", $Arm.get_target_names())


func _process(delta: float) -> void:
	elapsed += delta
	$Goal.position = Vector2(560, 270) + Vector2(cos(elapsed), sin(elapsed)) * 60.0
	# Targets are given in the character node's own space.
	$Arm.set_target("hand_ik", $Arm.to_local($Goal.global_position))
