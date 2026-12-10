# A character placed in the scene, and a second one made from code.
extends Node2D


func _ready() -> void:
	# The Hero node in the scene has its character and action set in the inspector.
	$Hero.play()

	# The same character from code: load the imported file and give it to a new node.
	var data: VectoCharacterData = load("res://characters/cutout_minimal.vchar")
	var friend := VectoCharacter.new()
	friend.character = data
	friend.position = Vector2(276, -213)
	friend.scale = Vector2(3, 3)
	add_child(friend)
	friend.play("walk")
