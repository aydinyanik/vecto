# Events: the walk Action carries "footstep" events. Each one updates a counter.
extends Node2D

var footsteps := 0


func _ready() -> void:
	$Hero.event.connect(_on_event)
	$Hero.play("walk")


func _on_event(event_name: String, _integer: int, _number: float, text: String) -> void:
	if event_name == "footstep":
		footsteps += 1
		$Counter.text = "Footsteps: %d (last foot: %s)" % [footsteps, text]
