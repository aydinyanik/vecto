# Plays the character of character.tscn when the scene runs (not in the editor).
extends Node2D


func _ready() -> void:
	$Hero.play()
