"""API-011 path tools, registered on the stdio server by ``register``."""


def register(server, attached, invoke, read, edit):
    @server.tool(annotations=read)
    def vecto_path_describe(targets: list[str], space: str = "local") -> dict:
        """Each Curve's contours (id, closed, ordered segment ids) and anchors (id, position, handle
        endpoints in/out or null, type sharp/corner/smooth/symmetric, corner_radius, point_id, bound,
        keyed) in space local (the Curve's own) or world, its world_matrix [a,b,c,d,tx,ty] and selected
        anchors. Current-frame pose of the latest published frame. Non-Curves report curve false. A 3D Spline
        reports spline_3d true and each anchor's z, in_z and out_z (handle ends, null without a handle), always
        in the spline's local space."""
        return invoke(attached().document.paths.describe, targets, space=space)

    @server.tool(annotations=read)
    def vecto_path_regions(sources: list[str]) -> dict:
        """The Shape Builder plan of 1-8 overlapping shapes/curves: revision, primary, ordered sources and
        regions (key, world bounds) for vecto_path_shape_builder."""
        return invoke(attached().document.paths.regions, sources)

    @server.tool(annotations=edit)
    def vecto_path_move(owner: str, moves: list[dict], expected: dict, space: str = "local",
                        break_handles: bool = False, operation_id: str | None = None) -> dict:
        """Move anchors or handle endpoints of one Curve in one undo step (the Node tool drag): moves are
        {contour, anchor, component: anchor|in|out, position: {x, y}} with ids from vecto_path_describe.
        Linked handles mirror unless break_handles. Keys enabled tracks/Auto Key at the current frame.
        The Curve becomes the selected object."""
        return invoke(attached().document.paths.move, owner, moves, space=space, break_handles=break_handles,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_path_node(owner: str, anchors: list[dict], action: str, expected: dict,
                        operation_id: str | None = None) -> dict:
        """A Points bar operation on {contour, anchor} anchors of one Curve: sharp, smooth, break_handles,
        link_handles, equal_handles, open_at, reverse_subpath, add_after, delete,
        straighten_following_segment, unround_corner, restore_live_corner. One anchor is strict; several
        skip anchors where it does not apply."""
        return invoke(attached().document.paths.node, owner, anchors, action, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_path_insert(owner: str, contour: str, segment: str, expected: dict, parameter: float = 0.5,
                          operation_id: str | None = None) -> dict:
        """Insert an anchor on a segment at parameter (0 < t < 1), keeping the curve's shape; created
        holds the new anchor id."""
        return invoke(attached().document.paths.insert, owner, contour, segment, parameter, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_path_contour(owner: str, contour: str, closed: bool, expected: dict,
                           operation_id: str | None = None) -> dict:
        """Close (closed true) or open (false) a contour of a Curve."""
        return invoke(attached().document.paths.set_closed, owner, contour, closed, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_path_select(owner: str, anchors: list[dict], expected: dict, operation_id: str | None = None) -> dict:
        """Replace the anchor selection with {contour, anchor} anchors of one Curve (empty clears it); the
        Curve becomes the selected object. Session state, no undo step."""
        return invoke(attached().document.paths.select, owner, anchors, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_path_key(owner: str, anchors: list[dict], expected: dict, command: str = "set",
                       channels: str = "point", operation_id: str | None = None) -> dict:
        """Set Key on Point at the current frame: command set/clear_key/clear_track for the anchors'
        point channels (position, handles) or corner (Live Corner radius)."""
        return invoke(attached().document.paths.key, owner, anchors, command=command, channels=channels,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_path_convert(targets: list[str], expected: dict, glyphs: bool = False,
                           operation_id: str | None = None) -> dict:
        """Convert to Curves (primitives keep their ids; Text collapses), or one Curve per glyph. Use it
        to make an editable Curve from a vecto_create shape."""
        return invoke(attached().document.paths.convert, targets, glyphs=glyphs, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_path_to_spline_3d(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Convert to 3D Spline: each target Curve or plain shape that has 3D on (itself or through a parent)
        becomes a 3D Spline in place with the same id, transform and point animation, every point at local
        Z = 0. Plain shapes become Curves first; other targets stay as they are. One undo step. Refused
        when no target is eligible or a target is used by something that only accepts 2D paths."""
        return invoke(attached().document.paths.to_spline_3d, targets, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_path_flatten(targets: list[str], expected: dict, discard_depth: bool = False,
                           operation_id: str | None = None) -> dict:
        """Flatten to Path: each target 3D Spline becomes a Curve in place (same id) by dropping local Z. A
        spline with points off its plane or Z keys is refused unless discard_depth is true. One undo step."""
        return invoke(attached().document.paths.flatten, targets, discard_depth=discard_depth, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_path_move_3d(owner: str, moves: list[dict], expected: dict, operation_id: str | None = None) -> dict:
        """Place points or handle ends of one 3D Spline in its local 3D space in one undo step (the 3D point
        drag): moves are {contour, anchor, component: anchor|in|out, position: {x, y, z}} with ids from
        vecto_path_describe (its anchors report local z, in_z, out_z). Smooth and symmetric points keep their
        handles on one line. Keys enabled tracks/Auto Key at the current frame. The spline becomes the
        selected object."""
        return invoke(attached().document.paths.move_3d, owner, moves, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_path_merge(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Merge Curves: converts the other targets and joins every curve into the last target."""
        return invoke(attached().document.paths.merge, targets, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_path_split(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Split each Curve into one Curve per connected island (holes stay); created lists new Curves."""
        return invoke(attached().document.paths.split, targets, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_path_restore(target: str, expected: dict, operation_id: str | None = None) -> dict:
        """Restore Shape: reset one Curve's anchors to its authored shape at the current frame."""
        return invoke(attached().document.paths.restore, target, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_path_shape_builder(sources: list[str], expected: dict, mode: str = "create",
                                 regions: list[int] | None = None, revision: str | None = None,
                                 points: list[dict] | None = None, operation_id: str | None = None) -> dict:
        """Commit the Shape Builder over the sources: mode create/intersect/erase on region keys from
        vecto_path_regions (with its revision) and/or world {x, y} points inside regions."""
        return invoke(attached().document.paths.shape_builder, sources, mode, regions=regions, revision=revision,
                      points=points, expected=expected, operation_id=operation_id)
