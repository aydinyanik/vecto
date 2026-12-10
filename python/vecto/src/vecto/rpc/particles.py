"""3D GPU particle systems through the desktop's own Create › 3D Particles commands and particle inspector
(API-029)."""
import time



class Particles:
    """3D Particle Systems on explicit IDs (API-029).

    Each edit is one desktop command and one undo step (``history``); refusals change nothing; the caller's selection
    never changes except by ``create``, which selects the new object as the desktop does. Particle settings
    (``particles3d.*`` numbers, modes, colours, flags and the ``particles3d.event_source`` / ``change_target`` /
    ``emitter_source`` references; an Image emitter's ``particles3d.emitter_source`` is a still image or paint layer, an Object emitter's a glTF model, Solid or 2D vector object) are edited with ``document.properties`` and keyed at explicit frames with ``document.timeline``;
    hierarchy (Condition nesting, Shape sources, Follow Path paths, Sprite frames) with ``document.hierarchy``; force
    targets with ``document.physics.set_force_targets``.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def describe(self, targets: list[str] | None = None, *, artboards: list[str] | None = None):
        """``objects`` depth first in hierarchy (evaluation) order: ``id``, ``name``, ``role``, ``system``, ``parent``,
        ``depth``, ``enabled``, ``values`` (authored ``particles3d.*`` base values), ``event_source``,
        ``emitter_source`` (an Image emitter's image or paint layer, an Object emitter's glTF model, Solid or 2D object), ``change_target``, ``avoid_objects`` (an Avoid's Objects list), ``surface_objects`` (a Follow Surface's Surfaces list), ``form_objects`` (a Form's Objects list), ``condition_test``, ``conditions`` (enclosing Conditions, outermost first), ``sources``
        (direct non-particle children), ``profiles`` (curves with point IDs), ``gradient`` (stops with IDs) and
        ``forces`` targeting a System or Group; ``kinds`` lists the creatable ``particles.<role>`` kinds. With
        ``targets`` exactly those particle objects; else every System on ``artboards`` (default: the active one).
        Simulation state is evaluator memory and is not described. Side-effect free."""
        params = {}
        if targets:
            params["targets"] = list(targets)
        if artboards:
            params["artboards"] = list(artboards)
        return self.connection.call("particle_describe", params)

    def create(self, kind: str, *, mode: str = "selection_aware", references: list[str] | None = None,
               primary: str | None = None, animation: str = "preserve_current", values: list[dict] | None = None,
               expected: dict | None = None, **options):
        """Create ``particles.<system|emitter|group|collide|speed|kill|spin|align|follow_path|sprite|trail|repel|flock|
        condition|change_group|grid_flow|avoid|connect|kaleidoscope|surface_follow|form>`` with the desktop's insertion rules over explicit references: selection-aware
        creation nests particle objects inside a referenced System or Group (operators inside a Condition, a Sprite
        inside an Emitter or Group), wraps shapes (a System or Emitter around its Shape source, Follow Path around its
        path, Form around its target shapes) and a Condition wraps the referenced operators. Linux and Windows, as the menu."""
        params = {"kind": kind, "mode": mode, "references": list(references or []), "primary": primary,
                  "animation": animation, "expected": self._state(expected)}
        if values:
            params["values"] = list(values)  # edit objects set on the created nodes in the same undo step
        return self.connection.mutate("particle_create", params, **options)

    def set_gradient(self, targets: list[str], stops: list[dict], *, trail: bool = False, replace_values: bool = False,
                     expected: dict | None = None, **options):
        """Color over Life of Emitters/Groups (or with ``trail`` Color along Trail of Trails); the first target is
        primary. ``stops`` are ``{"id"?, "offset", "color"}`` (2–256; colours as API-014's explicit colour object,
        e.g. ``{"type": "color", "encoding": "srgb", "rgba": [1, 0, 0, 1]}``); IDs from ``describe`` keep a stop and
        its keys, a stop without one is new. ``replace_values`` maps stops by position as a preset does. Animated
        stops key at the playhead per the inspector's rule."""
        params = {"kind": "gradient", "targets": list(targets), "stops": [dict(s) for s in stops], "trail": trail,
                  "replace_values": replace_values, "expected": self._state(expected)}
        return self.connection.mutate("particle_edit", params, **options)

    def set_avoid_objects(self, targets: list[str], objects: list[str], *, expected: dict | None = None, **options):
        """Replace the Objects list of Avoid operators: the Solids (objects with a Solid tag) and glTF models their
        particles avoid, in order, at most 8, on the Avoid's artboard; an empty list clears it. The same edits as
        the inspector's Objects list, one undo step. ``describe`` reports the list as ``avoid_objects``. Margin,
        Resolution and Avoid Trails are ``particles3d.avoid_margin``, ``particles3d.avoid_resolution`` and
        ``particles3d.avoid_trails`` through ``document.properties``."""
        params = {"kind": "avoid_objects", "targets": list(targets), "objects": list(objects),
                  "expected": self._state(expected)}
        return self.connection.mutate("particle_edit", params, **options)

    def set_surface_objects(self, targets: list[str], objects: list[str], *, expected: dict | None = None, **options):
        """Replace the Surfaces list of Follow Surface operators: the Solids (objects with a Solid tag) and glTF
        models their particles flow over, in order, at most 8, on the operator's artboard; an empty list clears it.
        The same edits as the inspector's Surfaces list, one undo step. ``describe`` reports the list as
        ``surface_objects``. Capture Distance, Pull, Offset, Friction, Follow Surface Movement, Separate,
        Adhesion and Resolution are ``particles3d.surface_*`` through ``document.properties``."""
        params = {"kind": "surface_objects", "targets": list(targets), "objects": list(objects),
                  "expected": self._state(expected)}
        return self.connection.mutate("particle_edit", params, **options)

    def set_form_objects(self, targets: list[str], objects: list[str], *, expected: dict | None = None, **options):
        """Replace the Objects list of Form operators: the Solids (objects with a Solid tag) and glTF models their
        particles form beside the nested shapes, in order, at most 8, on the Form's artboard; an empty list clears
        it. The same edits as the inspector's Objects list, one undo step. ``describe`` reports the list as
        ``form_objects``. Operation, Align to Normal, Align Distance and Align Strength are
        ``particles3d.form_operation``, ``particles3d.form_align``, ``particles3d.form_align_distance`` and
        ``particles3d.form_align_strength`` through ``document.properties``."""
        params = {"kind": "form_objects", "targets": list(targets), "objects": list(objects),
                  "expected": self._state(expected)}
        return self.connection.mutate("particle_edit", params, **options)

    def set_profile(self, targets: list[str], profile: str, points: list[dict], *, replace_values: bool = False,
                    expected: dict | None = None, **options):
        """``particle-size-life`` / ``particle-opacity-life`` (Emitters, Groups) or ``particle-trail-width`` /
        ``particle-trail-opacity`` (Trails) through the shared curve edit (API-010's ``fields.set_profile``). Points
        are ``{"id"?, "position"?, "value"?, "in_handle"?, "out_handle"?, "linked"?}``."""
        params = {"kind": "profile", "targets": list(targets), "profile": profile, "points": list(points),
                  "replace_values": replace_values, "expected": self._state(expected)}
        return self.connection.mutate("field_edit", params, **options)

    # Disk cache (particles-3d.md 7.7): Use Cache and the Retime settings are ``particles3d.cache``,
    # ``particles3d.cache_retime`` (off|speed|frame), ``particles3d.cache_speed``, ``particles3d.cache_offset``,
    # ``particles3d.cache_frame`` and ``particles3d.cache_outside`` (hold|loop|hide) through ``document.properties``.
    def cache_describe(self, systems: list[str]):
        """Per 3D Particle System: ``status`` (not_baked|baking|exporting|baked), ``use_cache``, ``frames``,
        ``first_frame``, ``last_frame``, ``disk_bytes``, ``max_particles``, the cache ``path``, ``progress`` and the
        last stop ``message``; ``alembic_export`` tells whether this build writes Alembic. Side-effect free."""
        return self.connection.call("particle_cache_describe", {"systems": list(systems)})

    def bake_cache(self, systems: list[str], *, wait: bool = True, timeout: float = 3600,
                   expected: dict | None = None, **options):
        """The inspector's Bake Cache as a desktop job: simulate each System over its artboard's playback range and
        write its disk cache beside the saved document. When it finishes Use Cache turns on (one undo step). With
        ``wait`` returns the job's final record (``status`` completed|failed|cancelled, ``systems`` described)."""
        params = {"systems": list(systems), "expected": self._state(expected)}
        submitted = self.connection.mutate("particle_cache_bake", params, **options)
        if not wait or "job_id" not in submitted:
            return submitted
        return self.wait(submitted["job_id"], timeout=timeout, raise_on_failure=True)

    def export_alembic(self, system: str, path: str, *, wait: bool = True, timeout: float = 3600,
                       expected: dict | None = None, **options):
        """Export Alembic: write one System's baked particles (baking first when there is no cache) to the absolute
        ``.abc`` ``path`` as points: P in centimetres Y up, velocities, ids, and age/life arbitrary parameters."""
        params = {"systems": [system], "path": path, "expected": self._state(expected)}
        submitted = self.connection.mutate("particle_cache_export", params, **options)
        if not wait or "job_id" not in submitted:
            return submitted
        return self.wait(submitted["job_id"], timeout=timeout, raise_on_failure=True)

    def clear_cache(self, systems: list[str], *, expected: dict | None = None, **options):
        """Clear Cache: delete the Systems' cache files (cancelling their jobs). Not undoable; Use Cache keeps its
        value, so they simulate live until baked again."""
        return self.connection.mutate("particle_cache_clear", {"systems": list(systems),
                                                               "expected": self._state(expected)}, **options)

    def cache_job(self, job_id: str):
        return self.connection.call("job", {"job_id": job_id})

    def cancel_cache_job(self, job_id: str, **options):
        return self.connection.mutate("job_cancel", {"job_id": job_id}, **options)

    def wait(self, job_id: str, *, timeout: float = 3600, interval: float = 0.05, raise_on_failure: bool = False):
        """Poll a particle cache job until it is completed, failed or cancelled; raises ``TimeoutError`` otherwise."""
        deadline = time.monotonic() + timeout
        while True:
            result = self.cache_job(job_id)
            if result["status"] in ("completed", "failed", "cancelled"):
                if raise_on_failure and result["status"] == "failed":
                    from .client import VectoError  # client imports this module first
                    raise VectoError(result.get("code", "operation_failed"), result.get("message", ""), result)
                return result
            if time.monotonic() >= deadline:
                raise TimeoutError(f"Particle cache job {job_id} is still {result['status']}; query the same job ID")
            time.sleep(interval)
