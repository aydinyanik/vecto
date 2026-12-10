"""Appearance (fills/strokes), Style tags and FX stacks as small objects, and the ``Shape`` family.

``Styled`` is shared by every family the desktop gives an appearance and Style tags (shapes, groups, generators,
Live Booleans). Each edit is one native command (API-014/015) through the session's state guard.
"""
from ..jobs import Job, submit
from ..node import Node, Record, node_id
from ..values import Choice, Color, decode, encode
from .field import FieldOwner


def plain(value):
    """An appearance/FX value: colours as explicit colour objects, enum members as their token."""
    if isinstance(value, Color):
        return encode(value)
    if isinstance(value, Choice):
        return value.value
    if isinstance(value, Node):
        return value.id
    if isinstance(value, (list, tuple)):
        return [plain(item) for item in value]
    return value


def entry_values(values: dict) -> dict:
    return {name: plain(value) for name, value in values.items()}


class Paint(Record):
    """A fill's material (``type``, mapping, extend, interpolation, ramp window, ``stops``, ``noise``)."""

    @property
    def stops(self) -> list:
        """Gradient stops as ``(offset, Color)`` pairs."""
        return [(stop["offset"], decode(stop["color"])) for stop in self.data.get("stops") or ()]


class AppearanceEntry(Record):
    """One fill or stroke of a node's base appearance (index 0 is the bottom): ``id``, ``kind``, ``enabled``,
    ``color``, ``opacity``, ``blend_mode``, ``overprint``, ``part`` (the generator part it paints: ``all``, or
    Bezier Handles' ``anchors``, ``handles`` or ``lines``), ``paint`` (fills) and ``stroke`` (stroke settings)."""

    @property
    def color(self):
        return decode(self.data.get("color"))

    @property
    def paint(self):
        return Paint(self.node, self.data["paint"]) if self.data.get("paint") else None

    @property
    def stroke(self):
        return Record(self.node, self.data["stroke"]) if self.data.get("stroke") else None

    @property
    def ref(self) -> dict:
        return {"target": self.node.id, "entry": self.data["id"]}

    def _mutate(self, operation, *args, **kwargs) -> dict:
        return self.node.session.mutate(operation, *args, **kwargs)

    @property
    def _rpc(self):
        return self.node.session.rpc.document.appearance

    def _fresh(self, entry_id: str) -> "AppearanceEntry":
        return next(e for e in self.node.appearance if e.id == entry_id)

    @staticmethod
    def set_all(entries, **values):
        """Set values on several entries of any nodes in ONE edit (one undo step)."""
        entries = list(entries)
        entries[0].node.session.mutate(entries[0]._rpc.set, [e.ref for e in entries], **entry_values(values))

    def set(self, **values) -> "AppearanceEntry":
        """``enabled``, ``color``, ``opacity``, ``blend_mode``, ``overprint``; strokes also ``stroke_width``,
        ``stroke_alignment``, ``stroke_cap``, ``stroke_join``, ``miter_limit``, ``dash_pattern``, ``dash_offset``."""
        self._mutate(self._rpc.set, [self.ref], **entry_values(values))
        return self._fresh(self.id)

    def set_paint(self, type: str) -> "AppearanceEntry":
        """Switch a fill to solid, linear_gradient, radial_gradient, conic_gradient, diamond_gradient,
        sdf_gradient, noise, data_gradient, pattern, curvature or thickness."""
        self._mutate(self._rpc.paint, [self.ref], type)
        return self._fresh(self.id)

    @property
    def source(self):
        """The Source of an SDF/Pattern/Curvature/Thickness fill (a Node), or ``None`` (Self / none)."""
        source = (self.data.get("paint") or {}).get("source")
        return self.node.document.node(source) if source else None

    def set_source(self, source) -> "AppearanceEntry":
        """The fill's Source picker: a Pattern object for a Pattern fill, a geometry-producing node for SDF,
        Curvature and Thickness fills, or ``None`` (Self; Pattern: none). Keyed like the picker; one undo step."""
        self._mutate(self._rpc.source, [self.ref], plain(source))
        return self._fresh(self.id)

    def set_data(self, channel: str | None = None, low: float | None = None, high: float | None = None, *,
                 auto_range: bool = False) -> "AppearanceEntry":
        """A Data Gradient fill (FLIP Fluid/Granular): ``channel`` speed, vorticity, age, depth or foam, the values at
        the ramp's ends, or ``auto_range`` (Min/Max from the channel's values at the playhead, as Auto Range)."""
        fields = {k: v for k, v in (("data_channel", channel), ("data_low", low), ("data_high", high)) if v is not None}
        if auto_range:
            fields["data_auto_range"] = True
        self._mutate(self._rpc.material, [self.ref], fields)
        return self._fresh(self.id)

    def set_material(self, **fields) -> "AppearanceEntry":
        """Material parameters (``extend``, ``interpolation``, ``ramp_offset``, ``mapping_transform``, …)."""
        self._mutate(self._rpc.material, [self.ref], entry_values(fields))
        return self._fresh(self.id)

    def set_gradient(self, stops) -> "AppearanceEntry":
        """Replace the ramp with 2-256 ``(offset, Color)`` stops, or dicts ``{offset, color, interpolation, midpoint}``.
        ``interpolation`` (``linear``, ``smooth``, ``ease_in``, ``ease_out``, ``sharp``) and ``midpoint`` (0.05-0.95)
        shape the section arriving at the stop from the previous one and default to ``linear`` and 0.5."""
        stops = [s if isinstance(s, dict) else {"offset": s[0], "color": plain(s[1])} for s in stops]
        self._mutate(self._rpc.gradient, [self.ref], stops)
        return self._fresh(self.id)

    def set_component(self, component: str, value: float) -> "AppearanceEntry":
        """The OKLCH ``lightness``/``chroma``/``hue`` or ``alpha`` of the entry colour."""
        self._mutate(self._rpc.component, [self.ref], component, value)
        return self._fresh(self.id)

    def duplicate(self, index: int | None = None) -> "AppearanceEntry":
        receipt = self._mutate(self._rpc.duplicate, self.node.id, self.id, index=index)
        return self._fresh(receipt["created"][0])

    def remove(self):
        self._mutate(self._rpc.remove, self.node.id, self.id)

    def move(self, index: int) -> "AppearanceEntry":
        self._mutate(self._rpc.move, self.node.id, self.id, index)
        return self._fresh(self.id)


