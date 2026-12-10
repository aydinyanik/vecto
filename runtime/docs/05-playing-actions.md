# Playing Actions

There are three ways to play Actions. Use one of them per node at a time:

| Way | Use it for |
|---|---|
| [Simple playback](#simple-playback) | One Action at a time. |
| [The mixer](#the-mixer) | Crossfades, queues and layered Actions, driven from code. |
| [AnimationPlayer](#animationplayer) and [AnimationTree](#animationtree) | Godot's own animation tools: state machines, blend spaces, cut scenes. |

## Simple playback

`action` names the Action and `time` is the play position in seconds. `play()` starts
playing, `stop()` stops and rewinds, `is_playing()` tells whether it plays, and `speed`
scales the rate (1 is the authored speed). An Action that does not loop stops on its last
frame; a looping one plays until it is stopped.

Changing `action` rewinds to the start. Setting `action` or `time` is a seek: it fires no
events.

<!-- snippet: godot/examples/playback/playback.gd -->
```gdscript
func _ready() -> void:
	hero.speed = 2.0  # twice the authored speed
	hero.play("idle")  # idle does not loop: it stops on its last frame


func _process(_delta: float) -> void:
	if hero.action == "idle" and not hero.is_playing():
		hero.speed = 1.0
		hero.play("walk")  # walk loops until it is stopped
	if hero.action == "walk" and hero.time > 1.5:
		hero.stop()  # stops and rewinds to the start of walk
```

## The mixer

The mixer has numbered **tracks**, 0 to 63. Each track plays one Action at a time and has a
queue, a weight, a time scale, a loop flag and an additive flag. Higher tracks blend over
lower ones by their weight.

- `play(action, track, mix)` starts an Action on a track and crossfades from what the track
  showed over `mix` seconds. A `mix` of -1 uses the time set for that pair of Actions with
  `set_mix_time`, otherwise `set_default_mix_time` (0 at first).
- `queue(action, track, mix)` plays an Action when the current one ends; a looping Action
  ends at the end of its cycle.
- `clear_track(track, mix)` empties the queue and fades the track out.
- `set_track_weight`, `set_track_time_scale`, `set_track_loop` and `set_track_additive`
  change a track. An additive track adds its Actions' movement to the tracks below: position
  and rotation add their offset from the first key, scale and stretch multiply by their ratio
  to it (a "breathe" Action scaling the chest 1.0 to 1.05 makes any chest up to 5 % larger).

A crossfade keeps the outgoing Action playing while it fades out, with the same smooth
curve Vecto's clip crossfades use.

<!-- snippet: godot/examples/mixer/mixer.gd -->
```gdscript
func _ready() -> void:
	hero.set_default_mix_time(0.2)  # every crossfade takes 0.2 s ...
	hero.set_mix_time("walk", "idle", 0.5)  # ... except walk to idle
	hero.play("walk", 0, 0.0)  # track 0, no fade-in
	hero.queue("idle")  # starts when the current walk cycle ends

	# Track 1 adds idle's movement on top of track 0, at half strength.
	hero.set_track_additive(1, true)
	hero.set_track_weight(1, 0.5)
	hero.play("idle", 1, 0.0)
```

`play(action)` with only a name uses simple playback, unless the node's **Mixing** group
holds a Mix Times row or a Default Mix Time above 0: then it plays through the mixer, so a
change of Action crossfades by those times (the Action already playing continues). A track
other than 0, a mix of 0 or more, or any mixer call switches to the mixer; the first mixer call carries the Action and
time already showing into track 0. While the mixer is in use, `action` and `time` report
track 0. Setting either, or `stop()`, returns to simple playback.

The mixer belongs to the loaded character: assigning another character, or a reimport,
resets it.

### Mix times without code

The **Mixing** group in the inspector sets crossfade times on the node:

- **Default Mix Time**: seconds for every change of Action without its own row (0 switches
  at once). It is the same value as `set_default_mix_time`.
- **Mix Times**: Godot's list editor (Add Element, drag to reorder, the element menu). Each
  row has **From** and **To** drop-downs of the character's Actions (empty is an empty
  track) and a **Time** in seconds, for example walk to run 0.2 s and run to idle 0.4 s. A
  later row wins on a repeated pair.

The scene saves them, and the node gives them to the mixer whenever the character loads,
also after every reimport. To share one set of mixes between levels, save the character as
its own scene and instance it. `set_mix_time` calls from code still work until the next
load. A row naming an Action the file no longer has keeps its text, and the Scene dock
shows a warning.

## AnimationPlayer

`VectoCharacterData.get_animation_library()` returns an `AnimationLibrary` with one Animation
per Action. Each Animation has the Action's length, its frame step and its Loop, and a method
track for its events. Put the AnimationPlayer under the `VectoCharacter` node: its default
root node (`..`) is then the character.

Without a script: pick the player in the character's **Animation Player** property. When
the scene enters the tree, in the editor and in the game, the node adds its Actions to that
player as its global library, with track paths from the player's Root Node, so a child or a
sibling player both work (also with autoplay). The library is taken out while the editor
saves, so the scene file never holds a copy. A player that already has a global library of
its own gets nothing, and the Scene dock shows a warning.

The library is made when you ask for it and is not saved in scenes, so with a script one
line adds it to the player:

<!-- snippet: godot/examples/animation_player/animation_player.gd -->
```gdscript
func _ready() -> void:
	# The one line that gives the player the character's Actions as Animations.
	$Hero/AnimationPlayer.add_animation_library("", $Hero.character.get_animation_library())
	$Hero/AnimationPlayer.play("walk")
```

The Animations key the node's properties `actions/<key>/time` and `actions/<key>/weight`.
When an AnimationPlayer or AnimationTree writes them, the node hands its pose to them: its
own playback and the mixer stop. Setting `action` or `time`, `play()` or a mixer call takes
the pose back.

## AnimationTree

An AnimationTree uses the same library. Each Action's weight in the tree becomes its share
of the pose, so blend nodes such as Blend2 mix Actions as the core mixer does.

<!-- snippet: godot/examples/animation_tree/animation_tree.gd -->
```gdscript
func _ready() -> void:
	var tree: AnimationTree = $Hero/AnimationTree
	tree.add_animation_library("", $Hero.character.get_animation_library())
```

<!-- snippet: godot/examples/animation_tree/animation_tree.gd -->
```gdscript
func _process(delta: float) -> void:
	elapsed += delta
	# 0 shows walk, 1 shows idle; values between blend the two.
	$Hero/AnimationTree.set("parameters/blend/blend_amount", 0.5 + 0.5 * sin(elapsed))
```

Limits of the AnimationTree path (from the addon's checks in Godot 4.7):

- Add2 and Add3 nodes blend as ordinary shares, not additively.
- The same Action on both sides of a crossfade (a transition to itself) plays at the
  weighted mean of the two times.
- No RESET Animation is made. A blend from nothing starts from the setup pose.
