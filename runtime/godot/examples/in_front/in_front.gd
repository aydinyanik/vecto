# In Front: the forearm folds back over the upper arm. Its keyed In Front decides whether the
# fold draws behind or in front; a crossfade between the two Actions flips it on the way.
extends Node2D


func _ready() -> void:
	$Arm.play("behind", 0, 0.0)
	$Arm.queue("front", 0, 0.3)
