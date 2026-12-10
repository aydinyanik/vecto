"""API-019 swatch and asset library tools, registered on the stdio server by ``register``."""


def register(server, attached, invoke, read, edit):
    @server.tool(annotations=read)
    def vecto_material_describe(ids: list[str] | None = None, owners: list[str] | None = None) -> dict:
        """Document Materials and Material tags, including owner, Material link, Surface and Enabled property address.
        Use property editing for Enabled and the existing constraint tag remove/rename operations for tag identity."""
        return invoke(attached().document.materials.describe, ids, owners=owners)

    @server.tool(annotations=edit)
    def vecto_material_edit(kind: str, expected: dict, targets: list[str] | None = None,
                            material: str | None = None, surface: dict | None = None,
                            name: str | None = None, output_size: int | None = None,
                            preview_size: int | None = None, operation_id: str | None = None) -> dict:
        """Atomic commands: create(name), duplicate/rename/delete/reset_imported(material targets), delete_unused,
        assign(object targets, material, surface), remove_tags/relink/surface(tag targets), make_unique(one tag),
        restore_imported(one reference), select_users(material targets). Surface=null is All Slots; otherwise
        {reference, revision, node, primitive} must identify the tag owner's mesh slot. Delete empties links;
        reset_imported changes base overrides only and retains keys. Make Unique copies tracks and selects the copy.
        assign/relink also take a Material object id (kind material): the mesh then shows its channels live.
        output_size(Material object targets, output_size 256/512/1024/2048/4096/8192): the texture's pixels on the
        artboard's longer side, one undo step, not animatable; nothing moves on the artboard.
        preview_size(Material object targets, preview_size 1024/2048/4096, or 0 for the Output Size): the largest
        texture the canvas, the 3D Preview and material tags draw; rendered files keep output_size."""
        options = {"output_size": output_size} if output_size is not None else {}
        if preview_size is not None:
            options["preview_size"] = preview_size
        return invoke(attached().document.materials.edit, kind, targets, material=material, surface=surface,
                      name=name, expected=expected, operation_id=operation_id, **options)

    def swatches():
        return attached().document.swatches

    def libraries():
        return attached().document.libraries

    @server.tool(annotations=read)
    def vecto_swatch_describe(ids: list[str] | None = None) -> dict:
        """Document swatches: groups, swatches (id, name, type global|plain|spot, kind color|gradient, group, index,
        color, stops, uses, used_by, animated, library) in stored order, recent colours and derived Document Colors.
        Colours are {type: color, encoding, rgba|lab|cmyk}."""
        return invoke(swatches().describe, ids)

    @server.tool(annotations=edit)
    def vecto_swatch_create(name: str, expected: dict, color: dict | None = None, stops: list[dict] | None = None,
                            type: str = "global", group: str | None = None, is_group: bool = False,
                            operation_id: str | None = None) -> dict:
        """Create a colour swatch (color) or gradient swatch (2-256 stops {offset 0-1, color, interpolation?,
        midpoint?}) of type
        global|plain|spot, optionally in a group; is_group=true creates a swatch group named name instead."""
        if is_group:
            return invoke(swatches().create_group, name, expected=expected, operation_id=operation_id)
        return invoke(swatches().create, name, color=color, stops=stops, type=type, group=group, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_swatch_organize(kind: str, expected: dict, swatch: str | None = None, ids: list[str] | None = None,
                              group: str | None = None, name: str | None = None, index: int | None = None,
                              type: str | None = None, collapsed: bool = True, delete_members: bool = False,
                              order: str = "hue_then_luma", operation_id: str | None = None) -> dict:
        """Organize swatches, one undo step: kind rename (swatch, name), rename_group (group, name), duplicate (swatch),
        move (swatch, group ""=ungrouped, index), delete (ids; uses become local), delete_group (group,
        delete_members), collapse_group (group, collapsed), set_type (swatch, type global|plain|spot), sort (order
        hue|luma|hue_then_luma: Apply Sort Order)."""
        s, o = swatches(), {"expected": expected, "operation_id": operation_id}
        actions = {
            "rename": lambda: s.rename(swatch, name, **o), "rename_group": lambda: s.rename_group(group, name, **o),
            "duplicate": lambda: s.duplicate(swatch, **o), "move": lambda: s.move(swatch, index, group=group or "", **o),
            "delete": lambda: s.delete(ids or [], **o),
            "delete_group": lambda: s.delete_group(group, delete_members=delete_members, **o),
            "collapse_group": lambda: s.collapse_group(group, collapsed, **o),
            "set_type": lambda: s.set_type(swatch, type, **o), "sort": lambda: s.sort(order, **o)}
        if kind not in actions:
            raise ValueError(f"kind is one of {', '.join(actions)}")
        return invoke(actions[kind])

    @server.tool(annotations=edit)
    def vecto_swatch_edit(ids: list[str], expected: dict, color: dict | None = None, stops: list[dict] | None = None,
                          operation_id: str | None = None) -> dict:
        """Set one color on 1-64 colour swatches (keys like the Swatches picker under Auto Key / existing tracks;
        linked fills follow), or the stops of one gradient swatch."""
        return invoke(swatches().edit, ids, color=color, stops=stops, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_swatch_apply(kind: str, expected: dict, swatch: str | None = None, entries: list[dict] | None = None,
                           mode: str = "automatic", to: str | None = None, color: dict | None = None,
                           name: str | None = None, operation_id: str | None = None) -> dict:
        """kind apply: swatch onto entries [{target, entry}] (fill/stroke colour) or [{target, entry, stop}] (gradient
        stop colour); mode automatic (Global/Spot link, Plain copies), copy or link. kind make_unique: unlink entries.
        kind replace: relink every use of swatch to the swatch `to`. kind convert: Convert to Global of an exact
        color under name. kind link_colors: link entries[1:] with the solid colour of entries[0] through its
        Global swatch, or a new Global swatch entries[0] links to as well. One undo step; refusals change nothing."""
        s, o = swatches(), {"expected": expected, "operation_id": operation_id}
        if kind == "apply":
            return invoke(s.apply, swatch, entries or [], mode=mode, **o)
        if kind == "make_unique":
            return invoke(s.make_unique, entries or [], **o)
        if kind == "replace":
            return invoke(s.replace, swatch, to, **o)
        if kind == "convert":
            return invoke(s.convert, color, name, **o)
        if kind == "link_colors":
            refs = entries or []
            return invoke(s.link_colors, refs[0] if refs else None, refs[1:], **o)
        raise ValueError("kind is apply, make_unique, replace, convert or link_colors")

    @server.tool(annotations=edit)
    def vecto_swatch_ase(direction: str, path: str, expected: dict, overwrite: bool = False,
                         operation_id: str | None = None) -> dict:
        """direction import: read an absolute .ase file into the document swatches (Import ASE, one undo step).
        direction export: write the colour swatches to an absolute .ase path (existing files need overwrite; no
        undo step; gradients skipped, alpha dropped)."""
        if direction == "import":
            return invoke(swatches().import_ase, path, expected=expected, operation_id=operation_id)
        if direction == "export":
            return invoke(swatches().export_ase, path, overwrite=overwrite, expected=expected, operation_id=operation_id)
        raise ValueError("direction is import or export")

    @server.tool(annotations=read)
    def vecto_library_query(text: str | None = None, tags: list[str] | None = None, categories: list[str] | None = None,
                            kinds: list[str] | None = None, favorites: bool = False, offset: int = 0,
                            limit: int = 50) -> dict:
        """Search the user asset library like the Assets panel (relevance-ranked; tags/categories exact; kinds
        vector|image|native). One page (limit <= 200) of {id, name, kind, file, tags, categories, collection,
        favorite, placeable, inputs} plus total and the library folder; inputs lists a setup preset's {id, name,
        binding, required, collection, defaults}. Reads only the library."""
        return invoke(libraries().query, text, tags=tags, categories=categories, kinds=kinds, favorites=favorites,
                      offset=offset, limit=limit)

    @server.tool(annotations=read)
    def vecto_preset_inputs_describe(target: str) -> dict:
        """List placed preset IDs, input schemas, accepted types and current ordered object bindings."""
        return invoke(libraries().describe_inputs, target)

    @server.tool(annotations=edit)
    def vecto_preset_unpack(target: str, placement: str, expected: dict,
                            operation_id: str | None = None) -> dict:
        """Unpack a setup to ordinary hierarchy and controller properties in one undo step.
        Preserve artwork, transforms, all animation and live links; remove input replacement metadata."""
        return invoke(libraries().unpack, target, placement, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_library_save(targets: list[str], name: str, expected: dict, tags: list[str] | None = None,
                           categories: list[str] | None = None, collection: str | None = None,
                           inputs: list[dict] | None = None, replace: str | None = None,
                           exposed: list[dict] | None = None, interface: dict | None = None, operation_id: str | None = None) -> dict:
        """Save explicit hierarchy roots (one artboard) to the asset library as an editable native asset (Save
        Selection to Library; writes one new asset folder, undo removes it). Returns the new asset id. inputs makes
        a setup preset: [{name, defaults: [object ids inside the targets], binding: owned|referenced, required,
        collection}]; owned inputs replace nested defaults in place, referenced ones retarget explicit references. replace=<asset id> updates that
        main-library native asset in place instead (Edit Asset save; not undoable). exposed adds Interface widgets:
        [{object, property, label?, group?}]; placed, each is a custom property of the preset group driving that
        parameter (query lists them under interface). interface adds manual controls/groups using the
        vecto_interface_replace schema. Exposed entries may share a row UUID to pair adjacent controls."""
        return invoke(libraries().save, targets, name, tags=tags, categories=categories, collection=collection,
                      inputs=inputs, replace=replace, exposed=exposed, interface=interface, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_library_place(asset: str, expected: dict, mode: str = "normal", references: list[str] | None = None,
                            primary: str | None = None, animation: str = "preserve_current", name: str | None = None,
                            inputs: dict[str, list[str]] | None = None, operation_id: str | None = None) -> dict:
        """Insert a native library asset as an editable hierarchy (Insert Native Asset): mode normal (active
        artboard), child, parent (wrap) or sibling with explicit references. SVG/image assets: vecto_media_place
        with their file; templates: vecto_document_open. A setup preset (query shows inputs) applies instead
        (Apply Setup Preset, one undo step): inputs maps input ids to object ids; empty optional inputs keep their
        defaults, required inputs must be named; references are refused."""
        return invoke(libraries().place, asset, mode=mode, references=references, primary=primary, animation=animation,
                      name=name, inputs=inputs, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_library_tag(asset: str, expected: dict, add: list[str] | None = None, remove: list[str] | None = None,
                          operation_id: str | None = None) -> dict:
        """Add/remove tags on one library asset (case-insensitive; library metadata, no undo step)."""
        return invoke(libraries().tag, asset, add=add, remove=remove, expected=expected, operation_id=operation_id)