class Effect(Record, FieldOwner):
    """One FX in a Style tag's stack (index 0 runs first): ``id``, ``kind``, ``name``, ``enabled``, ``group``,
    ``parameters`` (field -> authored value) and ``animated`` fields. Its Fields tab is a ``FieldOwner``:
    ``field_layers``, ``set_field_layers`` and ``add_field(field, attributes=[...])`` with this FX's Field targets."""

    def __init__(self, node: Node, data: dict, style: str):
        super().__init__(node, data)
        self.style = style

    @property
    def session(self):
        return self.node.session

    @property
    def document(self):
        return self.node.document

    @property
    def ref(self) -> dict:
        return {"style": self.style, "effect": self.data["id"]}

    @property
    def _rpc(self):
        return self.node.session.rpc.document.effects

    def _mutate(self, operation, *args, **kwargs) -> dict:
        return self.node.session.mutate(operation, *args, **kwargs)

    def _fresh(self, effect_id: str) -> "Effect":
        return next(e for e in self.node.effects if e.id == effect_id)

    @staticmethod
    def set_all(effects, **parameters):
        """Set parameters on several FX (any Style tags) in ONE edit; each FX must carry every field."""
        effects = list(effects)
        effects[0]._mutate(effects[0]._rpc.set, [e.ref for e in effects], entry_values(parameters))

    def set(self, **parameters) -> "Effect":
        """FX parameters by catalog field; keyed like the inspector.

        Source fields (``light_wrap.source_object``, ``st_map.source_object``, ``tone.matte_source``, …) accept a
        node, an object UUID, None, or a branch dict with owner, definition and group (``set_source``).
        Fields drive parameters through ``add_field`` (this FX is the Field layer owner)."""
        self._mutate(self._rpc.set, [self.ref], entry_values(parameters))
        return self._fresh(self.id)

    def set_ramp(self, stops) -> "Effect":
        """Replace the color ramp (Gradient Map, Noise, Light Rays, ...) with 2-256 ``(offset, Color)`` stops, or dicts
        ``{offset, color, interpolation, midpoint}`` shaping the section arriving at each stop."""
        stops = [s if isinstance(s, dict) else {"offset": s[0], "color": plain(s[1])} for s in stops]
        self.session.mutate(self.session.rpc.document.effects.set_ramp, [self.ref], stops)
        return self

    def profile(self, curve: str | None = None) -> dict | list:
        """One curve (falloff, remap, response, profile, Curves/HSV Curves channel; the kind's catalog
        ``profiles``) as ``{curve, label, minimum, maximum, points, displayed_points, animated, ...}``, or every
        curve of this FX as a list when ``curve`` is None."""
        profiles = self.session.call(self._rpc.profiles, self.style, self.id, curve)["profiles"]
        return profiles if curve is None else profiles[0]

    def set_profile(self, curve: str, points, *, replace_values: bool = False) -> "Effect":
        """Set one curve to 2-64 points, from position 0 to 1: dicts ``{id?, position?, value?, in_handle?,
        out_handle?, linked?}`` or ``(position, value)`` pairs. An ``id`` keeps a current point; the first and
        last points keep the endpoints. Keyed like the inspector's curve editor (Auto Key, enabled tracks);
        ``replace_values`` is its whole-profile apply."""
        points = [p if isinstance(p, dict) else {"position": p[0], "value": p[1]} for p in points]
        self._mutate(self._rpc.set_profile, self.style, self.id, curve, points, replace_values=replace_values)
        return self._fresh(self.id)

    def set_source(self, field: str, source) -> "Effect":
        """One FX source picker (``reference`` fields in the FX catalog, e.g. ``light_wrap.source_object`` /
        ``light_wrap.point_object``): a node or ID, ``None``, or an FX branch output ``{owner, definition, group}``.
        Refuses ``not_found``, ``wrong_kind`` (a target the picker cannot read) and ``cycle``; keyed like the
        picker (Step)."""
        return self.set(**{field: source})

    def set_halftone_shapes(self, shapes) -> "Effect":
        """Replace a Halftone FX's Shape Set (``halftone.shapes``, catalog type ``reference_list``) with up to 64
        distinct vector objects (nodes or IDs), in mark order; an empty list clears it. Not keyed; one undo step.
        Refuses ``not_found`` and ``wrong_kind`` (an object that is not a vector source)."""
        return self.set(**{"halftone.shapes": list(shapes)})

    def set_enabled(self, enabled: bool) -> "Effect":
        self._mutate(self._rpc.set_enabled, self.style, self.id, enabled)
        return self._fresh(self.id)

    def duplicate(self, index: int | None = None) -> "Effect":
        return self._fresh(self._mutate(self._rpc.duplicate, self.style, self.id, index=index)["created"][0])

    def remove(self):
        self._mutate(self._rpc.remove, self.style, self.id)

    def move(self, index: int) -> "Effect":
        self._mutate(self._rpc.move, self.style, self.id, index)
        return self._fresh(self.id)

    def move_to(self, target, *, anchor=None, position: str = "after") -> None:
        """Move this FX to another Style or object; see ``move_all``. Read it again from the target."""
        Effect.move_all([self], target, anchor=anchor, position=position)

    @staticmethod
    def move_all(effects, target, *, anchor=None, position: str = "after") -> None:
        """Move several FX (any Style tags) in ONE edit to a node or Style ID, keeping IDs, animation and bound
        masks. ``anchor`` is an FX of a Style target and ``position`` is before, after or inside (its FX Group);
        without one they go to the end of the stack, outside groups."""
        effects = list(effects)
        effects[0]._mutate(effects[0]._rpc.move_to, [e.ref for e in effects], getattr(target, "id", target),
                           anchor=getattr(anchor, "id", anchor), position=position)

    @staticmethod
    def remove_all(effects) -> None:
        """Delete several FX (any Style tags) in ONE edit."""
        effects = list(effects)
        effects[0]._mutate(effects[0]._rpc.remove_many, [e.ref for e in effects])


