"""Document swatches and the user asset library through the desktop's own commands (API-019)."""
import os
import time

from .appearance import _entries


class Swatches:
    """Named colours and gradients kept in the document (the Swatches panel), over explicit swatch IDs.

    Colours are API-014 colour objects (``vecto.appearance.color``). Global and Spot swatches link where they are
    applied and every linked use follows a swatch edit; Plain swatches copy their value. Each edit records one
    undo step (``Rename Swatch``, ``Link Swatch``, ``Edit Swatch``, ``Import ASE`` ...); refusals change nothing.
    A colour ``edit`` takes the shared colour path, so it keys under Auto Key or on an existing track exactly as
    the Swatches picker does; explicit-frame keys use ``timeline.set_keys`` on ``swatch.color``.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def _edit(self, kind, params, expected, options):
        params = {key: value for key, value in params.items() if value is not None}
        params.update(kind=kind, expected=self._state(expected))
        return self.connection.mutate("swatch_edit", params, **options)

    def describe(self, swatches: list[str] | None = None):
        """``groups``, ``swatches`` (id, name, type global|plain|spot, kind color|gradient, group, index, color,
        stops, uses, used_by, animated, library) in stored order, ``recent`` and derived ``document_colors``.
        Side-effect free."""
        return self.connection.call("swatch_describe", {"swatches": list(swatches)} if swatches else {})

    def create(self, name: str, *, color: dict | None = None, stops: list[dict] | None = None, type: str = "global",
               group: str | None = None, expected: dict | None = None, **options):
        """A colour swatch (``color``) or a gradient swatch (2-256 ``stops`` of ``{offset, color}``)."""
        return self._edit("create", {"name": name, "color": color, "stops": stops, "type": type, "group": group},
                          expected, options)

    def create_group(self, name: str, *, expected: dict | None = None, **options):
        return self._edit("create_group", {"name": name}, expected, options)

    def rename(self, swatch: str, name: str, *, expected: dict | None = None, **options):
        return self._edit("rename", {"swatches": [swatch], "name": name}, expected, options)

    def rename_group(self, group: str, name: str, *, expected: dict | None = None, **options):
        return self._edit("rename_group", {"group": group, "name": name}, expected, options)

    def collapse_group(self, group: str, collapsed: bool = True, *, expected: dict | None = None, **options):
        return self._edit("collapse_group", {"group": group, "collapsed": collapsed}, expected, options)

    def duplicate(self, swatch: str, *, expected: dict | None = None, **options):
        return self._edit("duplicate", {"swatches": [swatch]}, expected, options)

    def move(self, swatch: str, index: int, *, group: str = "", expected: dict | None = None, **options):
        """Move into ``group`` (``""`` ungrouped) at ``index``."""
        return self._edit("move", {"swatches": [swatch], "group": group, "index": index}, expected, options)

    def delete(self, swatches: list[str], *, expected: dict | None = None, **options):
        """Delete 1-64 swatches; their linked uses become local with their current value."""
        return self._edit("remove", {"swatches": list(swatches)}, expected, options)

    def delete_group(self, group: str, *, delete_members: bool = False, expected: dict | None = None, **options):
        return self._edit("remove_group", {"group": group, "delete_members": delete_members}, expected, options)

    def set_type(self, swatch: str, type: str, *, expected: dict | None = None, **options):
        """``global``, ``plain`` or ``spot``; leaving Global/Spot converts uses as the desktop does."""
        return self._edit("set_type", {"swatches": [swatch], "type": type}, expected, options)

    def edit(self, swatches, *, color: dict | None = None, stops: list[dict] | None = None,
             expected: dict | None = None, **options):
        """Set one ``color`` on 1-64 colour swatches, or the ``stops`` of one gradient swatch."""
        swatches = [swatches] if isinstance(swatches, str) else list(swatches)
        return self._edit("edit", {"swatches": swatches, "color": color, "stops": stops}, expected, options)

    def apply(self, swatch: str, entries, *, mode: str = "automatic", expected: dict | None = None, **options):
        """Apply onto ``{target, entry}`` fill/stroke colours or ``{target, entry, stop}`` gradient stop colours (a
        gradient swatch onto gradient fills). ``mode`` automatic (Global/Spot link, Plain copies), copy or link."""
        return self._edit("apply", {"swatches": [swatch], "entries": _entries(entries), "mode": mode}, expected, options)

    def make_unique(self, entries, *, expected: dict | None = None, **options):
        """Unlink linked entry/stop colours, keeping their current value."""
        return self._edit("make_unique", {"entries": _entries(entries)}, expected, options)

    def link_colors(self, source, entries, *, expected: dict | None = None, **options):
        """Ctrl+Alt sampling: link the solid ``{target, entry}`` colours in ``entries`` with the ``source`` entry's
        colour. A source linked to a Global/Spot swatch shares it; otherwise a new Global swatch is made from the
        source's value and the source links to it too; a keyed source's tracks move onto that swatch. One undo step."""
        return self._edit("link_colors", {"entries": _entries([source, *entries])}, expected, options)

    def replace(self, swatch: str, to: str, *, expected: dict | None = None, **options):
        """Relink every use of ``swatch`` to the Global/Spot swatch ``to``."""
        return self._edit("replace", {"swatches": [swatch], "to": to}, expected, options)

    def convert(self, color: dict, name: str, *, expected: dict | None = None, **options):
        """Convert to Global: a new Global swatch linked to every unlinked use of exactly ``color``."""
        return self._edit("convert", {"color": color, "name": name}, expected, options)

    def sort(self, order: str = "hue_then_luma", *, expected: dict | None = None, **options):
        """Apply Sort Order: ``hue``, ``luma`` or ``hue_then_luma`` becomes the stored order."""
        return self._edit("sort", {"order": order}, expected, options)

    def import_ase(self, path, *, expected: dict | None = None, **options):
        """Import an absolute ``.ase`` file (Import ASE: groups, collision naming)."""
        return self._edit("import_ase", {"path": os.fspath(path)}, expected, options)

    def export_ase(self, path, *, overwrite: bool = False, expected: dict | None = None, **options):
        """Write the colour swatches to an absolute ``.ase`` path (no undo step); ``file`` reports the counts."""
        return self._edit("export_ase", {"path": os.fspath(path), "overwrite": overwrite}, expected, options)


class Libraries:
    """The user asset library of the Assets panel (``$VECTO_ASSET_LIBRARY_PATH``, else the app data folder).

    ``query``, ``save`` and ``place`` run as desktop jobs and wait by default (``VectoError`` on failure). ``save``
    records ``Save Selection to Library`` (undo removes the asset again); ``place`` records ``Insert Native Asset``
    with API-006 insertion modes. ``tag`` rewrites one asset's tags (library metadata, no undo step).
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def describe_inputs(self, target: str):
        """Placed preset IDs, input schemas and current ordered bindings on an explicit object."""
        return self.connection.call("preset_inputs_describe", {"target": target})

    def unpack(self, target: str, placement: str, *, expected: dict | None = None, **options):
        """Unpack to ordinary hierarchy/controllers in one undo step, preserving all animation and links."""
        return self.connection.mutate("preset_unpack", {"target": target, "placement": placement,
                                                       "expected": self._state(expected)}, **options)

    def _job(self, method, params, wait, timeout, options):
        submitted = self.connection.mutate(method, params, **options)
        if not wait or "job_id" not in submitted:
            return submitted
        return self.wait(submitted["job_id"], timeout=timeout, raise_on_failure=True)

    def query(self, text: str | None = None, *, tags: list[str] | None = None, categories: list[str] | None = None,
              kinds: list[str] | None = None, favorites: bool = False, offset: int = 0, limit: int = 50,
              wait: bool = True, timeout: float = 120, **options):
        """One relevance-ranked page (``limit`` <= 200) of assets: id, name, kind native|template|vector|image, file,
        tags, accepted_tags, categories, collection, favorite, placeable; ``total`` and ``library``."""
        params = {"text": text, "tags": tags, "categories": categories, "kinds": kinds, "favorites": favorites,
                  "offset": offset, "limit": limit}
        return self._job("library_query", {k: v for k, v in params.items() if v is not None}, wait, timeout, options)

    def save(self, targets: list[str], name: str, *, tags: list[str] | None = None, categories: list[str] | None = None,
             collection: str | None = None, inputs: list[dict] | None = None, replace: str | None = None,
             exposed: list[dict] | None = None, interface: dict | None = None, wait: bool = True, timeout: float = 120, expected: dict | None = None, **options):
        """Save explicit hierarchy roots (one artboard) as an editable native asset; the result names ``asset``.

        ``inputs`` makes it a setup preset: each ``{"name", "defaults": [ids inside the targets], "binding":
        "owned"|"referenced", "required": bool, "collection": bool}``. Owned inputs replace nested default children
        in place; referenced inputs retarget explicit references to their one default. ``replace`` names an existing
        native asset of the main library to update in place (same id; not undoable, like saving a file). ``exposed``
        adds Interface widgets: each ``{"object", "property", "label"?, "group"?}`` drives that parameter; placed, the
        widgets are custom properties of the preset group (query lists them under ``interface``).
        ``interface`` adds manual controls/groups in the same schema as ``document.interfaces.replace``;
        exposed entries may share a ``row`` UUID to pair adjacent controls."""
        params = {"targets": list(targets), "name": name, "tags": list(tags or []), "categories": list(categories or []),
                  "expected": self._state(expected)}
        if collection is not None:
            params["collection"] = collection
        if inputs:
            params["inputs"] = [dict(entry) for entry in inputs]
        if replace is not None:
            params["replace"] = replace
        if exposed:
            params["exposed"] = [dict(entry) for entry in exposed]
        if interface is not None:
            params["interface"] = dict(interface)
        return self._job("library_save", params, wait, timeout, options)

    def place(self, asset: str, *, mode: str = "normal", references: list[str] | None = None, primary: str | None = None,
              animation: str = "preserve_current", name: str | None = None, inputs: dict | None = None,
              wait: bool = True, timeout: float = 120, expected: dict | None = None, **options):
        """Insert a native asset (``kind == "native"``) as an editable hierarchy (Insert Native Asset).

        A setup preset (query lists its ``inputs``) applies instead: ``inputs`` maps input ids to object ids; empty
        optional inputs keep their defaults, required ones must be named. One undo step (Apply Setup Preset)."""
        params = {"asset": asset, "mode": mode, "references": list(references or []), "primary": primary,
                  "animation": animation, "expected": self._state(expected)}
        if name is not None:
            params["name"] = name
        if inputs:
            params["inputs"] = [{"input": key, "objects": list(value)} for key, value in inputs.items()]
        return self._job("library_place", params, wait, timeout, options)

    def save_pose(self, tag: str, pose: str, name: str, *, tags: list[str] | None = None,
                  categories: list[str] | None = None, collection: str | None = None, wait: bool = True,
                  timeout: float = 120, expected: dict | None = None, **options):
        """Save Pose to Library (API-042): one pose of a Poses tag as a pose asset (tagged ``Pose``, category
        ``Poses`` unless ``categories`` are named); the result names ``asset``. Query shows it with ``pose: true``."""
        params = {"pose": {"tag": tag, "pose": pose}, "name": name, "tags": list(tags or []),
                  "categories": list(categories or []), "expected": self._state(expected)}
        if collection is not None:
            params["collection"] = collection
        return self._job("library_save", params, wait, timeout, options)

    def apply_pose(self, asset: str, targets: list[str], *, mirrored: bool = False, amount: float = 1.0,
                   setup: bool = False, mirror_bones: bool = False, mirror_posing: bool = False, wait: bool = True,
                   timeout: float = 120, expected: dict | None = None, **options):
        """The Assets panel's Apply Pose (``mirrored``: Apply Pose Mirrored) on explicit rig objects and their
        descendants, matched by name (L/R swapped when mirrored), as changes on their current values (keys where tracks
        or Auto Key are on); one undo step. ``setup``/``mirror_bones``/``mirror_posing`` are the desktop's rig session
        state for the edit (API-042)."""
        params = {"asset": asset, "targets": list(targets), "mirrored": mirrored, "amount": amount, "setup": setup,
                  "mirror_bones": mirror_bones, "mirror_posing": mirror_posing, "expected": self._state(expected)}
        return self._job("library_apply_pose", params, wait, timeout, options)

    def tag(self, asset: str, *, add: list[str] | None = None, remove: list[str] | None = None,
            expected: dict | None = None, **options):
        """Add/remove tags on one asset (case-insensitive), keeping its collection and favourite."""
        return self.connection.mutate("library_tag", {"asset": asset, "add": list(add or []), "remove": list(remove or []),
                                                      "expected": self._state(expected)}, **options)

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
                raise TimeoutError(f"Library job {job_id} is still {result['status']}; query the same job ID")
            time.sleep(interval)
