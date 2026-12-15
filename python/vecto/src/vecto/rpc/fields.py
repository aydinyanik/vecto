"""Fields and Effectors over explicit IDs through the desktop's own commands (API-010)."""
import time


class Fields:
    """Fields and Effectors over explicit IDs through the desktop's own commands (API-010).

    ``catalog()`` lists the desktop's Field and Effector menus (``field.<name>``,
    ``effector.<name>``); ``create`` runs them with API-006's modes (``child`` also assigns the new
    object to each reference's Field layers or Effector list). ``describe`` reports a target's role
    and kind, its remap ``profiles``, the owners that use it (``used_by``), its ordered Field
    ``layers`` and, for generators, its ordered ``effectors`` and latest published ``output``.
    Field/Effector parameters are ``document.properties``; single-object references are
    ``document.references``. Each edit records at most one undo step, a no-op commits with
    ``history.recorded`` false and refusals change nothing. Every FX and audio effect ID is accepted
    by ``describe``, ``assign`` and ``set_layers`` as a Field owner (its Fields tab); ``attributes``
    are then that FX's Field targets (``blur_radius``, …; a Lens Flare's only target is ``lens_flare.occlusion``).
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def catalog(self):
        return self.connection.call("field_catalog")

    # Data Source Fields: create with ``field.data_source``; set ``field.data_source.source`` (a source id),
    # ``field.data_source.column`` (a column title) and the row settings ``field.data_source.*`` as properties.
    # Output ``text`` drives a Text object's Text Content per clone: a Text owns a Fields list (``text.content``,
    # ``text.size``, ``text.tracking``, ``text.fill_color``, ``text.stroke_color``) where a ``value_type="text"``
    # layer with ``clone_space="nearest_clone"`` reads each clone's row; ``text.field_decimals`` and
    # ``text.field_decimal_sign`` print numeric results.
    # The same ``text`` layer on an image's Fields list with target ``image.source`` (DATA-003) shows the file each
    # clone's cell names; the property ``image.fit`` (fit, fill, stretch) places it in the image's frame.
    # Depth (AI) Fields: create with ``field.depth_ai``, the model is the property ``field.depth_ai.model``.
    def depth_models(self):
        """The listed Depth (AI) models (``id``, ``name``, ``license``, ``download_bytes``, ``installed``), whether
        the AI runtime is installed, and any ``problem`` with the user's model list."""
        return self.connection.call("depth_model_list")

    def depth_status(self, targets: list[str]):
        """Each Depth (AI) Field's analysis: ``state`` (no_source, model_not_installed, waiting_for_source, analyzing,
        complete, failed), ``analyzed``, ``total``, ``device``, ``stored_bytes``. Reading it starts the analysis."""
        return self.connection.call("depth_status", {"targets": list(targets)})

    def install_depth_model(self, model: str, *, wait: bool = True, timeout: float = 1800, **options):
        """Download a listed model and the AI runtime if needed, as a job. Files come from their publishers and
        are verified by SHA-256. The document is unchanged. With ``wait`` returns the job's final record."""
        submitted = self.connection.mutate("depth_model_install", {"model": model}, **options)
        if not wait or "job_id" not in submitted:
            return submitted
        deadline = time.monotonic() + timeout
        while True:
            result = self.connection.call("job", {"job_id": submitted["job_id"]})
            if result["status"] in ("completed", "failed", "cancelled"):
                return result
            if time.monotonic() >= deadline:
                raise TimeoutError(f"Depth model install {submitted['job_id']} is still {result['status']}")
            time.sleep(0.25)

    def remove_depth_model(self, model: str, **options):
        """Delete a model's downloaded files. Not undoable; the document is unchanged."""
        return self.connection.mutate("depth_model_remove", {"model": model}, **options)

    def describe(self, targets: list[str]):
        return self.connection.call("field_describe", {"targets": list(targets)})

    def create(self, kind: str, *, references: list[str] | None = None, mode: str = "selection_aware",
               primary: str | None = None, attributes: list[str] | None = None, values: list[dict] | None = None,
               expected: dict | None = None, **options):
        """Create one ``field.<name>``/``effector.<name>``; ``attributes`` (Fields only) are the
        new layer's targets in ``child`` mode (default all). Returns ``created`` and ``placements``."""
        params = {"kind": kind, "mode": mode, "references": list(references or []), "primary": primary,
                  "expected": self._state(expected)}
        if attributes is not None:
            params["attributes"] = list(attributes)
        if values:
            params["values"] = list(values)  # edit objects set on the created nodes in the same undo step
        return self.connection.mutate("field_create", params, **options)

    def _edit(self, kind, params, expected, options):
        params.update(kind=kind, expected=self._state(expected))
        return self.connection.mutate("field_edit", params, **options)

    def set_layers(self, lists: list[dict], *, expected: dict | None = None, **options):
        """Replace owners' Field layer lists: ``[{"owner", "layers": [layer, ...]}]``. A layer with
        ``id`` keeps unspecified settings; one without is new (``kind`` default ``source`` with
        ``field``; ``key`` lets later layers use it as ``parent``). Omitted layers are removed.
        Settings: enabled, name, mode, blend, strength, attributes, low, high, input_low,
        input_high, clone_space, point_sampling, point_detail, growth_output, echo_response,
        echo_frames, echo_fade, echo_spring, echo_damping and an F-Curve Remap layer's ``remap``."""
        return self._edit("layers", {"lists": list(lists)}, expected, options)

    def set_layer_list(self, owner: str, layers: list[dict], **options):
        """``set_layers`` for one owner."""
        return self.set_layers([{"owner": owner, "layers": list(layers)}], **options)

    def assign(self, source: str, destinations: list[dict | str], *, attributes: list[str] | None = None,
               expected: dict | None = None, **options):
        """Add an existing Field (or a path/primitive/image, which becomes a Path/Image Field with
        it as the live input) to owners' lists: destinations are owner IDs or ``{"owner",
        "parent"?, "index"?}`` (group layer and sibling gap, default the end). Selects the owners."""
        params = {"source": source,
                  "destinations": [{"owner": d} if isinstance(d, str) else dict(d) for d in destinations]}
        if attributes is not None:
            params["attributes"] = list(attributes)
        return self._edit("assign", params, expected, options)

    def set_effectors(self, owner: str, effectors: list[dict | str], *, expected: dict | None = None, **options):
        """Replace a generator's ordered Effector list: Effector IDs or ``{"effector", "strength"?,
        "member_anchor"?, "text_grouping"?}``; listed Effectors keep unspecified fields."""
        entries = [{"effector": e} if isinstance(e, str) else dict(e) for e in effectors]
        return self._edit("effectors", {"owner": owner, "effectors": entries}, expected, options)

    def set_objects(self, field: str, list_name: str, objects: list[str], *, expected: dict | None = None, **options):
        """Replace one of a Field's object lists in one undo step: Growth ``sources``, ``seeds`` or
        ``bridges``; Curvature ``sources`` or ``occluders``; Object ``objects``."""
        return self._edit("objects", {"field": field, "list": list_name, "objects": list(objects)}, expected, options)

    def set_profile(self, targets: list[str], profile: str, points: list[dict], *, replace_values: bool = False,
                    expected: dict | None = None, **options):
        """Edit a Field/Effector remap curve (``remap``, ``along-remap``, ``noise-remap``,
        ``step-remap``, ``shader-remap``, ``sampler-remap``) of the targets; the first is primary.
        Points are ``{"id"?, "position"?, "value"?, "in_handle"?, "out_handle"?, "linked"?}``."""
        params = {"targets": list(targets), "profile": profile, "points": list(points),
                  "replace_values": replace_values}
        return self._edit("profile", params, expected, options)