class FxBaker(Effect):
    """An FX Baker item (API-036): stores the result of every FX above it. ``configure`` edits Format / Range /
    Auto Re-bake (one undo step, never keyed); ``bake`` runs the inspector's Bake or Re-bake Stale as a ``Job``
    (cache files only, no undo step); ``clear_bake`` deletes its stored frames; ``bake_info`` describes them."""

    @property
    def bake_info(self) -> Record:
        """``status`` (not_baked|baking|baked|stale|partially_stale|partially_baked), ``format``, ``range``,
        ``auto_rebake``, ``frames`` {first, last, count, baked, stale, missing}, ``runs``, ``disk_bytes``, ``folder``,
        ``progress``, ``message``, ``owners``."""
        data = self.node.session.call(self._rpc.bake_describe, [self.ref])["bakers"][0]
        return Record(self.node, data)

    def configure(self, *, format: str | None = None, range: str | None = None,
                  auto_rebake: bool | None = None) -> "FxBaker":
        """Format ``lossless``/``compact``, Range ``playback_range``/``whole_timeline``/``current_frame``."""
        values = {"fx_baker.format": format, "fx_baker.range": range, "fx_baker.auto_rebake": auto_rebake}
        return self.set(**{name: value for name, value in values.items() if value is not None})

    def bake(self, *, stale_only: bool = False) -> Job:
        """Bake the range's missing and stale frames (``stale_only``: Re-bake Stale); ``wait()`` returns the final
        record, a stop such as a full quota raises ``Refused``."""
        return submit(self.node.session, self._rpc.bake, [self.ref], mode="rebake_stale" if stale_only else "bake")

    def clear_bake(self) -> "FxBaker":
        """Clear Bake (not undoable; the document is unchanged)."""
        self._mutate(self._rpc.clear_bake, [self.ref])
        return self


class FocusBlur(Effect):
    """A Depth of Field FX (kind ``focus_blur``): its lens and view are ``focus_blur.*`` catalog parameters
    of ``set``, its depth Image the reference ``focus_blur.depth_source`` (``None`` is Auto) and its aperture artwork
    the reference ``focus_blur.aperture_source`` (``None`` is the iris); ``focus_at`` is the canvas focus pipette and
    ``aperture_preset`` makes aperture artwork from a named shape."""

    def aperture_preset(self, preset: str) -> "FocusBlur":
        """Create editable aperture artwork from a preset (Circle, Triangle, Square, Pentagon, Hexagon, Octagon, Donut,
        Star 3, Star 4, Star 5, Heart or Cross) and assign it, one undo step, keyed like the inspector."""
        self._mutate(self._rpc.focus_blur_aperture_preset, self.style, self.id, preset)
        return self

    def focus_at(self, point) -> "FocusBlur":
        """Set Focus Distance to the depth under ``point`` ``(x, y)`` (document coordinates), one undo step, keyed
        like the inspector."""
        self._mutate(self._rpc.focus_blur_focus_at, self.style, self.id, point)
        return self._fresh(self.id)


class LensFlareElement(Record):
    """One Lens Flare element (LF-1), back to front: ``id`` (stable across reorder and duplicate), ``index``,
    ``kind`` (glow|streak|ghost_chain|lens_dirt|ring|hoop|multi_streak|iris|starburst|glint|sparkle|shimmer|caustic|
    textured|lens_orbs|chroma_fan|moon|image_ghost),
    ``kind_name``, ``name``, ``enabled``, ``amount``, ``curves`` (response curves as ``[position, value]`` points),
    ``parameters`` (the
    family's fields, e.g. ``core_radius``/``halo_radius`` for a Glow, ``length``/``thickness`` for a Streak,
    ``count``/``size_from`` for a Ghost Chain, and every family's ``occlusion_response``: brightness × the light's
    visibility^response, 0 ignores occluders) and ``animated`` fields; ``color`` and ``ramp`` as Colors."""

    def __init__(self, flare: "LensFlare", data: dict):
        super().__init__(flare.node, data)
        self.flare = flare

    @property
    def color(self) -> Color:
        return decode(self.data["color"])

    @property
    def ramp(self) -> list:
        """The Ghost Chain colour ramp as ``(offset, Color)`` pairs (empty: the element uses ``color``)."""
        return [(stop["offset"], decode(stop["color"])) for stop in self.data.get("ramp") or ()]

    def _edit(self, operation, *args, **kwargs) -> dict:
        return self.flare._mutate(operation, self.flare.style, self.flare.id, *args, **kwargs)

    def set(self, **fields) -> "LensFlareElement":
        """Element fields in one undo step (``amount``, family attributes, ``enabled``, ``color``), keyed like the
        inspector; a field of another family refuses ``not_applicable``."""
        self._edit(self.flare._rpc.lens_flare_set_element, self.id, entry_values(fields))
        return self.flare.element(self.id)

    def set_ramp(self, stops) -> "LensFlareElement":
        """Replace a Ghost Chain ramp with 2-16 ``(offset, Color)`` stops or dicts ``{offset, color, interpolation,
        midpoint}`` (or none: use ``color``)."""
        ramp = [{**{k: s[k] for k in ("interpolation", "midpoint") if k in s},
                 "offset": s["offset"], "color": plain(s["color"])} if isinstance(s, dict)
                else {"offset": s[0], "color": plain(s[1])} for s in stops]
        self._edit(self.flare._rpc.lens_flare_set_element, self.id, ramp=ramp)
        return self.flare.element(self.id)

    def set_curves(self, **curves) -> "LensFlareElement":
        """Response curves (LF-2a) in one undo step: ``center_response``, ``edge_response`` or ``angle_response`` as
        ``[(position, value), ...]`` from position 0 to 1 with values 0 to 1 (``[]`` flat, no effect)."""
        self._edit(self.flare._rpc.lens_flare_set_element, self.id, curves=curves)
        return self.flare.element(self.id)

    def set_enabled(self, enabled: bool) -> "LensFlareElement":
        return self.set(enabled=enabled)

    def set_texture(self, texture=None, image=None) -> "LensFlareElement":
        """A Textured element's source (LF-5), or the texture inside a Ghost Chain's, Iris's or Lens Orbs' ghosts
        (LF-7), in one undo step: ``texture`` a built-in optical texture by name or index (``LensFlare.textures()``;
        ``"none"`` keeps a ghost's plain fill), ``image`` a document image (a Node or ID) drawn instead, ``""`` to
        go back to the texture. Keyed like the inspector (both hold between keys)."""
        fields = {}
        if texture is not None:
            fields["texture"] = texture
        if image is not None:
            fields["image"] = getattr(image, "id", image)
        self._edit(self.flare._rpc.lens_flare_set_element, self.id, fields)
        return self.flare.element(self.id)

    def rename(self, name: str) -> "LensFlareElement":
        self._edit(self.flare._rpc.lens_flare_rename_element, self.id, name)
        return self.flare.element(self.id)

    def duplicate(self, index: int | None = None) -> "LensFlareElement":
        receipt = self._edit(self.flare._rpc.lens_flare_duplicate_element, self.id, index=index)
        return self.flare.element(receipt["created"][0])

    def remove(self):
        self._edit(self.flare._rpc.lens_flare_remove_element, self.id)

    def move(self, index: int) -> "LensFlareElement":
        self._edit(self.flare._rpc.lens_flare_move_element, self.id, index)
        return self.flare.element(self.id)

    def move_to_group(self, group=None) -> "LensFlareElement":
        """Move into a group (a LensFlareGroup or its ID; after its last member) or, with None, out of its group."""
        group_id = group.id if isinstance(group, LensFlareGroup) else group
        self._edit(self.flare._rpc.lens_flare_move_to_group, self.id, group_id)
        return self.flare.element(self.id)


