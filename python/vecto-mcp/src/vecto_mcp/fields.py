"""API-010 Field and Effector tools, registered on the stdio server by ``register``."""


def register(server, attached, invoke, read, edit):
    @server.tool(annotations=read)
    def vecto_field_catalog() -> dict:
        """The desktop's Field menu (field.<name>, with category) and Effector menu (effector.<name>;
        the Noise Effector is effector.shader), insertion modes, Field layer kinds and the remap
        profiles vecto_field_profile edits."""
        return invoke(attached().document.fields.catalog)

    @server.tool(annotations=read)
    def vecto_depth_models() -> dict:
        """The listed Depth (AI) models (id, name, license, license_url, source_url, download_bytes, installed),
        whether the AI runtime is installed and its download size, and any problem with the user's model list.
        Models are optional downloads and are not part of Vecto. Check each license before installing."""
        return invoke(attached().document.fields.depth_models)

    @server.tool(annotations=read)
    def vecto_depth_status(targets: list[str]) -> dict:
        """Each Depth (AI) Field's analysis: state (no_source, model_not_installed, waiting_for_source, analyzing,
        complete, failed), analyzed, total, device (GPU or CPU), stored_bytes. Reading it starts the analysis.
        Create the Field with vecto_field_create kind field.depth_ai; its model is the property
        field.depth_ai.model."""
        return invoke(attached().document.fields.depth_status, targets)

    @server.tool(annotations=edit)
    def vecto_depth_model_install(model: str, wait: bool = True, operation_id: str | None = None) -> dict:
        """Download a listed Depth (AI) model, and the AI runtime if needed, as a desktop job. The files come from
        their publishers and are verified by SHA-256; the document is unchanged. wait=false returns job_id at once:
        poll vecto_job, cancel with vecto_job_cancel."""
        return invoke(attached().document.fields.install_depth_model, model, wait=wait, operation_id=operation_id)

    @server.tool(annotations=edit.model_copy(update={"destructive_hint": True}))  # deletes files, no undo
    def vecto_depth_model_remove(model: str, operation_id: str | None = None) -> dict:
        """Delete a Depth (AI) model's downloaded files. Not undoable; the document is unchanged."""
        return invoke(attached().document.fields.remove_depth_model, model, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_field_create(kind: str, expected: dict, mode: str = "selection_aware",
                           references: list[str] | None = None, primary: str | None = None,
                           attributes: list[str] | None = None, operation_id: str | None = None) -> dict:
        """Create one Field or Effector as one undo step through the desktop's Create menu command.

        mode: selection_aware/normal (artboard root), child (one under each reference, assigned to its
        Field layers or Effector list: Fields under Effectors/modifiers/shapes, Effectors under
        Cloners/Text/Blends), parent (wrap sibling Fields), sibling. attributes (Fields only): the new
        layer's target properties, default all. The created objects become the selection.
        kind field.data_source reads one row per clone of a Data Source: set field.data_source.source (the
        source id), field.data_source.column (a column title) and the row settings field.data_source.*
        with vecto_property_edit; a Color layer uses Output color cells directly. Output text drives a Text
        object's Text Content per clone: Text objects own a Fields list (targets text.content, text.size,
        text.tracking, text.fill_color, text.stroke_color); a value_type text layer with clone_space
        nearest_clone gives each clone its own row. text.field_decimals (auto, 0-6) and
        text.field_decimal_sign (point/comma) print numeric Text Content. An image owns a list with the
        target image.source: a text layer shows the file each clone's cell names; the property image.fit
        (fit, fill, stretch) places it in the frame."""
        return invoke(attached().document.fields.create, kind, mode=mode, references=references, primary=primary,
                      attributes=attributes, expected=expected, operation_id=operation_id)

    @server.tool(annotations=read)
    def vecto_field_describe(targets: list[str]) -> dict:
        """Each target's role (field/effector/null), kind, enabled, remap profiles (points), used_by
        (owners referencing it), ordered Field layers (id, kind, field, parent group, enabled, mode,
        blend, strength, attributes, ranges, sampling, remap/echo) when it owns a Field list, the
        ordered Effector list (effector, strength, member_anchor, text_grouping) of a generator, and a
        generator/owner's latest published output. Authored base values; keys via vecto_property_describe.
        FX and audio effect ids are Field owners too (their Fields tab), and so are graph Primitive, Bend,
        deformer Modifier and Generate node ids (their Fields list: one source layer per Field wired into a
        field:<setting> socket)."""
        return invoke(attached().document.fields.describe, targets)

    @server.tool(annotations=edit)
    def vecto_field_layers(lists: list[dict], expected: dict, operation_id: str | None = None) -> dict:
        """Replace owners' Field layer lists in one undo step (the Fields tab): lists is
        [{owner, layers: [...]}]. A layer with id (from vecto_field_describe) keeps unspecified settings;
        one without is new: kind (source default, needs field; group, remap, rescale, math, clamp,
        invert, echo) and optional key that later layers may use as parent. Omitted layers are removed;
        parent (null = root) must be a group listed earlier. Settings: enabled, name, mode (mask/value),
        blend, strength 0..1, attributes, low, high, input_low, input_high, clone_space,
        point_sampling, point_detail, growth_output (field or a Growth output), echo_*, remap points,
        value_type (scalar/vector2/color/text; text replaces a Text object's Text Content or an image's Image Source).
        Changes key enabled tracks/Auto Key."""
        return invoke(attached().document.fields.set_layers, lists, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_field_assign(source: str, destinations: list[dict], expected: dict, attributes: list[str] | None = None,
                           operation_id: str | None = None) -> dict:
        """Add an existing Field as another layer reference ({owner, parent?, index?} gaps; default the
        end), as dragging it onto the Fields list does; a path/primitive/image source creates a Path or
        Image Field under each owner with it as the live input. Selects the owners. An owner may be an FX id;
        attributes are then its Field targets (e.g. blur_radius; a Lens Flare's only target is lens_flare.occlusion:
        its Field layers occlude the light)."""
        return invoke(attached().document.fields.assign, source, destinations, attributes=attributes,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_field_objects(field: str, list_name: str, objects: list[str], expected: dict,
                            operation_id: str | None = None) -> dict:
        """Replace one of a Field's object lists in one undo step: a Growth Field's sources (artwork the front
        travels through), seeds (start points) or bridges (paths joining shapes); a Curvature Field's sources or
        occluders; an Object Field's objects."""
        return invoke(attached().document.fields.set_objects, field, list_name, objects, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_field_effectors(owner: str, effectors: list[dict], expected: dict,
                              operation_id: str | None = None) -> dict:
        """Replace a Cloner/Text/Blend/point generator's ordered Effector list: [{effector, strength?,
        member_anchor?, text_grouping?}]; omitted Effectors are unassigned, listed ones keep unspecified
        fields, new ones default to strength 1."""
        return invoke(attached().document.fields.set_effectors, owner, effectors, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_field_profile(targets: list[str], profile: str, points: list[dict], expected: dict,
                            replace_values: bool = False, operation_id: str | None = None) -> dict:
        """Edit a Field/Effector remap curve (remap, along-remap, noise-remap, step-remap, shader-remap,
        sampler-remap) through the inspector curve's command; the first target is primary. Points
        {id?, position?, value?, in_handle?, out_handle?, linked?}; ids from vecto_field_describe."""
        return invoke(attached().document.fields.set_profile, targets, profile, points,
                      replace_values=replace_values, expected=expected, operation_id=operation_id)
