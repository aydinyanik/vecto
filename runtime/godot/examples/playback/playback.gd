# Simple playback: one Action at a time, with speed, stop and the end of a one-shot Action.
extends Node2D

@onready var hero: VectoCharacter = $Hero


func _ready() -> void:
	hero.speed = 2.0  # twice the authored speed
	hero.play("idle")  # idle does not loop: it stops on its last frame


func _process(_delta: float) -> void:
	if hero.action == "idle" and not hero.is_playing():
		hero.speed = 1.0
		hero.play("walk")  # walk loops until it is stopped
	if hero.action == "walk" and hero.time > 1.5:
		hero.stop()  # stops and rewinds to the start of walk