class LensFlareGroup(Record):
    """A Lens Flare element group (LF-2b): ``id``, ``index``, ``name``, ``enabled`` (off mutes every member),
    ``parameters`` (``strength``, ``offset_x``, ``offset_y``, ``stretch``: brightness, a move in artboard units and
    the members' spread from the light), ``tint``, ``members`` (element IDs) and ``animated`` fields."""

    def __init__(self, flare: "LensFlare", data: dict):
        super().__init__(flare.node, data)
        self.flare = flare

    @property
    def tint(self) -> Color:
        return decode(self.data["tint"])

    def set(self, **fields) -> "LensFlareGroup":
        """Group fields in one undo step (``strength``, ``offset_x``, ``offset_y``, ``stretch``, ``enabled``,
        ``tint``), keyed like the inspector."""
        self.flare._mutate(self.flare._rpc.lens_flare_set_group, self.flare.style, self.flare.id, self.id,
                           entry_values(fields))
        return self.flare.group(self.id)

    def rename(self, name: str) -> "LensFlareGroup":
        self.flare._mutate(self.flare._rpc.lens_flare_set_group, self.flare.style, self.flare.id, self.id, name=name)
        return self.flare.group(self.id)

    def ungroup(self):
        """Remove the group; its members stay in place, ungrouped."""
        self.flare._mutate(self.flare._rpc.lens_flare_ungroup, self.flare.style, self.flare.id, self.id)


