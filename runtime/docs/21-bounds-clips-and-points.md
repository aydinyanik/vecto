# Bounds, clips and attach points

Three things travel with a character beside its drawing. None needs a special mark in Vecto;
the export finds them in the defined character:

| In Vecto | In the game | Ask the node |
|---|---|---|
| A closed path with **Guide** on (Attributes › General) | a **bounds** shape: a hitbox that follows its Bone and is never drawn | `hit_test_bounds`, `is_point_in_bounds`, `hit_test_all` |
| A **Null** with no children | an **attach point**, named after the Null | `get_attach_point_transform`, a `VectoBoneFollower` |
| An object with **Clip children** over parts that move on their own | a **clip**: those parts draw only inside it | nothing: the node clips by itself |

The export report lists each one with its status and the reason (row **Bounds**, **Attach
point** or **Clip**).

## Hit tests against bounds

A bounds shape sits in the frame of the Bone or Group it hangs under in Vecto, so it turns and
stretches with that Bone. `hit_test_bounds(point, space)` returns the name of the first bounds
shape that contains the point, or `""`. `is_point_in_bounds(name, point, space)` tests one
shape. `hit_test_all` lists the drawn parts under the point first, then one entry of kind
`"bounds"` per bounds shape that contains it.

## Following a Bone or an attach point

Put a `VectoBoneFollower` under the character and give it the name of a Bone, a Group or an
attach point. Each frame it moves onto that target in the pose the player sees, taking its
rotation (`follow_rotation`, on by default) and, if you ask, its scale (`follow_scale`).
Whatever you put under the follower rides along. The example `bounds_and_points` hangs a blade
on the **Hand Tip** attach point and asks which hitbox is under a probe:

<!-- snippet: godot/examples/bounds_and_points/bounds_and_points.gd -->
```gdscript
func _ready() -> void:
	var follower := VectoBoneFollower.new()
	follower.target = "Hand Tip"
	$Hero.add_child(follower)
	var blade := Polygon2D.new()
	blade.polygon = PackedVector2Array([Vector2(0, -2), Vector2(30, 0), Vector2(0, 2)])
	follower.add_child(blade)
	$Hero.play("swing")


func _process(_delta: float) -> void:
	var part: String = $Hero.hit_test_bounds($Probe.global_position, VectoCharacter.SPACE_GLOBAL)
	if part != last_hit:
		last_hit = part
		print("Under the probe: ", part if part != "" else "no bounds")
```

`get_attach_point_transform(name, space)` gives the same frame without a node. Between
level-of-detail update frames the follower and every query read the pose that is drawn
([Performance and level of detail](15-performance-and-level-of-detail.md)).

## Clips

When a mask in Vecto clips parts that move on their own (a Bone, a Group or a Drawing Layer
inside it), the export keeps the mask as a shape and the game clips those parts as it draws
them. When nothing inside moves on its own, the export renders the clip into the picture
instead (row status **Converted**), which costs nothing in the game.

- **Cost.** A clipped part draws with a shader that tests each fragment against the mask's
  edges. It adds no draw call and no render target; the parts before and after a clipped part
  draw in separate batches, which can add one draw call per change between clipped and
  unclipped parts. The mask has at most 64 points, so the test stays short.
- **Edges** are smoothed over about one pixel.
- A clipped part counts as hit only inside its clip.

## Limits

- A mask whose path is keyed, a keyed **Clip children**, a clip inside another clip and a mask
  that cannot be flattened to 64 points are refused at export.
- An open Guide path is not exported (row **Guide**, *Not in output*).
- Attach points are every Null inside the character, Nulls with children (Groups) included;
  the character root is not one.
