# Draw Order

**Draw Order** in Vecto moves a part of a character in front of or behind its other parts over
time: for example a sword that passes behind the body in the middle of a swing and comes back
in front at the end.

In Vecto it is a row in Attributes > General on every part, Group or Bone inside a defined
character. The number counts parts: −1 draws the part one part further back, 2 draws it two
parts further forward. A Group or a Bone moves everything inside it together. Keys switch the
value at the key's frame (Step), never in between.

- The export writes each part as a slot, in the order of Vecto's Object Manager, and a list of
  the parts with a Draw Order. Keyed Draw Orders become tracks.
- Each frame the runtime sorts the slots with the same rule Vecto's canvas uses (shared code),
  so the game draws the parts in the order Vecto drew them.
- Under the mixer (crossfades, several Actions, AnimationPlayer, AnimationTree) Draw Order
  switches like an Action's other on/off values: at the middle of a crossfade, never as a
  blend.
- Draw Order and [In Front](14-in-front.md) work together. Draw Order orders whole parts; In
  Front orders the folds inside one Live Mesh part.

## In the Godot node

A character with Draw Order draws each slot as its own canvas item, so it costs one more draw
call per slot than a character without it. When a pose changes the order, the node sets the
items' draw indices again; a pose with the same order changes nothing.

`get_slot_draw_order()` returns the slot names back to front as the node draws them now, for
checks and debugging.

## Limits

- A Draw Order counts all parts of the character, also parts hidden in the export or left out
  of it; the export report then shows the Draw Order row as Converted.
- Parts inside a part (the drawings of a Drawing Layer) have no Draw Order of their own.
- Values are whole numbers from −99 to 99. A part never moves past the first or the last part.