class LensFlare(Effect):
    """A Lens Flare FX (LF-1). Light and Look values are ordinary parameters of ``set`` (``lens_flare.strength``,
    ``lens_flare.source_mode``, ``lens_flare.position_x``, ``lens_flare.intensity``, ``lens_flare.light_color`` …;
    ``set_source("lens_flare.light_object", node)`` follows an object; ``lens_flare.dirt_*`` and
    ``set_source("lens_flare.dirt_image", source)`` set the lens-surface mask: an image, video, live object or FX
    output ``{owner, definition, group}`` such as a Rain Drops group, read every frame). ``elements`` is the ordered element list,
    ``look`` the starter look the FX still matches; each edit is one undo step. No parameter is a Field target:
    occluders block the light — ``occluders`` (Mask objects, ``add_occluder``) and the FX's Field layers
    (``add_field``/``field_layers``, target ``lens_flare.occlusion``)."""

    def _describe(self) -> dict:
        return self.node.session.call(self._rpc.lens_flare_describe, [self.ref])["effects"][0]

    @property
    def look(self) -> str | None:
        """``clean_spherical``, ``anamorphic_night``, ``desert_sun``, ``hyperdrive``, ``subtle_glint`` or None."""
        return self._describe()["look"]

    @property
    def lights(self) -> int:
        """How many lights the flare draws in the published frame (LF-4a): 1 for a Point or a plain Light Object, one
        per member when the Light Object is a population (Cloner, particle emitter, generator, Group), at most
        ``lens_flare.max_lights``; 0 before the frame is evaluated."""
        return self._describe()["lights"]

    @property
    def source_kind(self) -> str:
        """What gives the lights: ``point``, ``object`` (one light following an object), a population ``cloner``,
        ``particles``, ``generator`` or ``group``, or ``bright_spots`` (``lens_flare.source_mode`` = ``bright_spots``:
        the layer's own brightest spots, LF-4b). Population values (``lens_flare.use_member_color``/``_opacity``/
        ``_size``, ``max_lights``, ``center_falloff``, ``vary_intensity``/``_rotation``/``_spacing``,
        ``variation_seed``), the Bright Spots values (``lens_flare.spot_threshold``, ``spot_spacing``,
        ``spot_size_by_area``, ``spot_stability``, ``spot_color_from_image``, ``spot_intensity_from_brightness``) and
        ``lens_flare.quality`` (``exact``|``fast``) are ordinary ``set`` parameters."""
        return self._describe()["source_kind"]

    @property
    def detected_lights(self) -> int | None:
        """Bright Spots (LF-4b): how many lights the GPU detection found in the last rendered frame, or None before a
        render has reported. Detection never reads pixels back for rendering; the count arrives asynchronously after
        the frame is drawn, so describe again after a render if it is None."""
        return self._describe().get("detected_lights")

    @property
    def spots(self) -> list:
        """Bright Spots (LF-4b): the detected lights' positions ``[x, y]`` in artboard units (Offset included) from the
        same asynchronous report as :attr:`detected_lights` (empty before it arrives)."""
        return self._describe().get("spots") or []

    @property
    def elements(self) -> list:
        return [LensFlareElement(self, data) for data in self._describe()["elements"]]

    def element(self, element_id: str) -> LensFlareElement:
        return next(e for e in self.elements if e.id == element_id)

    @property
    def groups(self) -> list:
        """Element groups (LF-2b) in list order."""
        return [LensFlareGroup(self, data) for data in self._describe().get("groups") or ()]

    def group(self, group_id: str) -> LensFlareGroup:
        return next(g for g in self.groups if g.id == group_id)

    def group_elements(self, elements, name: str | None = None) -> LensFlareGroup:
        """Group Selected: elements (LensFlareElements or IDs) join a new neutral group at the first one's place."""
        ids = [e.id if isinstance(e, LensFlareElement) else e for e in elements]
        receipt = self._mutate(self._rpc.lens_flare_group_elements, self.style, self.id, ids, name=name)
        return self.group(receipt["created"][0])

    def add_element(self, kind: str, index: int | None = None) -> LensFlareElement:
        """Add an element of any kind (``glow``, ``streak``, ``ghost_chain``, ``lens_dirt``, ``ring``, ``hoop``,
        ``multi_streak``, ``iris``, ``starburst``, ``glint``, ``sparkle``, ``shimmer``, ``caustic``; default last; at most 32)."""
        receipt = self._mutate(self._rpc.lens_flare_add_element, self.style, self.id, plain(kind), index=index)
        return self.element(receipt["created"][0])

    def vary(self, seed: int = 1) -> "LensFlare":
        """Variations: a seeded take of the current look in one undo step, varied from the look's own values so
        repeated takes never drift; the Light Source, Lens Center, Aperture, occluders and animation stay."""
        self._mutate(self._rpc.lens_flare_vary, self.style, self.id, seed)
        return self

    def apply_look(self, look: str) -> "LensFlare":
        """Replace the elements and Look macros with a starter look; the Light Source and Lens Center stay."""
        self._mutate(self._rpc.lens_flare_apply_look, self.style, self.id, plain(look))
        return self._fresh(self.id)

    @property
    def preset(self) -> str | None:
        """The ID of the gallery preset whose look, elements and groups the FX still shows, or None."""
        return self._describe().get("preset")

    def apply_preset(self, preset: str, keep: bool = True) -> "LensFlare":
        """Apply a gallery preset (LF-3) in one undo step. ``keep`` keeps the Light Source, Lens Center, their
        animation and the occluders; ``keep=False`` is a full replace (light reset, Lens Flare tracks and occluders
        removed)."""
        self._mutate(self._rpc.lens_flare_apply_preset, self.style, self.id, preset, keep=keep)
        return self._fresh(self.id)

    def add_preset_elements(self, preset: str) -> list:
        """Add Its Elements: append a preset's elements and groups with fresh IDs; returns the new elements."""
        receipt = self._mutate(self._rpc.lens_flare_merge_preset, self.style, self.id, preset)
        created = set(receipt.get("created") or ())
        return [e for e in self.elements if e.id in created]

    def save_preset(self, name: str, category: str = "Cinematic", tags=None, favorite: bool = False) -> Record:
        """Save as Preset…: this FX's look, elements and groups join My Presets; returns the preset record."""
        receipt = self._mutate(self._rpc.lens_flare_save_preset, self.style, self.id, name, category=category,
                               tags=list(tags or []), favorite=favorite)
        return Record(self.node, receipt["preset"])

    def textures(self) -> dict:
        """The built-in texture libraries (LF-5): ``{"optical": [...], "surface": [...]}`` of Records (index, name,
        label). Optical textures are a Textured element's ``texture``; surface textures the Lens Surface's
        ``lens_flare.dirt_surface`` with ``lens_flare.dirt_source`` = ``"library"``, varied by
        ``lens_flare.surface_seed`` and ``lens_flare.surface_scale`` (never keyed)."""
        reply = self.node.session.call(self._rpc.lens_flare_textures)
        return {kind: [Record(self.node, data) for data in reply[kind]] for kind in ("optical", "surface")}

    def presets(self, category: str | None = None) -> list:
        """The preset library (built-in, then My Presets) as Records: id, name, category, tags, builtin,
        favorite, elements, groups."""
        reply = self.node.session.call(self._rpc.lens_flare_presets, category)
        return [Record(self.node, data) for data in reply["presets"]]

    def rename_preset(self, preset: str, name: str) -> None:
        """Rename a user preset (built-in presets are read-only)."""
        self._mutate(self._rpc.lens_flare_rename_preset, preset, name)

    def delete_preset(self, preset: str) -> None:
        """Delete a user preset."""
        self._mutate(self._rpc.lens_flare_delete_preset, preset)

    def duplicate_preset(self, preset: str) -> Record:
        """Copy any preset into My Presets; returns the copy."""
        return Record(self.node, self._mutate(self._rpc.lens_flare_duplicate_preset, preset)["preset"])

    def favorite_preset(self, preset: str, favorite: bool = True) -> None:
        """Mark or unmark a preset as a favourite."""
        self._mutate(self._rpc.lens_flare_favorite_preset, preset, favorite)

    def import_presets(self, path: str) -> list:
        """Import a ``.vflare`` preset file into My Presets; returns the new presets."""
        return [Record(self.node, data) for data in self._mutate(self._rpc.lens_flare_import_presets, path)["presets"]]

    def export_presets(self, presets, path: str) -> None:
        """Write presets (IDs) to a portable ``.vflare`` preset file."""
        self._mutate(self._rpc.lens_flare_export_presets, list(presets), path)

    @property
    def occluders(self) -> list:
        """Mask-object occluder slots in order: Records with ``id`` (the slot), ``object`` (None: an empty slot)
        and ``animated``."""
        return [Record(self.node, data) for data in self._describe().get("occluders") or ()]

    def add_occluder(self, source) -> str:
        """Add a drawn object (node or ID) between the light and the camera; returns the new slot ID."""
        receipt = self._mutate(self._rpc.lens_flare_add_occluder, self.style, self.id, node_id(source))
        return receipt["created"][0] if receipt.get("created") else next(
            o.id for o in self.occluders if o.object == node_id(source))

    def remove_occluder(self, slot: str) -> "LensFlare":
        self._mutate(self._rpc.lens_flare_remove_occluder, self.style, self.id, slot)
        return self._fresh(self.id)

    def set_occluder(self, slot: str, source=None) -> "LensFlare":
        """Point a slot at another object (None empties it); keyed with Step keys like the inspector's picker."""
        self._mutate(self._rpc.lens_flare_set_occluder, self.style, self.id, slot,
                     None if source is None else node_id(source))
        return self._fresh(self.id)


