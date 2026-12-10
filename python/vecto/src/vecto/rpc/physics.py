"""Physics worlds, Rigid/Static/Soft Body tags, forces, joints, Reset Simulation and bakes (API-027) and Rope, FLIP Fluid
and Granular tags (API-041) through the desktop's own Physics commands."""
import time


class Physics:
    """Physics on explicit IDs (API-027).

    Each edit is one desktop command and one undo step (``history``); refusals change nothing; the caller's selection
    never changes except by ``create``, which selects the new force or joint as the desktop does. ``values`` use the
    names ``describe`` reports; animatable ones follow the inspector's keying rule at the playhead, and explicit-frame
    keys on ``physics.*`` addresses go through ``document.timeline``. Final previews refuse *live* physics (bake
    first); ``document.export`` replays it (API-041). Bakes run as desktop jobs; by default ``bake`` waits and raises ``VectoError`` on failure.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def _edit(self, kind, params, expected, options):
        params.update(kind=kind, expected=self._state(expected))
        return self.connection.mutate("physics_edit", params, **options)

    def describe(self, targets: list[str] | None = None, *, artboards: list[str] | None = None):
        """``worlds`` (gravity m/s², ``units_per_meter``, ``start_frame``, ``tick_rate``, ``substeps``,
        ``multithreading``, ``walls``, ``authored``), ``bodies`` (``owner``, ``mode``, ``collision_shape``, flags,
        ``numbers``, ``breakable``, ``bake {first, last, stale}``), ``forces`` (``kind``, ``numbers``, ``targets``) and
        ``joints`` (``kind``, ``a``, ``b`` (null = World), ``values``), ``ropes`` (``owner``, ``enabled``,
        ``self_collision``, ``numbers``, ``pins``, ``attachments``) and ``fluids`` (``owner``, ``material``
        liquid/granular, ``display``, ``record_data``, ``source``, ``numbers``). With ``targets`` exactly those IDs (and
        their artboards' worlds); else everything on ``artboards`` (default: the active one). Side-effect free."""
        params = {}
        if targets:
            params["targets"] = list(targets)
        if artboards:
            params["artboards"] = list(artboards)
        return self.connection.call("physics_describe", params)

    def create(self, kind: str, *, mode: str = "selection_aware", references: list[str] | None = None,
               primary: str | None = None, animation: str = "preserve_current", expected: dict | None = None,
               **options):
        """Create ``force.<directional|acceleration|wind|drag|torque|turbulence|attractor|vortex|impulse>`` (its
        references become its targets) or ``joint.<hinge|distance|spring|tether|slider|weld|suspension|
        target_spring>`` (one body to World, two bodies in endpoint order, or one Cloner)."""
        params = {"kind": kind, "mode": mode, "references": list(references or []), "primary": primary,
                  "animation": animation, "expected": self._state(expected)}
        return self.connection.mutate("physics_create", params, **options)

    def add_bodies(self, targets: list[str], *, static: bool = False, expected: dict | None = None, **options):
        """Add Rigid Body (or ``static``: Make Static Collider) to eligible filled objects."""
        return self._edit("add_bodies", {"targets": list(targets), "static": static}, expected, options)

    def add_soft_bodies(self, targets: list[str], *, expected: dict | None = None, **options):
        """Add Soft Body to closed Curves and supported primitives."""
        return self._edit("add_soft_bodies", {"targets": list(targets)}, expected, options)

    def remove_bodies(self, targets: list[str], *, expected: dict | None = None, **options):
        return self._edit("remove_bodies", {"targets": list(targets)}, expected, options)

    def set_body(self, targets: list[str], values: dict, *, expected: dict | None = None, **options):
        """``physics.mode`` (dynamic/static/kinematic), ``physics.collision_shape``, ``physics.enabled`` and the other
        flags, the ``physics.*`` numbers and ``physics.fracture.*`` channels, one step."""
        return self._edit("body_values", {"targets": list(targets), "values": dict(values)}, expected, options)

    def set_world(self, values: dict, *, artboard: str | None = None, expected: dict | None = None, **options):
        """``physics.world.gravity_x|y`` and ``wall_left|top|right|bottom`` (active artboard), ``units_per_meter``,
        ``start_frame``, ``tick_rate``, ``substeps``, ``multithreading``."""
        params = {"values": dict(values)}
        if artboard is not None:
            params["artboard"] = artboard
        return self._edit("world", params, expected, options)

    def set_force(self, forces: list[str], values: dict, *, expected: dict | None = None, **options):
        """``physics.force.*`` numbers, ``physics.force.kind`` (token), ``all_bodies``, ``local_direction``."""
        return self._edit("force_values", {"targets": list(forces), "values": dict(values)}, expected, options)

    def set_force_targets(self, force: str, bodies: list[str], *, expected: dict | None = None, **options):
        """Replace the force's targets: Rigid Bodies, 3D Particle Systems or Particle Groups (kept ones keep their
        application; an empty list clears)."""
        return self._edit("force_targets", {"force": force, "bodies": list(bodies)}, expected, options)

    def set_joint(self, joints: list[str], values: dict, *, expected: dict | None = None, **options):
        """``physics.motor.*``, ``physics.target.*``, ``physics.break.*`` and the static ``joint.*`` settings."""
        return self._edit("joint_values", {"targets": list(joints), "values": dict(values)}, expected, options)

    def reset(self, *, expected: dict | None = None, **options):
        """Reset Simulation: stops playback, drops cached physics and moves the playhead to the world start frame. No
        history."""
        return self._edit("reset", {}, expected, options)

    def unbake(self, targets: list[str], *, expected: dict | None = None, **options):
        """Unbake Physics: restore the source animation and live physics of baked bodies."""
        return self._edit("unbake", {"targets": list(targets)}, expected, options)

    # Rope, FLIP Fluid and Granular tags (API-041). FLIP/Granular settings are ``fluid.*`` properties of the owner
    # (``document.properties``); Rope Stretchiness is also ``rope.stretchiness`` there.
    def add_ropes(self, targets: list[str], *, expected: dict | None = None, **options):
        """Physics › Add Rope on open Curves or Point Looms."""
        return self._edit("add_ropes", {"targets": list(targets)}, expected, options)

    def remove_ropes(self, targets: list[str], *, expected: dict | None = None, **options):
        return self._edit("remove_ropes", {"targets": list(targets)}, expected, options)

    def set_rope(self, targets: list[str], values: dict, *, expected: dict | None = None, **options):
        """``rope.enabled``, ``rope.self_collision`` and the ``rope.*`` numbers ``describe`` reports, one step;
        ``rope.stretchiness`` (animatable) follows the inspector's keying rule, the others edit the base."""
        return self._edit("rope_values", {"targets": list(targets), "values": dict(values)}, expected, options)

    def rope_stroke_thickness(self, targets: list[str], *, expected: dict | None = None, **options):
        """Use Current Stroke Thickness as the physical diameter (one constant stroke width, else refused)."""
        return self._edit("rope_stroke_thickness", {"targets": list(targets)}, expected, options)

    def rope_endpoint_pins(self, targets: list[str], *, expected: dict | None = None, **options):
        """Create Rope Endpoint Pin Set: World-pins both ends (Point Looms: their First and Last output)."""
        return self._edit("rope_endpoint_pins", {"targets": list(targets)}, expected, options)

    def set_rope_pins(self, rope: str, pins: list[str], *, expected: dict | None = None, **options):
        """Replace a Rope's World pin sets: ``points/<Point Selection tag>`` of its Curve or an enabled
        ``generated/<output>`` of its Point Loom (an empty list unpins)."""
        return self._edit("rope_pins", {"targets": [rope], "pins": list(pins)}, expected, options)

    def attach_rope(self, rope: str, source: str, body: str, *, location: str | None = None, side: str = "both",
                    each_member: bool = False, expected: dict | None = None, **options):
        """Attach Point Set to Body: the Rope Curve's Point Selection tag ``source`` (one point, or ``each_member``)
        to the Rigid Body ``body`` at its pivot, its Point Selection tag or child Null ``location``; ``side`` both,
        before or after."""
        params = {"targets": [rope], "source": source, "body": body, "side": side, "each_member": each_member}
        if location is not None:
            params["location"] = location
        return self._edit("rope_attach", params, expected, options)

    def detach_rope(self, rope: str, attachments: list[str], *, expected: dict | None = None, **options):
        return self._edit("rope_detach", {"targets": [rope], "attachments": list(attachments)}, expected, options)

    def set_rope_attachment_offset(self, rope: str, attachment: str, x: float, y: float, *,
                                   expected: dict | None = None, **options):
        """The attachment's target-local offset (document units)."""
        return self._edit("rope_offset", {"targets": [rope], "attachment": attachment, "offset": {"x": x, "y": y}},
                          expected, options)

    def add_fluids(self, targets: list[str], *, material: str = "liquid", expected: dict | None = None, **options):
        """Physics › Add FLIP Fluid (``material="liquid"``) or Add Granular (``"granular"``) on Point Clouds/Generators,
        filled shapes (shape release), particle systems (emitter-fed) or Groups of them; one domain per artboard."""
        return self._edit("add_fluids", {"targets": list(targets), "material": material}, expected, options)

    def remove_fluids(self, targets: list[str], *, expected: dict | None = None, **options):
        return self._edit("remove_fluids", {"targets": list(targets)}, expected, options)

    def bake(self, targets: list[str], first: int, last: int, *, replace: bool = False, wait: bool = True,
             timeout: float = 120, expected: dict | None = None, **options):
        """Bake / Re-bake Physics to Transform Keys over ``first..last`` (≤ 3600 frames) as a job; existing keys in the
        range refuse ``conflicts`` unless ``replace``. With ``wait`` returns the job's final receipt."""
        params = {"targets": list(targets), "first": first, "last": last, "replace": replace,
                  "expected": self._state(expected)}
        submitted = self.connection.mutate("physics_bake", params, **options)
        if not wait or "job_id" not in submitted:
            return submitted
        return self.wait(submitted["job_id"], timeout=timeout, raise_on_failure=True)

    def status(self, job_id: str):
        return self.connection.call("job", {"job_id": job_id})

    def cancel(self, job_id: str, **options):
        return self.connection.mutate("job_cancel", {"job_id": job_id}, **options)

    def wait(self, job_id: str, *, timeout: float = 120, interval: float = 0.05, raise_on_failure: bool = False):
        """Poll until the job is completed, failed or cancelled; raises ``TimeoutError`` otherwise."""
        deadline = time.monotonic() + timeout
        while True:
            result = self.status(job_id)
            if result["status"] in ("completed", "failed", "cancelled"):
                if raise_on_failure and result["status"] == "failed":
                    from .client import VectoError  # client imports this module first
                    raise VectoError(result.get("code", "operation_failed"), result.get("message", ""), result)
                return result
            if time.monotonic() >= deadline:
                raise TimeoutError(f"Physics job {job_id} is still {result['status']}; query the same job ID")
            time.sleep(interval)
