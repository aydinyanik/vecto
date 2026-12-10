"""3D layers, solids, lights, cameras and perspective objects through the desktop's own Camera / 3D and Perspective
commands (API-025)."""

import time


class Scene:
    """Spatial edits on explicit IDs (API-025).

    Spaces are explicit: ``local`` poses are the authored base in the parent's space (pixels, degrees), and
    ``artboard_origin`` and ``move`` deltas are artboard 3D space (pixels; the implicit front camera looks along +z).
    Camera, light, catcher, solid, 3D Layer and perspective parameters are ordinary properties: describe, edit and key
    them with ``document.properties``. Each edit records one undo step (``history``); refusals change nothing; the
    caller's selection never changes except by ``create``, which selects what it created as the desktop does.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def _edit(self, kind, params, expected, options):
        params.update(kind=kind, expected=self._state(expected))
        return self.connection.mutate("scene_edit", params, **options)

    def describe(self, targets: list[str] | None = None, *, artboards: list[str] | None = None):
        """Artboards ``{id, name, active, output_camera}`` (null = implicit front camera) and spatial items ``{id,
        name, artboard, parent, roles, spatial, local {position, rotation, scale}, artboard_origin}`` with ``camera``,
        ``area_light``, ``shadow_catcher``, ``layer_3d``, ``perspective`` and ``solid`` summaries. With ``targets``
        exactly those nodes; else every spatial node of ``artboards`` (default: the active one). Side-effect free."""
        params = {}
        if targets:
            params["targets"] = list(targets)
        if artboards:
            params["artboards"] = list(artboards)
        return self.connection.call("scene_describe", params)

    def create(self, kind: str, *, mode: str = "selection_aware", references: list[str] | None = None,
               primary: str | None = None, animation: str = "preserve_current", expected: dict | None = None,
               **options):
        """Create a ``camera``, ``area_light``, ``shadow_catcher``, ``perspective_grid``, ``perspective_plane`` or
        ``perspective_assembly`` with the creation insertion modes relative to explicit references (3D Layers:
        ``document.create.object("layer_3d")``)."""
        params = {"kind": kind, "mode": mode, "references": list(references or []), "primary": primary,
                  "animation": animation, "expected": self._state(expected)}
        return self.connection.mutate("scene_create", params, **options)

    def make_3d(self, targets: list[str], *, expected: dict | None = None, **options):
        """Make 3D: solid tags on filled objects (loose roots share one new 3D Layer). Ineligible or locked targets
        refuse the call."""
        return self._edit("make_3d", {"targets": list(targets)}, expected, options)

    def remove_3d(self, targets: list[str], *, expected: dict | None = None, **options):
        """Remove 3D: the targets' solid tags (their 3D switch and placement stay)."""
        return self._edit("remove_3d", {"targets": list(targets)}, expected, options)

    def set_output_camera(self, camera: str | None, *, artboard: str | None = None, expected: dict | None = None,
                          **options):
        """Make ``camera`` its artboard's output camera, or with ``None`` return the active artboard to the implicit
        front camera. No step when it already is."""
        params = {"camera": camera}
        if artboard is not None:
            params["artboard"] = artboard
        return self._edit("output_camera", params, expected, options)

    def place_shadow_catchers(self, catchers: list[str], placement: str, *, around: list[str] | None = None,
                              expected: dict | None = None, **options):
        """Place catchers on the ``under``/``behind``/``left``/``right``/``top`` face of the box around ``around``
        (3D objects; default every 3D object of the catcher's artboard). Keys follow active tracks and Auto Key."""
        return self._edit("place_catchers", {"catchers": list(catchers), "placement": placement,
                                             "around": list(around or [])}, expected, options)

    def set_environment_image(self, layers: list[str], image: str | None, *, expected: dict | None = None,
                              **options):
        """The 3D Layers' environment image (a still image object of the document; ``None`` clears it)."""
        return self._edit("environment_image", {"layers": list(layers), "image": image}, expected, options)

    def export_describe(self, layer: str):
        """File > Export 3D Layer settings of one 3D Layer: ``settings`` (each ``id``, ``label``, ``section``,
        ``value`` and ``choices``), the last export's ``status`` (idle|exporting|exported|failed|cancelled),
        ``path``, ``message``, ``warnings`` and ``progress``; ``alembic_export`` tells whether this build writes
        Alembic. Edit the settings as ordinary ``layer_3d_export.*`` properties (not animated). Side-effect free."""
        return self.connection.call("layer_3d_export_describe", {"layer": layer})

    def export_alembic(self, layer: str, path: str, *, wait: bool = True, timeout: float = 3600,
                       expected: dict | None = None, **options):
        """File > Export 3D Layer as a desktop job: write the 3D Layer over its export frame range to the absolute
        ``.abc`` ``path`` with its Export tab settings (camera, meshes, particles as points, trails as curves,
        Dense Point Clouds as points, lights/cards/splats/catchers as nulls). An existing file is replaced when the
        export finishes. With ``wait`` returns the job's final record (``status`` completed|failed|cancelled,
        ``path``, ``warnings``)."""
        params = {"layer": layer, "path": path, "expected": self._state(expected)}
        submitted = self.connection.mutate("layer_3d_export", params, **options)
        if not wait or "job_id" not in submitted:
            return submitted
        deadline = time.monotonic() + timeout
        while True:
            result = self.connection.call("job", {"job_id": submitted["job_id"]})
            if result["status"] in ("completed", "failed", "cancelled"):
                if result["status"] == "failed":
                    raise RuntimeError(result.get("message") or "3D Layer export failed")
                return result
            if time.monotonic() >= deadline:
                raise TimeoutError(f"3D Layer export {submitted['job_id']} did not finish")
            time.sleep(0.05)

    def move(self, targets: list[str], delta: dict, *, expected: dict | None = None, **options):
        """Move in 3D by ``{"x", "y", "z"}`` artboard-space pixels (the 3D viewport's Move gesture). A z move needs
        the object's 3D switch on; keys follow active tracks and Auto Key at the playhead."""
        return self._edit("move", {"targets": list(targets), "delta": dict(delta)}, expected, options)

    def rotate(self, targets: list[str], axis: dict, degrees: float, *, pivot: dict | None = None,
               expected: dict | None = None, **options):
        """Rotate in 3D by ``degrees`` about the artboard-space ``axis`` ``{"x", "y", "z"}`` through ``pivot``
        (artboard space; default: the first target's origin), as the 3D viewport's rotation rings (at most 36000 degrees).
        Positive turns follow authored Rotation (about z, +x towards +y). Out-of-plane turns need the object's 3D switch on; keys follow
        active tracks and Auto Key at the playhead."""
        params = {"targets": list(targets), "axis": dict(axis), "degrees": degrees}
        if pivot is not None:
            params["pivot"] = dict(pivot)
        return self._edit("rotate", params, expected, options)

    def scale(self, targets: list[str], factors: dict, *, pivot: dict | None = None, expected: dict | None = None,
              **options):
        """Scale in 3D by positive ``factors`` ``{"x", "y", "z"}`` along the artboard axes (missing ones stay 1) about
        ``pivot`` (artboard space; default: the first target's origin), as the 3D viewport's scale handles. A rotated
        object keeps its Rotation (each local axis takes its new length); keys follow active tracks and Auto Key."""
        params = {"targets": list(targets), "factors": dict(factors)}
        if pivot is not None:
            params["pivot"] = dict(pivot)
        return self._edit("scale", params, expected, options)
