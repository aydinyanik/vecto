# The mixer: crossfades, a queue and an additive track.
extends Node2D

@onready var hero: VectoCharacter = $Hero
var elapsed := 0.0
var faded_back := false


func _ready() -> void:
	hero.set_default_mix_time(0.2)  # every crossfade takes 0.2 s ...
	hero.set_mix_time("walk", "idle", 0.5)  # ... except walk to idle
	hero.play("walk", 0, 0.0)  # track 0, no fade-in
	hero.queue("idle")  # starts when the current walk cycle ends

	# Track 1 adds idle's movement on top of track 0, at half strength.
	hero.set_track_additive(1, true)
	hero.set_track_weight(1, 0.5)
	hero.play("idle", 1, 0.0)


func _process(delta: float) -> void:
	elapsed += delta
	if elapsed > 1.5 and not faded_back:
		faded_back = true
		hero.play("walk", 0, 0.3)  # crossfade from whatever track 0 shows
		hero.clear_track(1, 0.2)  # fade the additive track out
