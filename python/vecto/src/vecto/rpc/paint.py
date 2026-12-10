"""Paint Layers, the Fill tool, pixel selections, Live Fill and Masks through the desktop's own commands (API-021);
Rasterize Image and Content-Aware Fill (API-037)."""
import time


def _color(rgba):
    return {"encoding": "srgb", "rgba": list(rgba)}


class Paint:
    """Paint Layers, raster strokes, the Fill tool, pixel selections and Live Fill (API-021).

    Every edit names its layer or targets explicitly; brush, colour and fill options are explicit too (never
    the Brushes panel, the shared paint colour or the Fill tool's option bar). Stroke, fill and pixel
    selection edits make the layer the selection, as painting on the desktop does. Colours are sRGB
    ``(r, g, b, a)`` tuples in 0-1. Points are ``{"x", "y"}`` in ``world`` or ``artboard`` space. Each call
    records at most one undo step; refusals change nothing.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def describe(self, targets: list[str]):
        """Per target: a Paint Layer (format, density, resampling, indexed, fill_reference, seamless, tiles,
        pixel_bounds, drawing sublayers, pixel_selection), a Live Fill group (gap, expand, fills) or a Mask, plus
        the document's ``saved_selections`` (id, name)."""
        return self.connection.call("paint_describe", {"targets": list(targets)})

    def create(self, *, mode: str = "normal", references: list[str] | None = None, primary: str | None = None,
               animation: str = "preserve_current", expected: dict | None = None, **options):
        """Create an empty Paint Layer through the creation flow (API-006 insertion modes)."""
        params = {"mode": mode, "references": list(references or []), "primary": primary, "animation": animation,
                  "expected": self._state(expected)}
        return self.connection.mutate("paint_create", params, **options)

    def _edit(self, kind, params, expected, options):
        params.update(kind=kind, expected=self._state(expected))
        return self.connection.mutate("paint_edit", params, **options)

    def stroke(self, layer: str, samples: list[dict], *, color=(0, 0, 0, 1), radius: float = 8.0,
               hardness: float = 1.0, flow: float = 1.0, opacity: float = 1.0, aliased: bool = False,
               pressure_size: bool = False, pressure_strength: bool = False, preset: dict | None = None,
               mode: str = "paint", space: str = "world", clone_source: dict | None = None,
               sample_all_layers: bool = False, liquify_tool: str | None = None, liquify_reverse: bool = False,
               liquify_hold: int = 0, heal_type: str | None = None, heal_blend: str | None = None,
               heal_diffusion: int | None = None, heal_variation: int | None = None,
               expected: dict | None = None, **options):
        """Paint (or ``mode="erase"``, ``mode="clone"``, ``mode="liquify"``, ``mode="heal"``) one raster stroke on ``layer`` from 2-128 samples
        ``{"x", "y", "pressure"?, "tilt_x"?, "tilt_y"?, "roll"?, "time"?}``. ``radius`` is in document
        units; ``preset`` is an API-012 brush spec ``{"preset": name, ...}`` for tip, spacing and dynamics.
        The layer's pixel selection clips the stroke; Pattern layers wrap seamlessly. Clone Stamp copies from
        ``clone_source`` ``{"x", "y"}`` (required), the point the first sample copies, keeping that offset;
        ``sample_all_layers`` also reads what is drawn below the layer. Liquify warps the picture, GPU only:
        ``liquify_tool`` is ``forward_warp`` (default), ``reconstruct``, ``twirl``, ``pucker``, ``bloat`` or
        ``push_left``; ``opacity`` sets how far it moves paint; ``liquify_reverse`` runs Twirl and Push Left the
        other way; ``liquify_hold`` (0-600) adds dabs resting at the last sample, as holding the brush still.
        Spot Healing replaces the stroke with detail found around it, no ``preset``: ``heal_type`` is ``content_aware``
        (default), ``proximity_match`` or ``create_texture``; ``heal_blend`` is ``normal`` (default), ``replace``,
        ``multiply``, ``screen``, ``darken``, ``lighten``, ``color`` or ``luminosity``; ``heal_diffusion`` (1-7) sets how
        far surrounding tone reaches in; ``heal_variation`` above 0 gives a different result; ``sample_all_layers``
        heals from what is visible, so it can write to an empty layer.
        ``reconstruct`` returns to the layer's snapshot (``liquify_snapshot``) whatever happened since; without one
        it unwinds successive Liquify strokes, until the layer's pixels change some other way or any other stroke runs,
        and is refused once there is nothing to restore."""
        brush = {"radius": radius, "hardness": hardness, "flow": flow, "opacity": opacity, "color": _color(color),
                 "aliased": aliased, "pressure_size": pressure_size, "pressure_strength": pressure_strength}
        if preset is not None:
            brush["preset"] = preset
        params = {"layer": layer, "samples": list(samples), "brush": brush, "mode": mode, "space": space}
        if clone_source is not None:
            params["clone_source"] = clone_source
        if sample_all_layers:
            params["sample_all_layers"] = True
        if heal_type is not None:
            params["heal_type"] = heal_type
        if heal_blend is not None:
            params["heal_blend"] = heal_blend
        if heal_diffusion is not None:
            params["heal_diffusion"] = heal_diffusion
        if heal_variation is not None:
            params["heal_variation"] = heal_variation
        if liquify_tool is not None:
            params["liquify_tool"] = liquify_tool
        if liquify_reverse:
            params["liquify_reverse"] = True
        if liquify_hold:
            params["liquify_hold"] = liquify_hold
        return self._edit("stroke", params, expected, options)

    def fill(self, layer: str, point: dict, color=(0, 0, 0, 1), *, opacity: float = 1.0, tolerance: float = 0.12,
             contiguous: bool = True, gap: float = 0.0, expand: str = "line_center", expand_pixels: float = 2.0,
             target: str = "any", sample: str = "current", space: str = "world", expected: dict | None = None,
             **options):
        """The Fill tool at ``point``: ``gap`` (layer pixels, 0-256) closes line openings, ``expand``
        ``line_center``/``pixels``, ``target`` ``any``/``unpainted``/``painted``, ``sample``
        ``current``/``all``/``references``. A Fill Reference Lines layer fills the Color layer below."""
        params = {"layer": layer, "point": point, "color": _color(color), "opacity": opacity, "tolerance": tolerance,
                  "contiguous": contiguous, "gap": gap, "expand": expand, "expand_pixels": expand_pixels,
                  "target": target, "sample": sample, "space": space}
        return self._edit("fill", params, expected, options)

    def select(self, layer: str, op: str = "all", *, shape: str = "rectangle", points: list[dict] | None = None,
               combine: str = "replace", antialias: bool = True, source: str | None = None, invert: bool = False,
               exclude: list[dict] | None = None, box: list[dict] | None = None, diameter: float = 32,
               width: float = 10, sample: str = "current", space: str = "world", expected: dict | None = None,
               **options):
        """Pixel selection on ``layer``: ``op`` ``all``, ``none``, ``reselect``, ``invert``, ``shape``
        (``rectangle``/``ellipse`` by two corner ``points``, ``polygon`` by 3-128) combined by ``combine``, or
        ``load`` (``source`` Paint Layer's alpha, optionally inverted). Smart modes: ``object`` (include
        ``points``, ``exclude`` points and/or a two-corner ``box``), ``subject`` (the main subject), ``quick``
        (Quick Select along the stroke ``points`` with a ``diameter`` in layer pixels) and ``magnetic`` (3-128
        anchor ``points`` joined along edges found within ``width`` layer pixels). ``object``/``subject`` use the
        optional AI model when installed; the receipt ``message`` says which segmenter answered. ``sample``
        (``current``/``all``/``references``) is what the smart modes read, as on the Fill tool. See also
        ``select_color``, ``select_from_field`` and ``make_path``."""
        params = {"layer": layer, "op": op, "shape": shape, "points": list(points or []), "combine": combine,
                  "antialias": antialias, "invert": invert, "space": space}
        if sample != "current":
            params["sample"] = sample
        if source is not None:
            params["source"] = source
        if exclude:
            params["exclude"] = list(exclude)
        if box is not None:
            params["box"] = list(box)
        if op == "quick":
            params["diameter"] = diameter
        if op == "magnetic":
            params["width"] = width
        return self._edit("select", params, expected, options)

    def select_color(self, layer: str, points: list[dict] | None = None, *, tolerance: float = 0.12,
                     falloff: float = 0.0, contiguous: bool = True, range: str = "sampled", sample: str = "current",
                     combine: str = "replace", antialias: bool = True, space: str = "world",
                     expected: dict | None = None, **options):
        """Pixel Select's Color Select on ``layer``: pixels within ``tolerance`` (0-1, perceptual OKLab distance,
        black to white = 1) of any color under the sample ``points``, fading to unselected over ``falloff``
        (0-1); ``contiguous`` keeps only regions connected to a point. ``range`` ``highlights``/``midtones``/
        ``shadows``/``skin`` selects that range everywhere instead of sampled colors (no points needed).
        ``sample`` ``current``/``all``/``references`` reads the layer or the rendered layers, as on the Fill
        tool. Combined with the selection by ``combine``."""
        params = {"layer": layer, "op": "color", "points": list(points or []), "tolerance": tolerance,
                  "falloff": falloff, "contiguous": contiguous, "range": range, "sample": sample,
                  "combine": combine, "antialias": antialias, "space": space}
        return self._edit("select", params, expected, options)

    def select_from_field(self, layer: str, field: str, *, combine: str = "replace", invert: bool = False,
                          expected: dict | None = None, **options):
        """Selection › Selection from Field on ``layer``: the ``field``'s influence at each pixel (as its heat
        map shows it) becomes the coverage, optionally inverted, combined by ``combine``. Growth Fields solve
        only on the GPU and are refused."""
        params = {"layer": layer, "op": "field", "source": field, "combine": combine, "invert": invert}
        return self._edit("select", params, expected, options)

    def make_path(self, layer: str, tolerance: float = 2.0, *, expected: dict | None = None, **options):
        """Selection › Make Path: ``layer``'s active selection outline (coverage above half) fitted as closed
        curves within ``tolerance`` (0.5-10 layer pixels) becomes a new path above the layer; the receipt lists
        it and it becomes selected."""
        params = {"layer": layer, "op": "path", "path_tolerance": tolerance}
        return self._edit("select", params, expected, options)

    def save_selection(self, layer: str, name: str, *, expected: dict | None = None, **options):
        """Selection › Save Selection: the active pixel selection is kept in the document under ``name``
        (1-128 characters), replacing a saved selection of that name. ``layer`` is the selection context; the
        saved selection loads onto any Paint Layer. ``describe`` lists them under ``saved_selections``."""
        params = {"layer": layer, "op": "save", "name": name}
        return self._edit("select", params, expected, options)

    def load_saved_selection(self, layer: str, name: str, *, combine: str = "replace", invert: bool = False,
                             expected: dict | None = None, **options):
        """Selection › Load Selection: the saved selection ``name`` (its name or id) onto ``layer``, optionally
        inverted within the layer's domain, combined with the active selection by ``combine``."""
        params = {"layer": layer, "op": "load_saved", "name": name, "combine": combine, "invert": invert}
        return self._edit("select", params, expected, options)

    def delete_saved_selection(self, layer: str, name: str, *, expected: dict | None = None, **options):
        """Deletes the saved selection ``name`` (its name or id) from the document; one undo step."""
        params = {"layer": layer, "op": "delete_saved", "name": name}
        return self._edit("select", params, expected, options)

    def modify_selection(self, layer: str, op: str, radius: float, *, expected: dict | None = None, **options):
        """Selection > Grow, Shrink, Feather, Smooth or Border on ``layer``'s active pixel selection: ``op`` is
        ``grow``, ``shrink``, ``feather``, ``smooth`` or ``border`` and ``radius`` (Border: the band's width) is
        1-500 layer pixels. Grow, Shrink and Border are round; Smooth rounds corners by majority."""
        if op not in ("grow", "shrink", "feather", "smooth", "border"):
            raise ValueError("op must be grow, shrink, feather, smooth or border")
        return self._edit("select", {"layer": layer, "op": op, "radius": radius}, expected, options)

    def refine_edge(self, layer: str, *, edge_radius: float = 8, smart_radius: bool = False, smooth: float = 0,
                    feather: float = 0, contrast: float = 0, shift_edge: float = 0, decontaminate: float = 0,
                    output: str = "selection", brush: list[dict] | None = None, erase: list[dict] | None = None,
                    diameter: float = 32, space: str = "world", expected: dict | None = None, **options):
        """Pixel Select's Refine Edge on ``layer``'s active selection: the band ``edge_radius`` layer pixels
        around the outline (only its textured parts with ``smart_radius``) plus the Refine Edge ``brush`` stroke
        points (``diameter`` layer pixels) is solved against the layer's colors on the GPU; ``erase`` stroke
        points restore the selection. ``smooth``/``feather`` (layer pixels), ``contrast`` (0-1) and
        ``shift_edge`` (-1 to 1) finish the edge. ``output`` is ``selection``, ``paint_layer`` (a new Paint
        Layer, recolored by ``decontaminate`` 0-1), ``mask`` (a Paint Field masking the layer) or
        ``paint_field``; the receipt lists created objects."""
        params = {"layer": layer, "op": "refine_edge", "edge_radius": edge_radius, "smart_radius": smart_radius,
                  "smooth": smooth, "feather": feather, "contrast": contrast, "shift_edge": shift_edge,
                  "decontaminate": decontaminate, "output": output, "points": list(brush or []),
                  "exclude": list(erase or []), "diameter": diameter, "space": space}
        return self._edit("select", params, expected, options)

    def delete_selected(self, layer: str, *, expected: dict | None = None, **options):
        """Delete Selected Pixels on ``layer``."""
        return self._edit("delete_pixels", {"layer": layer}, expected, options)

    def copy_pixels(self, layer: str, *, expected: dict | None = None, **options):
        """Edit › Copy of ``layer``'s selected pixels (weighted by the selection's coverage): they become the
        copied pixels, with the layer's pixel grid and place, for ``paste_pixels`` in any open project. No undo
        step; a locked layer still copies."""
        return self._edit("copy_pixels", {"layer": layer}, expected, options)

    def cut_pixels(self, layer: str, *, expected: dict | None = None, **options):
        """Edit › Cut: ``copy_pixels``, then the selected pixels are erased from ``layer`` in one undo step."""
        return self._edit("cut_pixels", {"layer": layer}, expected, options)

    def paste_pixels(self, layer: str, *, expected: dict | None = None, **options):
        """Edit › Paste of copied pixels: a new Paint Layer of them directly above the object ``layer`` (any
        object), where they were on the canvas, selected; ``created`` names it. One undo step. Refuses
        ``not_applicable`` when nothing has been copied."""
        return self._edit("paste_pixels", {"layer": layer}, expected, options)

    def fill_reference(self, targets: list[str], value: bool = True, *, expected: dict | None = None, **options):
        """Mark (or clear) objects as Fill Reference line art (tool targeting state, not animated)."""
        return self._edit("fill_reference", {"targets": list(targets), "value": value}, expected, options)

    def clear(self, layers: list[str], *, expected: dict | None = None, **options):
        """Clear Paint Layers."""
        return self._edit("clear", {"targets": list(layers)}, expected, options)

    def liquify_snapshot(self, layers: list[str], *, expected: dict | None = None, **options):
        """Keep Paint Layers as they are now, for Liquify's ``reconstruct`` to return to. Replaces any earlier
        snapshot. No undo step; lasts until cleared or the document closes. ``describe`` reports ``liquify_snapshot``."""
        return self._edit("liquify_snapshot", {"targets": list(layers)}, expected, options)

    def clear_liquify_snapshot(self, layers: list[str], *, expected: dict | None = None, **options):
        """Forget Paint Layers' Liquify snapshots and end their Liquify sessions, so ``reconstruct`` has nothing
        to return to; the pixels do not change."""
        return self._edit("liquify_snapshot_clear", {"targets": list(layers)}, expected, options)

    def settings(self, layers: list[str], *, format: str | None = None, resampling: str | None = None,
                 density: float | None = None, expected: dict | None = None, **options):
        """Exactly one of ``format`` (rgba8, rgba16f), ``resampling`` (nearest, bilinear, bicubic, catmull-rom,
        lanczos) or ``density`` (0.25-8 pixels per unit; empty layers only)."""
        params = {"targets": list(layers)}
        for key, value in (("format", format), ("resampling", resampling), ("density", density)):
            if value is not None:
                params[key] = value
        return self._edit("layer_settings", params, expected, options)

    def live_fill(self, point: dict, color=(0, 0, 0, 1), *, group: str | None = None, gap: float = 8.0,
                  clear: bool = False, space: str = "world", expected: dict | None = None, **options):
        """Paint (or ``clear``) the Live Fill face at ``point``: in ``group``, or as the canvas's vector fill
        (the clicked group, or a new Live Fill group from the line art under the point with ``gap``)."""
        params = {"point": point, "color": _color(color), "gap": gap, "clear": clear, "space": space}
        if group is not None:
            params["group"] = group
        return self._edit("live_fill", params, expected, options)

    def fill_new_layer(self, point: dict, color=(0, 0, 0, 1), *, opacity: float = 1.0, space: str = "world",
                       expected: dict | None = None, **options):
        """The Fill tool with no Paint Layer selected: a click at ``point`` makes a Paint Layer filling the region
        a vector object's own lines enclose there, and on the background one filling the artboard. Inside a Live Fill group it fills that area."""
        params = {"point": point, "color": _color(color), "opacity": opacity, "space": space}
        return self._edit("fill_new_layer", params, expected, options)

    def expand_live_paint(self, groups: list[str], *, expected: dict | None = None, **options):
        """Expand Live Fill: bake the groups' fills into paths."""
        return self._edit("expand", {"targets": list(groups)}, expected, options)

    def rasterize_images(self, targets: list[str], *, expected: dict | None = None, **options):
        """Rasterize Image (API-037): each image or video (1-16) becomes a Paint Layer of its own pixels at the
        current frame under the same ID, in one undo step; children, Styles, transform and animation stay live.
        Other targets refuse ``not_applicable``. The targets become the selection, as on the desktop."""
        return self._edit("rasterize_images", {"targets": list(targets)}, expected, options)

    def trim(self, targets: list[str] | None = None, *, all: bool = False, to: str = "artboard",
             expected: dict | None = None, **options):
        """Edit › Trim: clear the pixels past each object's artboard edge (``to="artboard"``) or bleed edge
        (``to="bleed"``) at the current frame, in one undo step. Name 1-16 ``targets``, or pass ``all=True`` for
        every image and Paint Layer in the document, each against its own artboard. An image reaching past the edge
        becomes a Paint Layer under the same ID; one fully inside stays linked. One pixel past the edge is kept so
        everything inside looks exactly as before. Named video, image sequences and 3D references refuse
        ``not_applicable``. Objects that cannot be trimmed (locked, hidden, outside the edge, driven by a parent,
        needed as an image) are left unchanged and listed in ``skipped`` with a code; ``trimmed`` lists the rest."""
        params = {"all": bool(all), "to": to}
        if targets is not None:
            params["targets"] = list(targets)
        return self._edit("trim", params, expected, options)

    def apply_scale(self, targets: list[str], *, expected: dict | None = None, **options):
        """Edit › Apply Scale: each image or Paint Layer (1-16) bakes its current Transform scale into its pixels and
        returns to 100% scale under the same ID, in one undo step; an image becomes a Paint Layer at its own pixel
        density, a Paint Layer is resampled at its density; rotation, position and children stay in place. Video and
        3D models refuse ``not_applicable``. Scale keys are discarded without children and refuse with them. The
        targets become the selection, as on the desktop."""
        return self._edit("apply_scale", {"targets": list(targets)}, expected, options)

    def rasterize(self, targets: list[str], *, keep_source: bool = False, expected: dict | None = None, **options):
        """Edit › Rasterize (API-043): each target's branch (1-16) at the current frame, effects baked, becomes a new
        Paint Layer in its place (``created``), in one undo step; ``keep_source`` is Rasterize Copy (the layers go
        above the intact sources). The new layers become the selection, as on the desktop."""
        return self._edit("rasterize", {"targets": list(targets), "keep_source": keep_source}, expected, options)

    def merge_layers(self, targets: list[str], *, expected: dict | None = None, **options):
        """Convert › Merge Paint Layers: 2-16 Paint Layers under the same parent are composited as they look at the
        current frame (opacity, blend modes, Styles, FX and children baked; hidden layers dropped) into one new Paint
        Layer in the top layer's slot and name (``created``), in one undo step. Non-Paint Layers refuse
        ``not_applicable``, locked ones ``locked``; layers under different parents refuse. The new layer becomes the
        selection, as on the desktop."""
        return self._edit("merge_layers", {"targets": list(targets)}, expected, options)

    def content_fill(self, layer: str, *, output: str = "new_layer", sample_all_layers: bool = False,
                     patch_size: int = 7, structure: float = 0.5, color: str = "default", rotation: str = "none",
                     wait: bool = True, timeout: float = 600, expected: dict | None = None, **options):
        """Content-Aware Fill (API-037) of ``layer``'s active pixel selection (set it with ``select``) as a job.
        ``output`` ``new_layer`` (a Paint Layer above holding only the fill) or ``current_layer`` (blend in
        place); ``sample_all_layers`` copies from the visible artwork; ``patch_size`` odd 5-21 px; ``structure``
        0-1; ``color`` ``none``/``default``/``high``; ``rotation`` ``none``/``low``/``medium``/``high``/``full``.
        The fill commits as one undo step only if the layer pixels and selection are unchanged when it
        finishes; the caller's selection is kept. With ``wait`` returns the job's final record (``created``
        lists a new layer); otherwise the submission receipt with ``job_id``."""
        params = {"layer": layer, "output": output, "sample_all_layers": sample_all_layers,
                  "patch_size": patch_size, "structure": structure, "color": color, "rotation": rotation,
                  "expected": self._state(expected)}
        submitted = self.connection.mutate("paint_content_fill", params, **options)
        if not wait or "job_id" not in submitted:
            return submitted
        return self.wait(submitted["job_id"], timeout=timeout, raise_on_failure=True)

    def job(self, job_id: str):
        """A Content-Aware Fill job's record (``status`` running|completed|failed|cancelled)."""
        return self.connection.call("job", {"job_id": job_id})

    def cancel(self, job_id: str, **options):
        """Cancel a running Content-Aware Fill job; nothing changes."""
        return self.connection.mutate("job_cancel", {"job_id": job_id}, **options)

    def wait(self, job_id: str, *, timeout: float = 600, interval: float = 0.05, raise_on_failure: bool = False):
        """Poll a Content-Aware Fill job until it is completed, failed or cancelled; raises ``TimeoutError``."""
        deadline = time.monotonic() + timeout
        while True:
            result = self.job(job_id)
            if result["status"] in ("completed", "failed", "cancelled"):
                if raise_on_failure and result["status"] == "failed":
                    from .client import VectoError  # client imports this module first
                    raise VectoError(result.get("code", "operation_failed"), result.get("message", ""), result)
                return result
            if time.monotonic() >= deadline:
                raise TimeoutError(f"Content-Aware Fill job {job_id} is still {result['status']}; query the same job ID")
            time.sleep(interval)


