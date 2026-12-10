# Troubleshooting

These are the known limits of this version, found while building and testing the addon.

## Installing and importing

**The editor crashes when I close it, the first time after adding the addon.** Godot 4.7
crashes on exit from the first editor run that registers this (or any tested) extension.
godot-cpp's own test suite sees the same crash. The extension is registered before the
crash, and later runs are normal: open the project again. For a headless import in a build
script, run `godot --headless --path <project> --import` twice and ignore the exit code of
the first run.

**A `.vchar.json` file does not load.** The JSON form is read by Windows and Linux editor
builds only. On macOS, Android, iOS and Web, and in exported games, use the binary `.vchar`.

**A character loaded from `.vchar.json` shows a thin dark fringe.** Atlas pages are
premultiplied. Importing the `.vchar` turns off the page's **Fix Alpha Border** import option;
a page used only by a `.vchar.json` keeps Godot's default (on). Turn it off in the page's
Import dock, or import the `.vchar` once.

**A file from another Vecto version does not load (`is_valid()` is false).** Before format 1.0
a runtime reads only its own `0.minor` format version. `get_load_error()` says why. Export the
character again with the Vecto version that matches the addon.

## Playing

**The AnimationPlayer has no animations.** The library is not saved in scenes. Add it with one
line of script, as in [Playing Actions](05-playing-actions.md#animationplayer):
`$Hero/AnimationPlayer.add_animation_library("", $Hero.character.get_animation_library())`.

**The mixer forgot its tracks.** The mixer belongs to the loaded character. Assigning a
character, or reimporting it, resets the tracks, queues and crossfades.

**A queued Action does not start after a seek.** Queues start only when playback moves
forward past the end of the current Action. Seeking or a negative time scale does not start
them.

**An additive track moves the character from the wrong place.** An additive track adds the
offset of its Actions from their **first key**. Key the reference pose on the Action's first
frame.

**An event fired on only one side of a crossfade.** That is the event threshold (default 0.5):
only an Action that shows at least half fires. Set `set_event_threshold(0.0)` to fire both.

## Targets, controls and level of detail

**An external target sits still.** Until game code sets it, an external target holds the place
its object had at export. If that object moved in Vecto's Actions, the game does not follow
it; set the target yourself.

**A control set while the character was off screen shows late.** With `pause_when_off_screen`,
a pose a control produces while the character is paused is drawn only once the old culling
rectangle becomes visible again.

**`pause_when_off_screen` pauses a character that is visible in a SubViewport.** The addon
tests its own viewport and the renderer's visibility notice. Split-screen setups with
SubViewports rely on the second, which has not been tested.

## Drawing

**Screen blend looks wrong where two screen parts overlap.** Screen reads Godot's screen
texture, so two overlapping screen parts in one run see the picture from before that run.
Add, multiply and screen blend are implemented but have not been compared against Vecto with
a sample yet.

**Fading a part's alpha in small steps shows banding.** Vertex tint is 8-bit (Godot's mesh color
format), so alpha keys are rounded to 1/255.

**A Corrections character differs from Vecto more than the report says during a crossfade.**
Crossfade poses are not part of the measured pose set. Use Live Mesh for close-up shots that
crossfade strongly bending Actions.
