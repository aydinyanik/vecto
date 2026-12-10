# Create and animate your first shape

By the end of this tutorial you will have a **blue rectangle that moves horizontally**,
an editable animation in a new Vecto document, and a PNG of the halfway frame.
You will learn how to create artwork, set its properties, add keys, and render a frame.

The script creates a new document tab. It leaves your existing project open and
writes `rectangle-frame-30.png` into the directory where you run the script
(replacing that file if it already exists). The new project is not saved automatically.

## 1. Open Vecto and install the client

Open one Vecto desktop and enable **Settings → Python & MCP**. From the repository root, install the Python client into
your Python environment:

```sh
python -m pip install ./python/vecto
```

`vecto.connect()` automatically selects the sole running desktop. You do not need
to look up a launch ID or process ID, even after restarting Vecto.

## 2. Run the example

[Download the complete script](examples/animated_rectangle.py), or use the copy in
this checkout:

```sh
python docs/sdk/pages/examples/animated_rectangle.py
```

Use `--output /your/output/folder/frame.png` to choose another existing directory.
The script prints the rectangle's ID, its sampled position at frame 30 and the PNG location.

<!-- example: animated_rectangle -->

## 3. Understand the script

### Connect and open a working document

`vecto.connect()` attaches a Session to the sole running desktop; the `with` block detaches when the
script finishes. `session.new_document()` opens a new project tab and returns its Document;
`doc.active_artboard` is the Artboard new objects are created on.

### Create an editable rectangle

`board.create(vecto.Rectangle, ...)` runs the desktop's creation command and returns the new
node as a `vecto.Rectangle`. Keyword arguments are its typed attributes: `width` and `height`
set the size, and `position=(120, 160)` sets both position components. A full registry address
such as `"appearance.base.fill.color"` works too; `vecto.Color.srgb` makes a straight sRGB color.
Creation and its values are **one** undo step.

### Add two keyframes

`rect.key("position.x", frame=..., value=...)` inserts a key at an explicit frame without moving
the playhead. Both keys use linear interpolation, so at frame 30 the rectangle is halfway:
`rect.at(30).position_x` reads that sampled value (`320`). `rect.position_x` without `at` reads
the authored base value.

Frames are timeline frames, not seconds. In Vecto, select the rectangle and scrub between
frames 0 and 60 to see the motion.

### Render a frame

`doc.render(30, max_size=512)` submits a background render and returns a Job; `wait()` returns
the preview, whose `png` bytes the script writes to disk. Rendering samples frame 30 without
moving the desktop playhead.

## 4. Make it your own

- **Change the size:** change `width=120, height=80`.
- **Change the color:** edit the `vecto.Color.srgb(...)` components (0 to 1).
- **Move vertically:** key `"position.y"` instead of `"position.x"`.
- **Extend the motion:** move the second key to frame 120 and render frame 60 for the midpoint.

Rerunning the script opens another new project tab. To keep an animation, save that
tab from Vecto. Use Undo in the new document to reverse the edits, one command at a time.

## If more than one Vecto desktop is open

Automatic connection refuses to guess which desktop to edit. Close the extra instances,
or list the available launches and pass the intended launch ID explicitly:

```sh
python -c "import vecto; print([(launch.id, launch.pid) for launch in vecto.instances()])"
python docs/sdk/pages/examples/animated_rectangle.py YOUR_LAUNCH_ID
```

In your own script, use `vecto.connect(launch)` with an `Instance` returned by
`vecto.instances()`, or `vecto.connect("launch-id")`. Launch IDs change after restart;
the process ID is only a diagnostic aid and is not a connection argument.

## If a command fails

No reachable desktop raises `VectoError` with code `instance_unavailable`: open Vecto
and enable **Settings → Python & MCP**. Multiple running desktops raise
`instance_ambiguous`: choose one explicitly as above. Discovery advertisements are
verified by a read-only connection handshake. Stale records with missing or refused
endpoints are ignored; other failures (including timeouts) propagate. Explicit selection
never falls back to another desktop.

The Session passes the document state it last saw to every edit. If you change the same
document in the desktop between two script steps, the edit raises `StaleState` and nothing
is applied; call `session.refresh()` before continuing. A refused edit raises `Refused` with
a machine-readable `code`. `OutcomeUnknown` means the reply was lost and the edit may already
have happened: inspect `session.operation(error.operation_id)` instead of repeating it.

This example runs against a real desktop in the SDK documentation test
(`tests/automation_sdk_docs_test.py`).

Next: [classes, properties and the document hierarchy](object-model.md).