class Masks:
    """Mask objects through the desktop's Mask commands (API-021). Mask settings (``mask.invert``, ...)
    are properties (``document.properties``) and ``mask.source`` a reference (``document.references``)."""

    def __init__(self, connection):
        self.connection = connection

    def describe(self, targets: list[str]):
        """Per Mask: parent, source, component, link, follow, source_visible, settings, mattes and, for a
        Cryptomatte Mask whose layer has decoded, cryptomatte (layer, objects, object_count)."""
        return self.connection.call("mask_describe", {"targets": list(targets)})

    def _edit(self, kind, params, expected, options):
        params.update(kind=kind, expected=expected if expected is not None else
                      self.connection.call("document")["state"])
        return self.connection.mutate("mask_edit", params, **options)

    def create(self, sources: list[str], *, expected: dict | None = None, **options):
        """Create Mask: one Alpha Mask per source, the sibling below it; sources are hidden."""
        return self._edit("create", {"targets": list(sources)}, expected, options)

    def add(self, owners: list[str], *, component: str | None = None, expected: dict | None = None, **options):
        """Add an unassigned Mask to each owner (or to one FX/Fill/Stroke ``component`` of its Styles)."""
        params = {"targets": list(owners)}
        if component is not None:
            params["component"] = component
        return self._edit("add", params, expected, options)

    def show_source(self, masks: list[str], visible: bool = True, *, expected: dict | None = None, **options):
        """Show or hide the Masks' sources."""
        return self._edit("source_visible", {"targets": list(masks), "visible": visible}, expected, options)

    def place(self, masks: list[str], parent: str, *, index: int | None = None, component: str | None = None,
              mode: str = "move", expected: dict | None = None, **options):
        """Move, copy or link (``mode``) Masks onto ``parent`` at ``index`` (default last)."""
        params = {"targets": list(masks), "parent": parent, "mode": mode}
        if index is not None:
            params["index"] = index
        if component is not None:
            params["component"] = component
        return self._edit("place", params, expected, options)

    def make_unique(self, masks: list[str], *, expected: dict | None = None, **options):
        """Make linked Masks unique."""
        return self._edit("make_unique", {"targets": list(masks)}, expected, options)

    def pick_matte(self, masks: list[str], matte: str | None = None, *, point: dict | None = None,
                   pick: str = "replace", expected: dict | None = None, **options):
        """Cryptomatte picker on Cryptomatte Masks: ``matte`` names an object (or ``<hex>`` id), else
        ``point`` ({x, y} canvas world) picks the object there. ``pick`` replace|add|remove edits
        ``mask.mattes`` in one undo step (the list itself is the ``mask.mattes`` property)."""
        params = {"targets": list(masks), "pick": pick}
        if matte is not None:
            params["matte"] = matte
        if point is not None:
            params["point"] = point
        return self._edit("pick_matte", params, expected, options)
