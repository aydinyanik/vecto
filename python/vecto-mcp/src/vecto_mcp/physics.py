"""API-027 physics tools and API-041's Rope, FLIP Fluid and Granular tools, registered on the stdio server by
``register``."""

_SCOPES = {"body": "set_body", "force": "set_force", "joint": "set_joint", "rope": "set_rope"}
_ROPE_ACTIONS = {"add": "add_ropes", "remove": "remove_ropes", "stroke_thickness": "rope_stroke_thickness",
                 "endpoint_pins": "rope_endpoint_pins"}


def _invalid(message):
    return {"status": "error", "error": {"code": "invalid_request", "message": message}}


def register(server, attached, invoke, read, edit):
    def physics():
        return attached().document.physics

    @server.tool(annotations=read)
    def vecto_physics_describe(targets: list[str] | None = None, artboards: list[str] | None = None) -> dict:
        """Physics worlds (gravity m/s², units_per_meter, start_frame, tick_rate, substeps, multithreading, walls,
        authored), bodies (owner, mode, collision_shape, flags, numbers, breakable, bake {first, last, stale}), forces
        (kind, numbers, targets), joints (kind, a, b (null = World), values), ropes (owner, enabled, self_collision,
        numbers, pins, attachments) and fluids (owner, material liquid|granular, display, record_data, source,
        numbers) of explicit targets, else of the artboards (default: active). Authored base values."""
        return invoke(physics().describe, targets, artboards=artboards)

    @server.tool(annotations=edit)
    def vecto_physics_create(kind: str, expected: dict, mode: str = "selection_aware",
                             references: list[str] | None = None, primary: str | None = None,
                             operation_id: str | None = None) -> dict:
        """Create a force (kind force.directional|acceleration|wind|drag|torque|turbulence|attractor|vortex|impulse;
        the references become its targets) or a joint (joint.hinge|distance|spring|tether|slider|weld|suspension|
        target_spring; one body to World or two bodies in endpoint order). One undo step; selects the new node."""
        return invoke(physics().create, kind, mode=mode, references=references, primary=primary, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_physics_bodies(action: str, targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Body tags on explicit objects: action add (Add Rigid Body), add_static (Make Static Collider), add_soft
        (Add Soft Body) or remove. One undo step; ineligible or locked targets refuse the call."""
        bodies = physics()
        if action == "add":
            return invoke(bodies.add_bodies, targets, expected=expected, operation_id=operation_id)
        if action == "add_static":
            return invoke(bodies.add_bodies, targets, static=True, expected=expected, operation_id=operation_id)
        if action == "add_soft":
            return invoke(bodies.add_soft_bodies, targets, expected=expected, operation_id=operation_id)
        if action == "remove":
            return invoke(bodies.remove_bodies, targets, expected=expected, operation_id=operation_id)
        return _invalid("action is add, add_static, add_soft or remove")

    @server.tool(annotations=edit)
    def vecto_physics_set_values(scope: str, targets: list[str], values: dict, expected: dict,
                                 operation_id: str | None = None) -> dict:
        """Set body, force, joint or Rope settings (scope body|force|joint|rope) by the names vecto_physics_describe
        reports, e.g. physics.mode 'kinematic', physics.friction 0.5, physics.force.magnitude 20,
        joint.collide_connected true, rope.diameter 6, rope.self_collision true. One undo step; animatable names key
        at the playhead per the inspector's rule. FLIP Fluid/Granular settings are fluid.* properties of the owner
        (vecto_property_edit)."""
        method = _SCOPES.get(scope)
        if method is None:
            return _invalid("scope is body, force, joint or rope")
        return invoke(getattr(physics(), method), targets, values, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_physics_set_world(values: dict, expected: dict, artboard: str | None = None,
                                operation_id: str | None = None) -> dict:
        """Artboard physics world: physics.world.gravity_x|y and wall_left|top|right|bottom (active artboard),
        units_per_meter, start_frame, tick_rate, substeps, multithreading. One undo step."""
        return invoke(physics().set_world, values, artboard=artboard, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_physics_force_targets(force: str, bodies: list[str], expected: dict,
                                    operation_id: str | None = None) -> dict:
        """Replace a force's targets (Rigid Bodies in its artboard, 3D Particle Systems or Particle Groups; an empty list
        clears). One undo step."""
        return invoke(physics().set_force_targets, force, bodies, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_physics_simulation(action: str, expected: dict, targets: list[str] | None = None,
                                 operation_id: str | None = None) -> dict:
        """action reset (Reset Simulation: playhead to the world start, no history) or unbake (restore live physics of
        the baked targets; one undo step)."""
        if action == "reset":
            return invoke(physics().reset, expected=expected, operation_id=operation_id)
        if action == "unbake":
            return invoke(physics().unbake, targets or [], expected=expected, operation_id=operation_id)
        return _invalid("action is reset or unbake")

    @server.tool(annotations=edit)
    def vecto_physics_bake(targets: list[str], first: int, last: int, expected: dict, replace: bool = False,
                           wait: bool = True, operation_id: str | None = None) -> dict:
        """Bake physics of explicit bodies to Linear transform keys over first..last (≤ 3600 frames) as a desktop job
        (one undo step; Unbake restores live physics). Existing keys refuse 'conflicts' unless replace=true. wait=false
        returns job_id at once: poll vecto_job, cancel with vecto_job_cancel."""
        return invoke(physics().bake, targets, first, last, replace=replace, wait=wait, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_physics_ropes(action: str, targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Rope tags on explicit objects: action add (Physics > Add Rope on open Curves/Point Looms), remove,
        stroke_thickness (Use Current Stroke Thickness) or endpoint_pins (Create Rope Endpoint Pin Set). One undo
        step; ineligible or locked targets refuse the call."""
        method = _ROPE_ACTIONS.get(action)
        if method is None:
            return _invalid("action is add, remove, stroke_thickness or endpoint_pins")
        return invoke(getattr(physics(), method), targets, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_physics_rope_pins(rope: str, pins: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Replace a Rope's World pin sets: points/<Point Selection tag ID> of its Curve or generated/<output> of its
        Point Loom (an empty list unpins). One undo step."""
        return invoke(physics().set_rope_pins, rope, pins, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_physics_rope_attachment(action: str, rope: str, expected: dict, source: str | None = None,
                                      body: str | None = None, location: str | None = None, side: str = "both",
                                      each_member: bool = False, attachments: list[str] | None = None,
                                      attachment: str | None = None, x: float = 0, y: float = 0,
                                      operation_id: str | None = None) -> dict:
        """Rope body attachments: action attach (source = the Rope Curve's Point Selection tag, one point or
        each_member; body = a Rigid Body; optional location = its Point Selection tag or child Null; side
        both|before|after), detach (attachments = IDs) or offset (attachment, x, y target-local). One undo step."""
        ropes = physics()
        if action == "attach":
            return invoke(ropes.attach_rope, rope, source, body, location=location, side=side, each_member=each_member,
                          expected=expected, operation_id=operation_id)
        if action == "detach":
            return invoke(ropes.detach_rope, rope, attachments or [], expected=expected, operation_id=operation_id)
        if action == "offset":
            return invoke(ropes.set_rope_attachment_offset, rope, attachment, x, y, expected=expected,
                          operation_id=operation_id)
        return _invalid("action is attach, detach or offset")

    @server.tool(annotations=edit)
    def vecto_physics_fluids(action: str, targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """FLIP Fluid and Granular tags: action add_liquid (Add FLIP Fluid), add_granular (Add Granular) or remove, on
        Point Clouds/Generators, filled shapes (shape release), particle systems (emitter-fed) or Groups; one liquid
        and one granular domain per artboard. Settings: fluid.* properties of the owner (vecto_property_edit); the
        Data Gradient fill: vecto_appearance_paint type data_gradient. One undo step."""
        fluids = physics()
        if action in ("add_liquid", "add_granular"):
            return invoke(fluids.add_fluids, targets, material=action[4:], expected=expected, operation_id=operation_id)
        if action == "remove":
            return invoke(fluids.remove_fluids, targets, expected=expected, operation_id=operation_id)
        return _invalid("action is add_liquid, add_granular or remove")
