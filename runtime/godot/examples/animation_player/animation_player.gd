# An AnimationPlayer plays the character's Actions. It is a child of the VectoCharacter node,
# so its default root node ("..") is the character.
extends Node2D


func _ready() -> void:
	# The one line that gives the player the character's Actions as Animations.
	$Hero/AnimationPlayer.add_animation_library("", $Hero.character.get_animation_library())
	$Hero/AnimationPlayer.play("walk")
