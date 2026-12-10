# What the addon is

Vecto is a vector design and animation application. In Vecto you build a character from
shapes, Bones, Groups and Drawing Layers, rig it with constraints and bindings, and animate
it with **Actions**. You then export it as a `.vchar` file.

The Godot addon plays that file in your game. It adds two classes:

- **`VectoCharacterData`**: the resource Godot makes when it imports a `.vchar` file. It
  holds the character and its atlas pages (the textures).
- **`VectoCharacter`**: a `Node2D` that draws and plays one character. Many nodes can share
  one `VectoCharacterData`.

## What runs where

The addon contains the Vecto character runtime, a C++ library without Godot types. The
runtime does all the work that makes the character move:

- it plays Actions and blends them in its mixer;
- it runs the constraints (IK chains, aims, limits and others) and secondary motion
  (springs, delays, spring chains);
- it deforms meshes: Live Mesh, pose-driven corrections or plain skinning;
- it fires events.

Godot only draws the result: one textured mesh per atlas page and blend mode. The runtime
uses Vecto's own rig and solver code, so the game moves the character as Vecto does.
Every Vecto export compares the runtime with Vecto and writes the result into its report
([Exporting a character from Vecto](03-exporting-from-vecto.md)).

## Artwork is an image

Every drawable part of the character is rendered once, at its rest pose, into a texture
atlas. Vecto's brushes, gradients, effects and paint therefore look the same in the game.
The cost: the picture has a fixed resolution. A part that a mesh deforms stretches as an
image, while Vecto would draw the deformed vector shape again. The export report states how
far the two outlines move apart.

## Words used in this manual

| Word | Meaning |
|---|---|
| Action | One animation of the character, for example `walk`. |
| Bone | A rig node with a length. Bones and Groups are the character's **nodes**. |
| Slot | A place in the draw order that shows one attachment (a picture or a mesh). |
| Event | A named key in an Action, for example `footstep`, that the game receives. |
| Target | A node a constraint follows. The game can move it, for example an IK hand target. |
| Control | A named slider or 2D region the game sets, for example `blink`. |
