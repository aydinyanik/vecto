# Events

An event is a named key in an Action, for example a `footstep` on the frame a foot lands.
Each event carries an integer, a number and a text; a key may override the values its event
definition gives.

The node's signal `event(name, integer, number, text)` fires when playback passes an event
key: once per pass, across loops, on every mixer track and during crossfades.

<!-- snippet: godot/examples/events/events.gd -->
```gdscript
func _ready() -> void:
	$Hero.event.connect(_on_event)
	$Hero.play("walk")


func _on_event(event_name: String, _integer: int, _number: float, text: String) -> void:
	if event_name == "footstep":
		footsteps += 1
		$Counter.text = "Footsteps: %d (last foot: %s)" % [footsteps, text]
```

## Rules

- **Seeks fire nothing.** Setting `time` or `action` jumps without firing the keys in between.
- **Crossfades.** An Action on the mixer fires while its weight (the track's weight times its
  share of the crossfade) is at least the **event threshold**, 0 to 1, default 0.5. So the
  side that shows at least half fires. `set_event_threshold(0.0)` fires both sides.
- **AnimationPlayer and AnimationTree.** Each Animation of the library has a method track that
  emits the same signal, under the same threshold rule.
- **Level of detail.** Events always fire on the frame that passes their key, also while the
  node poses less often or is paused off screen
  ([Performance and level of detail](15-performance-and-level-of-detail.md)).

## Making events in Vecto

An event belongs to an Action in Vecto: name, frame, integer, number and text. In this version
events are added through Vecto's Python API, which also has Events from Markers (one event per
timeline marker). The event list in Vecto's interface is not available yet
([Not yet available](18-not-yet-available.md)).
