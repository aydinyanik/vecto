# Drawing Layer sequences

A Vecto **Drawing Layer** holds drawings (cels), for example mouth shapes or hand poses, and
shows them on **exposures**. In the game it becomes one slot holding a **sequence**: every cel
is rendered alone into the atlas (identical pictures share one region), and each Action's
exposures become a step track that picks the cel.

Nothing extra is needed in Godot. Playing the Action swaps the drawings on their frames:

<!-- snippet: godot/examples/sequences/sequences.gd -->
```gdscript
func _ready() -> void:
	$Face.play("face Clip")
```

## Rules

- Holds, repeated cels, blank exposures and gaps play exactly as in Vecto. A gap or a blank
  shows nothing.
- An Action that has no exposures for a layer holds the layer's rest cel during it.
- Cels do not blend. In a crossfade the incoming Action's cel shows from the middle of the
  fade (weight 0.5) on, as in Vecto's overlapping clips. Additive tracks do not change cels.
- A layer with one cel that no Action changes exports as a plain picture.
- An Action can also switch the drawing by keying the layer's **Show drawing** in Vecto (the
  hand shows "Open", then "Fist" from frame 6 of "punch"). The game switches on the same
  frames; a Follow Timing key goes back to the Action's exposures. A skin that lists the slot
  still decides over these keys, as in Vecto.

## In Vecto

Exposures belong to an Action's own clip: use **Create Clip** to move a Drawing Layer's
timeline exposures into an Action. Show drawing keys inside an Action export too; the Drawing
Layer's row in the export report names the Actions that key it. The export refuses, with a
reason: a Show drawing key that picks a drawing which is not the layer's own, a live shape
tween (bake it to drawings first), a Rig Binding that moves the layer or its cels, and keys on
the layer's own transform (put the layer in a Group and key the Group).

## Skins and slots

Each Drawing Layer is a **slot**: its drawings are the choices for one place, such as three
hats. A **skin** is a named outfit made in Vecto (Game Export › Skins): it picks one drawing in
some slots. The node starts with the skin that was active in Vecto.

- `set_skin("knight")` shows exactly that skin; `set_skin("")` shows none. Each slot the skin
  lists shows the skin's drawing; other slots (a mouth that follows its exposures) are not
  affected.
- `add_skin("cape")` adds a skin over the ones shown, to build an outfit from several skins at
  runtime; where two skins name the same slot, the one added last wins. `reset_skins()` goes back
  to the starting skin, `clear_skins()` shows none, and `get_skins()` and `get_skin_names()` list
  the skins shown and all skins.
- `set_attachment("Hat", "Crown")` shows one drawing, by its name in Vecto, in one slot over the
  skins and the Actions, also a drawing that is in no skin; `clear_attachment("Hat")` removes it.
- `set_slot_color("Hat", Color(1, 0.4, 0.4))` tints a slot (the alpha changes its opacity);
  `clear_slot_color("Hat")` removes the tint.
- An Action that keys Active Skin in Vecto switches the skin while it plays; its key decides
  over the skin game code chose. In a crossfade the incoming Action's skin shows from the middle
  of the fade on.

All of them survive a reload of the character.