class ReactionDiffusion(Effect):
    """Reaction Diffusion FX. ``reaction_diffusion.mode`` is ``live`` (grows on the canvas in real time) or
    ``timeline`` (Evolution plus Speed over the timeline); other settings are ``reaction_diffusion.*`` parameters of ``set``.
    ``freeze`` stores the running Live pattern for renders; ``unfreeze`` removes it."""

    def freeze(self) -> "ReactionDiffusion":
        """Store the running Live pattern in the document as it is now, one undo step."""
        self._mutate(self._rpc.reaction_diffusion_freeze, self.style, self.id)
        return self._fresh(self.id)

    def unfreeze(self) -> "ReactionDiffusion":
        """Remove the frozen capture, one undo step."""
        self._mutate(self._rpc.reaction_diffusion_unfreeze, self.style, self.id)
        return self._fresh(self.id)


class Lenia(Effect):
    """Lenia FX: continuous cellular automata grown from the source. ``lenia.mode`` is ``timeline`` (Evolution plus
    Speed over the timeline) or ``live`` (grows on the canvas in real time); other settings are ``lenia.*``
    parameters of ``set`` and the Color Map is the FX color ramp (``ramp`` of ``set``). ``freeze`` stores the
    running Live creatures for renders; ``unfreeze`` removes them."""

    def freeze(self) -> "Lenia":
        """Store the running Live creatures in the document as they are now, one undo step."""
        self._mutate(self._rpc.lenia_freeze, self.style, self.id)
        return self._fresh(self.id)

    def unfreeze(self) -> "Lenia":
        """Remove the frozen capture, one undo step."""
        self._mutate(self._rpc.lenia_unfreeze, self.style, self.id)
        return self._fresh(self.id)


