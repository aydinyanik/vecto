"""API-025 spatial tools, registered on the stdio server by ``register``."""


def register(server, attached, invoke, read, edit):
    def scene():
        return attached().document.scene

    @server.tool(annotations=read)
    def vecto_scene_describe(targets: list[str] | None = None, artboards: list[str] | None = None) -> dict:
        """Spatial objects: artboards {id, output_camera (null = implicit front)} and items {id, roles (layer_3d,
        camera, output_camera, area_light, shadow_catcher, perspective_*, solid), spatial, local pose in parent space
        (px, degrees), artboard_origin (artboard 3D px), camera/light/catcher/3D Layer/perspective/solid summaries}.
        Explicit targets, else every spatial node of the artboards (default: active)."""
        return invoke(scene().describe, targets, artboards=artboards)

    @server.tool(annotations=edit)
    def vecto_scene_create(kind: str, expected: dict, mode: str = "selection_aware", references: list[str] | None = None,
                           primary: str | None = None, operation_id: str | None = None) -> dict:
        """Create a camera, area_light, shadow_catcher, perspective_grid, perspective_plane or perspective_assembly
        (one undo step) with the creation insertion modes relative to explicit references."""
        return invoke(scene().create, kind, mode=mode, references=references, primary=primary, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_scene_make_3d(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Make 3D: give filled objects solid tags for the path tracer (loose roots share one new 3D Layer)."""
        return invoke(scene().make_3d, targets, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_scene_remove_3d(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Remove the targets' solid tags (their 3D switch and placement stay)."""
        return invoke(scene().remove_3d, targets, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_scene_set_output_camera(expected: dict, camera: str | None = None, artboard: str | None = None,
                                      operation_id: str | None = None) -> dict:
        """Make a camera its artboard's output camera; camera=null returns the active artboard to the implicit front
        camera."""
        return invoke(scene().set_output_camera, camera, artboard=artboard, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_scene_place_shadow_catchers(catchers: list[str], placement: str, expected: dict,
                                          around: list[str] | None = None, operation_id: str | None = None) -> dict:
        """Place shadow catchers on the under/behind/left/right/top face of the box around 3D objects (default every
        3D object of the artboard); one undo step."""
        return invoke(scene().place_shadow_catchers, catchers, placement, around=around, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_scene_set_environment_image(layers: list[str], expected: dict, image: str | None = None,
                                          operation_id: str | None = None) -> dict:
        """Set 3D Layers' environment image (a still image object; null clears it)."""
        return invoke(scene().set_environment_image, layers, image, expected=expected, operation_id=operation_id)

    @server.tool(annotations=read)
    def vecto_scene_export_describe(layer: str) -> dict:
        """File > Export 3D Layer settings of one 3D Layer (the Export tab): settings [{id, label, section, value,
        choices}] and the last export's status idle|exporting|exported|failed|cancelled, path, message, warnings and
        progress; alembic_export tells whether this build writes Alembic. Edit settings as layer_3d_export.*
        properties through vecto_property_edit (not animated)."""
        return invoke(scene().export_describe, layer)

    @server.tool(annotations=edit)
    def vecto_scene_export_alembic(layer: str, path: str, expected: dict, wait: bool = True,
                                   operation_id: str | None = None) -> dict:
        """File > Export 3D Layer as a desktop job: write the 3D Layer to an absolute .abc path with its Export tab
        settings (camera, meshes, particles as points, trails as curves, Dense Point Clouds as points, lights, cards,
        splats and catchers as nulls). An existing file is replaced when it finishes. wait=false returns job_id at
        once: poll vecto_job, cancel with vecto_job_cancel."""
        return invoke(scene().export_alembic, layer, path, wait=wait, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_scene_move(targets: list[str], delta: dict, expected: dict, operation_id: str | None = None) -> dict:
        """Move objects in 3D by delta {x, y, z} in artboard-space pixels (the 3D viewport's Move gesture; z needs the
        object's 3D switch on). Keys follow enabled tracks and Auto Key at the playhead."""
        return invoke(scene().move, targets, delta, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_scene_rotate(targets: list[str], axis: dict, degrees: float, expected: dict, pivot: dict | None = None,
                           operation_id: str | None = None) -> dict:
        """Rotate objects in 3D by degrees about an artboard-space axis {x, y, z} through pivot {x, y, z} (default: the
        first target's origin), as the 3D viewport's rotation rings. Out-of-plane turns need the object's 3D switch on.
        Keys follow enabled tracks and Auto Key at the playhead."""
        return invoke(scene().rotate, targets, axis, degrees, pivot=pivot, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_scene_scale(targets: list[str], factors: dict, expected: dict, pivot: dict | None = None,
                          operation_id: str | None = None) -> dict:
        """Scale objects in 3D by positive factors {x, y, z} along the artboard axes about pivot {x, y, z} (default:
        the first target's origin), as the 3D viewport's scale handles. Keys follow enabled tracks and Auto Key."""
        return invoke(scene().scale, targets, factors, pivot=pivot, expected=expected, operation_id=operation_id)
