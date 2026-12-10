# Exporting a character from Vecto

## Make the character

1. In Vecto, put everything that belongs to the character under one Group or Bone: its
   Bones, Groups, shapes, images, Drawing Layers and constraint tags.
2. Right-click that root and choose **Define Character**. A defined character is what Vecto
   exports as a game character.
3. Give the character its **Actions**: an Action is an animation source whose **Action of**
   is the character's root or an object inside it. Each Action keeps its Loop setting.
4. In **Attributes › Object**, the root shows a **Game Export** section:
   - **Output Name**: the file name; empty uses the root's name.
   - **Atlas Scale**: atlas pixels per document unit, 0.1 to 8 (default 1).
   - **Padding**: transparent pixels around each picture in the atlas, 0 to 64 (default 2).

These settings are saved with the document and are not animated.

## Export

Choose **Render › Export Game Character…**. The window lists:

- **Character** and **Folder** (an existing folder);
- the number of report rows of each status;
- the report itself: one row per part, binding, constraint, Action and other feature of the
  character. A row's check box leaves that row out of this export (not saved);
- for the selected row, the reason, and **Locate** to select the object in Vecto.

**Check Again** builds the report again after you change the document. **Export** writes the
files. After an export the window lists the written files and, under them, the result of the
runtime check.

### Report statuses

| Status | Meaning | Example |
|---|---|---|
| **Live** | The game evaluates it the way Vecto does. | An IK Chain follows a target the game moves. |
| **Converted** | Exported in another form that gives the same or nearly the same picture. The row states the measured difference. | A vector shape becomes an atlas image. |
| **Baked** | Sampled into keys for each Action. It plays back, but no longer reacts to the game. | An Attach tag becomes position keys. |
| **Refused** | Cannot be represented. The export is blocked until you change it or leave the row out. | A Rig Binding whose Triangles count is animated. |
| **Not in output** | Outside the character or of no use to a game. Ignored, with a note. | A camera, video footage. |

A Refused row says why and what to do now. Rows that need a later version of the runtime say
"exports in a later version".

### The files

For a character with the Output Name `hero` at Atlas Scale 1, the export writes:

| File | Content |
|---|---|
| `hero.vchar` | The binary character. Ship this file. |
| `hero.vchar.json` | The same content as JSON, for reading and debugging. |
| `hero@1x_0.png` | The atlas page. Pixels are premultiplied by alpha. |

Existing files are replaced only when you allow it, and only after all new files are ready.

### The runtime check

Every export loads the written file with the game runtime, poses it at every whole frame of
every Action, and compares the result with Vecto's own evaluation. The report's last line
gives the result, for example:

```text
Checked against the runtime: largest difference 0.00002 units (frame 14 of walk).
```

When the difference is larger than allowed, the line says so.

## Export from the command line

`vecto-cli export-character` runs the same export without the desktop application, for
example in a build step. These lines are from Vecto's command-line documentation:

```sh
# Every Game Character, into the document's folder, replacing earlier exports.
vecto-cli export-character project.vecto --all --overwrite

# The preflight report of two characters as JSON; nothing is rendered or written.
vecto-cli export-character project.vecto --character hero --character villain --dry-run --json

# A build step: one folder, a saved JSON result.
vecto-cli export-character project.vecto --all --output-dir ./game/characters --overwrite --report ./characters.json
```

- `--character NAME_OR_ID` picks a character (repeatable); `--all` picks every one. Without
  either, the document must hold exactly one.
- `--output-dir` must exist; the default is the document's folder.
- Leaving rows out is a desktop choice, so the command line exports with every row.
- Rendering needs a hardware GPU. There is no macOS version of the command.

Exit codes: **0** every selected character was exported; **2** an argument, loading or
planning problem; **3** a rendering or writing failure, or a runtime check that did not pass;
**4** Refused rows blocked at least one character; **130** cancelled.

## Converting and inspecting files

The runtime's `vchar` tool works on exported files without Vecto:

```sh
vchar convert hero.vchar.json hero.vchar
vchar pose hero.vchar walk 12 --vertices
```

`convert` turns either form into the other. `pose` prints node transforms (and, with
`--vertices`, the drawn vertices) of an Action frame; it also takes `--target`, `--control`
and `--deformation` like the node does.
