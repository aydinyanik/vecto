# Not yet available

These are planned but not built in this version. Do not rely on them.

## In the Godot addon

- **Release downloads.** There is no published release and no listing in Godot's Asset
  Library yet. Build the addon from source ([Installing](02-installing.md#building-from-source)).
- **Platforms other than Windows.** Configured, not built or tested
  ([Installing](02-installing.md#what-is-verified)).
- **Editor tools.** No preview of crossfades in the editor, and no Godot nodes placed inside
  the character's draw order.
- **Draw-order keys** (an Action that changes the order of parts).
- **Several atlas pages and scale variants.** A character must fit one page of at most 4096
  pixels; a larger one is refused at export.

## In Vecto's export

- **Keyed Curve Follow widths**: a Curve Follow binding exports (Live), but an Action that keys
  its Start or End Width, its Influence or a Bone's joint shape is refused. (Delta Mush exports
  as Corrections.)
- **Two-driver corrections** (shoulder and elbow fitted together) are not fitted.
- **Game Preview in Vecto**: playing the exported file inside Vecto with a drift overlay, and
  previewing Action blends.
- **Interface for some settings and data.** The **Deformation** and **Tolerance** settings of
  the export, and the drift column in the export report, are not in Vecto's interface yet; set
  Deformation and Tolerance through Vecto's Python API. Events have no list in the interface
  yet; add them through the Python API.
- Physics bodies that follow a cached simulation are refused.

## Not planned

- A vector attachment kind (tessellated flat-colour shapes) is reserved in the format and not
  planned: all artwork is rendered to the atlas.
