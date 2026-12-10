"""API-029 3D GPU particle tools, registered on the stdio server by ``register``."""


def register(server, attached, invoke, read, edit):
    def particles():
        return attached().document.particles

    @server.tool(annotations=read)
    def vecto_particles_describe(targets: list[str] | None = None, artboards: list[str] | None = None) -> dict:
        """3D Particle Systems and their particle objects depth first in hierarchy order (id, role, system, parent,
        depth, enabled, particles3d.* values, event_source, emitter_source (Image emitter image/paint layer, Object emitter glTF model, Solid or 2D vector object),
        change_target, avoid_objects, surface_objects, form_objects, condition_test, enclosing conditions,
        sources, curves, gradient stops, forces targeting a System/Group) of explicit particle objects, else every
        System of the artboards (default: active); kinds lists the creatable particles.<role> kinds. Authored base
        values; simulation state is not document state."""
        return invoke(particles().describe, targets, artboards=artboards)

    @server.tool(annotations=edit)
    def vecto_particles_create(kind: str, expected: dict, mode: str = "selection_aware",
                               references: list[str] | None = None, primary: str | None = None,
                               operation_id: str | None = None) -> dict:
        """Create a 3D particle object (kind particles.system|emitter|group|collide|speed|kill|spin|align|follow_path|
        sprite|trail|repel|flock|condition|change_group|grid_flow|avoid|connect|kaleidoscope|surface_follow|form) with the desktop's insertion rules over explicit references:
        inside a referenced System/Group (operators inside a Condition, a Sprite inside an Emitter/Group), wrapping
        shapes (Shape source, Follow Path path, Form target shapes) or wrapping operators (Condition). One undo step; selects the new
        object. Edit its settings with vecto_property_edit (particles3d.*), keys with the timeline tools."""
        return invoke(particles().create, kind, mode=mode, references=references, primary=primary, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_particles_gradient(targets: list[str], stops: list[dict], expected: dict, trail: bool = False,
                                 replace_values: bool = False, operation_id: str | None = None) -> dict:
        """Color over Life of Emitters/Groups, or with trail=true Color along Trail of Trails. stops: 2-256
        {id?, offset 0-1, color {type: color, encoding: srgb, rgba: [r, g, b, a]}}; ids from vecto_particles_describe
        keep a stop and its keys. Each stop may add interpolation (linear|smooth|ease_in|ease_out|sharp, how the ramp arrives at it from the previous stop; sharp holds the previous color up to it, a hard edge at the stop) and midpoint 0.05-0.95 (where that section is centered). One undo step."""
        return invoke(particles().set_gradient, targets, stops, trail=trail, replace_values=replace_values,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_particles_avoid_objects(targets: list[str], objects: list[str], expected: dict,
                                      operation_id: str | None = None) -> dict:
        """Replace the Objects list of Avoid operators (targets): the Solids (objects with a Solid tag) and glTF
        models their particles avoid, in order, at most 8, on the Avoid's artboard; [] clears it. Hidden objects
        still block. vecto_particles_describe reports the list as avoid_objects; Margin, Resolution and Avoid Trails
        are particles3d.avoid_margin / avoid_resolution / avoid_trails through vecto_property_edit. One undo step."""
        return invoke(particles().set_avoid_objects, targets, objects, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_particles_surface_objects(targets: list[str], objects: list[str], expected: dict,
                                        operation_id: str | None = None) -> dict:
        """Replace the Surfaces list of Follow Surface operators (targets, created as particles.surface_follow): the
        Solids (objects with a Solid tag) and glTF models their particles flow over, in order, at most 8, on the
        operator's artboard; [] clears it. Hidden objects still guide. vecto_particles_describe reports the list as
        surface_objects; Capture Distance, Pull, Offset, Friction, Movement, Separate, Adhesion and Resolution are
        particles3d.surface_distance / surface_pull / surface_offset / surface_friction / surface_movement /
        surface_separate / surface_adhesion / surface_resolution through vecto_property_edit. One undo step."""
        return invoke(particles().set_surface_objects, targets, objects, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_particles_form_objects(targets: list[str], objects: list[str], expected: dict,
                                     operation_id: str | None = None) -> dict:
        """Replace the Objects list of Form operators (targets, created as particles.form): the Solids (objects with
        a Solid tag) and glTF models their particles form beside the nested shapes, in order, at most 8, on the
        Form's artboard; [] clears it. Hidden objects are still formed. vecto_particles_describe reports the list as
        form_objects; Operation (surface, polygon_centers, edges, vertices_random, vertices_ordered,
        vertices_ordered_random), Align to Normal, Align Distance and Align Strength are particles3d.form_operation /
        form_align / form_align_distance / form_align_strength through vecto_property_edit. One undo step."""
        return invoke(particles().set_form_objects, targets, objects, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_particles_curve(targets: list[str], profile: str, points: list[dict], expected: dict,
                              replace_values: bool = False, operation_id: str | None = None) -> dict:
        """Set a particle curve: particle-size-life or particle-opacity-life (Emitters/Groups), particle-trail-width or
        particle-trail-opacity (Trails). points: {id?, position, value, in_handle?, out_handle?, linked?}. One undo
        step."""
        return invoke(particles().set_profile, targets, profile, points, replace_values=replace_values,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=read)
    def vecto_particles_cache_describe(systems: list[str]) -> dict:
        """Disk cache of 3D Particle Systems: status not_baked|baking|exporting|baked, use_cache, frames, first_frame,
        last_frame, disk_bytes, max_particles, path, progress and the last stop message; alembic_export tells whether
        this build writes Alembic. Retime is particles3d.cache_retime/cache_speed/cache_offset/cache_frame/
        cache_outside through vecto_property_edit."""
        return invoke(particles().cache_describe, systems)

    @server.tool(annotations=edit)
    def vecto_particles_cache_bake(systems: list[str], expected: dict, wait: bool = True,
                                   operation_id: str | None = None) -> dict:
        """Bake Cache as a desktop job: simulate each System over its artboard's playback range and write its disk
        cache beside the saved document; Use Cache turns on when it finishes (one undo step). A System already baking
        refuses 'busy'. wait=false returns job_id at once: poll vecto_job, cancel with vecto_job_cancel."""
        return invoke(particles().bake_cache, systems, wait=wait, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_particles_cache_export(system: str, path: str, expected: dict, wait: bool = True,
                                     operation_id: str | None = None) -> dict:
        """Export Alembic: write one System's baked particles (baking first when not baked) to an absolute .abc path
        as points (P in centimetres Y up, velocities, ids, age and life). Desktop job like vecto_particles_cache_bake."""
        return invoke(particles().export_alembic, system, path, wait=wait, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit.model_copy(update={"destructive_hint": True}))  # deletes files, no undo
    def vecto_particles_cache_clear(systems: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Clear Cache: delete the Systems' disk cache files (cancelling their jobs). Not undoable; Use Cache keeps its
        value, so they simulate live until baked again."""
        return invoke(particles().clear_cache, systems, expected=expected, operation_id=operation_id)
