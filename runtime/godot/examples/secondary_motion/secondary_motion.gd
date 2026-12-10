# Secondary motion: the hair swings when the game moves the head, not only from its Action.
extends Node2D

var elapsed := 0.0
var respawned := false


func _ready() -> void:
	print("Has secondary motion: ", $Head.has_secondary_motion())


func _process(delta: float) -> void:
	elapsed += delta
	# Moving the node is enough: the hair follows with its springs.
	$Head.position.x = 480.0 + sin(elapsed * 4.0) * 120.0
	if elapsed > 1.0 and not respawned:
		respawned = true
		respawn(Vector2(300, 270))


# After placing a character somewhere new, start its springs at rest. A jump longer than
# teleport_distance in one frame (set in the scene: 200) does this by itself.
func respawn(where: Vector2) -> void:
	$Head.position = where
	$Head.reset_secondary_motion()
