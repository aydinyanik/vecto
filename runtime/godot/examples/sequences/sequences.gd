# Drawing Layer sequences: the face's mouth is a Drawing Layer whose drawings change on the
# exposures of the "face Clip" Action. Nothing extra is needed: playing the Action swaps them.
extends Node2D


func _ready() -> void:
	$Face.play("face Clip")


func _process(_delta: float) -> void:
	if not $Face.is_playing():
		$Face.play("face Clip")  # the Action does not loop; start it again