class FxGraph(Effect):
    """An FX Graph (FXG-1): one FX item whose filters are nodes of an image graph. Its Input, Composition, Blend
    mode and Opacity are ordinary parameters of ``set`` (``group_input``, ``group_composition``, ``blend_mode``,
    ``group_opacity``). Each filter node is an ordinary FX whose ID is the node's ID: ``add_node`` returns that
    ``Effect``, whose parameters use ``set``. ``nodes`` lists every node with its image ``inputs``; each edit is one
    undo step. Value nodes (``add_value_node``) ``drive`` FX parameters per object carrying the Style, and ``expose``
    makes a parameter a control shown with the FX Graph's settings (FXG-3)."""

    def _describe(self) -> dict:
        return self.node.session.call(self._rpc.fx_graph_describe, self.style, self.id)

    @property
    def nodes(self) -> list[dict]:
        """``id``, ``kind`` (fx_input|fx_output|fx_stage|fx_merge|fx_repeat_begin), ``effect`` (member FX kind), ``position`` and
        ``inputs`` [{port, name, source, output, overrides, mask}]. Port 0 is a filter's image; later ports are side
        inputs (for example Texture Blend Source), whose wired image replaces the picker named by ``overrides``.
        The last input of filters, Merge and Output is the Mask input (``mask``: true)."""
        return self._describe()["nodes"]

    def _node_of(self, kind: str) -> str:
        return next(n["id"] for n in self.nodes if n["kind"] == kind)

    @property
    def input_node(self) -> str:
        """The Input node: outputs ``input`` (the chosen Input) and ``original`` (the object's original)."""
        return self._node_of("fx_input")

    @property
    def output_node(self) -> str:
        return self._node_of("fx_output")

    def add_node(self, kind: str, position: tuple[float, float] = (0.0, 0.0)) -> Effect:
        """A new node holding a new FX of ``kind`` (single-input FX, frame-history FX included, ``fx_baker``,
        ``merge``, ``fx_switch`` or ``fx_repeat``, which adds a Repeat zone: see ``add_repeat``)."""
        receipt = self._mutate(self._rpc.fx_graph_add_node, self.style, self.id, kind, position=position)
        return self._fresh(receipt["created"][0])

    def add_repeat(self, position: tuple[float, float] = (0.0, 0.0)) -> tuple[str, Effect]:
        """A Repeat zone: returns its Repeat Begin node ID and its Repeat End ``Effect`` (settings
        ``repeat.iterations``, ``repeat.output`` all/last, ``repeat.draw_order``, ``repeat.include_source``).
        Nodes wired between them run once per pass. Begin's outputs: ``image`` (the zone's input on every pass),
        ``previous`` (the previous pass's result; End starts wired to it) and ``iteration`` (the pass number,
        from 0: ``drive`` a parameter of a node inside the zone, or a Switch's ``switch_index``, with it)."""
        receipt = self._mutate(self._rpc.fx_graph_add_node, self.style, self.id, "fx_repeat", position=position)
        return receipt["created"][1], self._fresh(receipt["created"][0])

    def add_switch(self, position: tuple[float, float] = (0.0, 0.0)) -> Effect:
        """A Switch node: passes one of its image inputs (ports 0-3, A to D) on, chosen by ``switch_index``, which
        wraps over the inputs up to the last connected one. Only the chosen input's nodes run."""
        return self.add_node("fx_switch", position)

    def connect(self, source, node, port: int = 0, output: str | None = None) -> "FxGraph":
        """Wire ``source`` (a node ID or member ``Effect``) into ``node``'s image input ``port`` (Merge: 0 Back,
        1 Front, 2 Mask; a filter: 0 its image, then its side inputs and its Mask input as ``nodes`` lists them;
        Output: 0 Result, 1 Mask; Switch: 0-3; Repeat Begin and End: 0); from the Input node,
        ``output`` is ``input`` or ``original``; from a Repeat Begin, ``image`` or ``previous``.
        Into a value node, ``port`` is its value input (as ``nodes`` lists them) and ``source`` a value node
        (``output`` names one of several outputs), ``input_node`` with ``output`` = a control ID, or a Repeat Begin
        with ``output`` = ``iteration``."""
        source = getattr(source, "id", source)
        node = getattr(node, "id", node)
        self._mutate(self._rpc.fx_graph_connect, self.style, self.id, source, node, port=port, output=output)
        return self

    def connect_mask(self, source, node=None, output: str | None = None) -> "FxGraph":
        """Wire ``source`` into the Mask input of ``node`` (a node ID or member ``Effect``; Output when omitted).
        The node's coverage there limits where it applies; its settings are the node's ``mask.*`` properties
        (``mask.interpretation``, ``mask.placement``, ``mask.operation``, ``mask.strength``, ``mask.feather``,
        ``mask.invert``; the FX Graph's own for Output), set like any FX property."""
        target = self.output_node if node is None else getattr(node, "id", node)
        entry = next(n for n in self.nodes if n["id"] == target)
        port = next(i["port"] for i in entry["inputs"] if i.get("mask"))
        return self.connect(source, target, port=port, output=output)

    def disconnect(self, node, port: int = 0) -> "FxGraph":
        self._mutate(self._rpc.fx_graph_disconnect, self.style, self.id, getattr(node, "id", node), port=port)
        return self

    def remove_node(self, node) -> "FxGraph":
        """Delete a filter or Merge node and its FX."""
        self._mutate(self._rpc.fx_graph_remove_node, self.style, self.id, getattr(node, "id", node))
        return self

    def move_node(self, node, position: tuple[float, float]) -> "FxGraph":
        self._mutate(self._rpc.fx_graph_move_node, self.style, self.id, getattr(node, "id", node), position)
        return self

    def duplicate_node(self, node, position: tuple[float, float]) -> Effect:
        """A copy of a filter or Merge node and its FX (settings and animation) at ``position``, reading the same
        image inputs; returns the copy's ``Effect``."""
        receipt = self._mutate(self._rpc.fx_graph_duplicate_node, self.style, self.id, getattr(node, "id", node),
                               position)
        return self._fresh(receipt["created"][0])

    def add_value_node(self, kind: str, position: tuple[float, float] = (0.0, 0.0)) -> str:
        """A new value node (``number``, ``add``, ``curve_map``, ``noise``, ``time_seconds``, ``sample_field`` …);
        returns its node ID. Set its settings with ``set_value``."""
        receipt = self._mutate(self._rpc.fx_graph_add_value_node, self.style, self.id, kind, position=position)
        return receipt["created"][0]

    def drive(self, node, field: str, source, output: str | None = None) -> "FxGraph":
        """Drive parameter ``field`` of filter or Merge ``node`` (an ID or member ``Effect``) with ``source``'s value
        output (a value node ID, ``input_node`` with ``output`` = a control ID, or a Repeat Begin with ``output`` =
        ``iteration`` for a node inside its zone: one value per pass). Each object carrying the Style gets its own
        value."""
        self._mutate(self._rpc.fx_graph_drive, self.style, self.id, getattr(node, "id", node), field,
                     getattr(source, "id", source), output=output)
        return self

    def undrive(self, node, field: str) -> "FxGraph":
        """Return parameter ``field`` of ``node`` to its own value and keys."""
        self._mutate(self._rpc.fx_graph_undrive, self.style, self.id, getattr(node, "id", node), field)
        return self

    def expose(self, node, field: str | int, name: str | None = None) -> str:
        """Expose parameter ``field`` of ``node`` as a control of this FX Graph, shown with its settings in the
        inspector; returns the control ID. Its value is ``controls``' ``value``; set it with ``set_control``. A Mode
        parameter's control takes one of its ``choices``. On a value node, ``field`` is the input port (an int)."""
        node = getattr(node, "id", node)
        if isinstance(field, int):
            receipt = self._mutate(self._rpc.fx_graph_expose, self.style, self.id, node, port=field, name=name)
        else:
            receipt = self._mutate(self._rpc.fx_graph_expose, self.style, self.id, node, field, name=name)
        return receipt["created"][0]

    @property
    def controls(self) -> list[dict]:
        """The exposed controls: ``id``, ``name``, ``type``, ``value`` (a plain number, bool, ``Color`` or mode
        token), ``minimum``, ``maximum``; Mode controls (``Enum``) list their ``choices``."""
        return [{**control, "value": decode(control["value"])} for control in self._describe()["controls"]]

    def set_control(self, control: str, value) -> "FxGraph":
        """Set control ``control`` (its ID); with Auto Key on, or when keyed, at the current frame."""
        self._mutate(self._rpc.fx_graph_set_value, self.style, self.id, self.input_node,
                     "socket." + control, plain(value))
        return self

    def set_value(self, node: str, field: str, value) -> "FxGraph":
        """Set value node ``node``'s setting ``field`` (``value`` for Number, ``input.0`` … for unwired inputs)."""
        self._mutate(self._rpc.fx_graph_set_value, self.style, self.id, node, field, plain(value))
        return self

    @property
    def groups(self) -> list[dict]:
        """The node groups: ``id``, ``name``, ``parent`` (the enclosing group, or None), ``position`` and the
        ``nodes`` they hold directly. Groups only organize the editor; the graph evaluates the same."""
        return self._describe()["groups"]

    def group(self, nodes, name: str | None = None) -> str:
        """Group ``nodes`` (IDs, member ``Effect``s or group IDs of one level) into a node group; returns its ID.
        A Repeat zone is grouped whole."""
        ids = [getattr(node, "id", node) for node in nodes]
        receipt = self._mutate(self._rpc.fx_graph_group, self.style, self.id, ids, name=name)
        return receipt["created"][0]

    def ungroup(self, group: str) -> "FxGraph":
        """Dissolve node group ``group``; its nodes return to the enclosing level."""
        self._mutate(self._rpc.fx_graph_ungroup, self.style, self.id, [group])
        return self

    def set_settings_on_card(self, node, on_card: bool = True) -> "FxGraph":
        """Show ``node``'s setting rows on its card while Node settings is In Attributes ("Show Settings on
        Card"); display state saved with the node, not animated."""
        self._mutate(self._rpc.fx_graph_set_settings_on_card, self.style, self.id, getattr(node, "id", node), on_card)
        return self


_EFFECT_CLASSES = {"fx_baker": FxBaker, "fx_graph": FxGraph, "lens_flare": LensFlare,
                   "focus_blur": FocusBlur, "reaction_diffusion": ReactionDiffusion, "lenia": Lenia}


def _effect(node: Node, data: dict, style: str) -> Effect:
    return _EFFECT_CLASSES.get(data.get("kind"), Effect)(node, data, style)


class StyleTag(Record):
    """A Style tag (left to right): ``id``, ``definition``, ``name``, ``enabled``, ``owners``, ``shared`` and its
    ``effects``. A linked tag shares its definition, so FX edits reach every owner."""

    @property
    def effects(self) -> list:
        return [_effect(self.node, effect, self.data["id"]) for effect in self.data.get("effects") or ()]

    @property
    def _rpc(self):
        return self.node.session.rpc.document.styles

    def _mutate(self, operation, *args, **kwargs) -> dict:
        return self.node.session.mutate(operation, *args, **kwargs)

    def add_effect(self, kind: str, index: int | None = None) -> Effect:
        receipt = self._mutate(self.node.session.rpc.document.effects.add, self.id, kind, index=index)
        return next(e for e in self.node.effects if e.id == receipt["created"][0])

    def link_to(self, node, index: int | None = None) -> "StyleTag":
        """Give ``node`` a new tag sharing this definition."""
        receipt = self._mutate(self._rpc.link, self.id, node_id(node), index=index)
        return _style(self.node.document.node(node_id(node)), receipt["created"][0])

    def copy_to(self, node, index: int | None = None) -> "StyleTag":
        receipt = self._mutate(self._rpc.copy, self.id, node_id(node), index=index)
        return _style(self.node.document.node(node_id(node)), receipt["created"][0])

    def move_to(self, node, index: int) -> "StyleTag":
        """Reorder on its owner or move to another node at slot ``index``."""
        self._mutate(self._rpc.move, self.id, node_id(node), index)
        return _style(self.node.document.node(node_id(node)), self.id)

    def make_unique(self) -> "StyleTag":
        self._mutate(self._rpc.make_unique, self.id)
        return _style(self.node, self.id)

    def set_enabled(self, enabled: bool) -> "StyleTag":
        self._mutate(self._rpc.set_enabled, self.id, enabled)
        return _style(self.node, self.id)

    def remove(self):
        self._mutate(self._rpc.remove, self.id)


def _style(node, tag_id: str) -> StyleTag:
    return next(tag for tag in node.styles if tag.id == tag_id)


class Appearance:
    """Base appearance of a node: fills and strokes, bottom to top."""

    def _appearance_target(self) -> dict:
        return self.session.call(self.session.rpc.document.appearance.describe, [self.id])["targets"][0]

    @property
    def appearance(self) -> list:
        return [AppearanceEntry(self, entry) for entry in self._appearance_target()["entries"]]

    @property
    def fills(self) -> list:
        return [entry for entry in self.appearance if entry.kind == "fill"]

    @property
    def strokes(self) -> list:
        return [entry for entry in self.appearance if entry.kind == "stroke"]

    @property
    def fill(self):
        """The topmost fill (``None`` without one)."""
        fills = self.fills
        return fills[-1] if fills else None

    @property
    def stroke(self):
        strokes = self.strokes
        return strokes[-1] if strokes else None

    def _add_entry(self, kind: str, index, part):
        receipt = self.session.mutate(self.session.rpc.document.appearance.add, self.id, kind, index=index, part=part)
        return next(e for e in self.appearance if e.id == receipt["created"][0])

    def add_fill(self, index: int | None = None, part: str | None = None) -> AppearanceEntry:
        """A new fill at ``index`` (default the top). ``part`` limits it to one part of a multi-part generator
        (Bezier Handles: ``anchors``, ``handles`` or ``lines``); the default ``all`` paints every part."""
        return self._add_entry("fill", index, part)

    def add_stroke(self, index: int | None = None, part: str | None = None) -> AppearanceEntry:
        """A new stroke at ``index`` (default the top); ``part`` as for :meth:`add_fill`."""
        return self._add_entry("stroke", index, part)


class Styles:
    """Style tags (left to right) and their FX stacks."""

    @property
    def styles(self) -> list:
        target = self.session.call(self.session.rpc.document.effects.describe, [self.id])["targets"][0]
        return [StyleTag(self, tag) for tag in target["style_tags"]]

    @property
    def effects(self) -> list:
        """Every FX of every Style tag, left to right and top to bottom."""
        return [effect for tag in self.styles for effect in tag.effects]

    def add_style(self, index: int | None = None) -> StyleTag:
        receipt = self.session.mutate(self.session.rpc.document.styles.add, self.id, index=index)
        return _style(self, receipt["created"][0])

    def add_effect(self, kind: str, index: int | None = None) -> Effect:
        """Add an FX of ``kind`` (``doc.effect_kinds()``); the node gets a new Style tag holding it."""
        receipt = self.session.mutate(self.session.rpc.document.effects.add, self.id, kind, index=index)
        return next(e for e in self.effects if e.id == receipt["created"][0])


class Styled(Appearance, Styles):
    """Fills/strokes, Style tags and FX."""


class Shape(Styled, FieldOwner, Node):
    family = "shape"

    def convert_to_path(self, *, glyphs: bool = False):
        """Convert to Curves (a primitive keeps its ID; Text collapses, or one Curve per glyph); returns the Curve
        (a list for several)."""
        result = self.document.nodes(self).convert_to_path(glyphs=glyphs)
        return result[0] if len(result) == 1 else result

    def convert_to_spline_3d(self):
        """Convert to 3D Spline (docs/features/splines-3d.md): a Curve or plain shape that has 3D on becomes a
        ``Spline3D`` with the same ID and transform, every point at local Z = 0; returns it. A plain shape becomes
        a Curve first. Refused when 3D is off for it."""
        return self.document.nodes(self).convert_to_spline_3d()[0]

    def apply_brush(self, preset: str, **options):
        """The Brushes panel's Apply on the topmost Stroke (``width``, ``settings``, ``keep_width``)."""
        self.document.nodes(self).apply_brush(preset, **options)
        return self

    def stroke_settings(self) -> list:
        """Each Stroke entry's brush settings (``entry``, ``enabled``, ``settings``) as authored."""
        target = self.session.call(self.session.rpc.document.strokes.describe, [self.id])["targets"][0]
        return [Record(self, entry) for entry in target["strokes"]]


class Primitive(Shape):
    family = "primitive"


__all__ = ["Appearance", "AppearanceEntry", "Effect", "FxBaker", "LensFlare", "LensFlareElement", "Paint", "Primitive", "Shape", "StyleTag", "Styled", "Styles",
           "entry_values", "plain"]
