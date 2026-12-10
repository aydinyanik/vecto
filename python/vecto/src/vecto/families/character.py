"""Character Definitions and Retarget Maps on character roots (retargeting slices R1 and R2), and the Game
Character export (GAME-004): Groups and Bones."""
from ..delivery import export_game_character
from ..node import node_id


class CharacterRoot:
    """A Group or Bone that can be a character root: Define Character, Suggest Chains and the definition in
    Attributes › Character › Character. Definitions are rig setup, never animated."""

    @property
    def _characters(self):
        return self.session.rpc.document.characters

    @property
    def character(self) -> dict | None:
        """This root's definition (``root_part``, ``size``, ``chains`` with rest ``length``,
        ``problem``), or ``None``. A snapshot: edit it and pass it to ``set_character``."""
        described = self.session.call(self._characters.describe, [self.id])["characters"]
        return described[0] if described else None

    def suggest_chains(self, template: str | None = None) -> dict:
        """Suggest Chains with the installed synonym list: a whole definition whose chains carry their ``source``.
        With ``template`` (an ID from ``Document.character_templates``) the chains take the template's names, order
        and Contact. Nothing is stored."""
        return self.session.call(self._characters.suggest, self.id, template)["suggestion"]

    def define_character(self, definition: dict | None = None, *, suggest: bool = False):
        """Define Character: an empty definition, ``definition``, or with ``suggest`` the Suggest Chains result.
        One undo step."""
        if suggest:
            definition = self.suggest_chains()
        self.session.mutate(self._characters.define, self.id, definition)
        return self

    def set_character(self, definition: dict):
        """Replaces the whole definition (as ``character`` or ``suggest_chains`` return it). One undo step."""
        self.session.mutate(self._characters.set, self.id, dict(definition))
        return self

    def remove_character(self):
        """Deletes the definition; the rig and its animation are unchanged. One undo step."""
        self.session.mutate(self._characters.remove, self.id)
        return self

    def set_retarget_pose_from_current(self):
        """Set from Current Pose: the pose shown at the current frame (IK included), where it differs from rest,
        becomes the retarget pose (``character["retarget_pose"]``). One undo step."""
        self.session.mutate(self._characters.capture_pose, self.id)
        return self

    def reset_rig_to_retarget_pose(self):
        """Puts the rig in the stored retarget pose like Attributes edits (keys where tracks are active or Auto Key
        is on). One undo step."""
        self.session.mutate(self._characters.apply_pose, self.id)
        return self

    def use_rest_pose_for_retargeting(self):
        """Use Rest Pose: the rest pose becomes the retarget pose again; the rig does not move. One undo step."""
        self.session.mutate(self._characters.clear_pose, self.id)
        return self

    def save_character_template(self, name: str) -> str:
        """Save as Template: this character's chain names, order, Contact, size measure and part hints become a
        template in the document. Returns the template's ID. One undo step."""
        return self.session.mutate(self._characters.save_template, self.id, name)["template"]

    # Retarget Maps (R2): how this character's motion plays on another, one map per direction.
    @property
    def _retarget_maps(self):
        return self.session.rpc.document.retarget_maps

    def retarget_maps(self, *, suggest: bool = False) -> list:
        """The Retarget Maps from and to this character, each with its ``report`` (and Suggest Pairs
        ``suggestions`` with ``suggest``). Snapshots: edit one and pass it to ``Document.set_retarget_map``."""
        api = self._retarget_maps
        maps = self.session.call(api.describe, source=self.id, suggest=suggest)["maps"]
        incoming = self.session.call(api.describe, target=self.id, suggest=suggest)["maps"]
        return maps + [m for m in incoming if m["id"] not in {own["id"] for own in maps}]

    def retarget_map_to(self, target, *, clip_source: str | None = None, suggest: bool = False) -> dict | None:
        """The map from this character to ``target`` (a character root or its ID), or ``None``. With
        ``clip_source`` the report adds what that animation source moves outside the paired chains."""
        described = self.session.call(self._retarget_maps.describe, source=self.id, target=node_id(target),
                                      clip_source=clip_source, suggest=suggest)["maps"]
        return described[0] if described else None

    def new_retarget_map(self, target) -> str:
        """New Retarget Map from this character to ``target`` (both defined), without pairs; returns its ID.
        One undo step."""
        return self.session.mutate(self._retarget_maps.create, self.id, node_id(target))["map"]

    # Actions (GAME-003): the clip sources assigned to this character (idle, walk, attack). Assignment and Loop
    # are Action metadata, never animated.
    @property
    def _timeline(self):
        return self.session.rpc.document.timeline

    def actions(self) -> list:
        """This character's Actions: ``source``, ``name``, ``loop``, ``fps``, ``range_start``, ``range_end`` and
        ``clips`` (how many clips place it)."""
        described = self.session.call(self._timeline.actions, [self.id])
        return described[0]["actions"] if described else []

    def new_action_from_range(self, start: float, end: float, name: str | None = None, *,
                              loop: bool | None = None) -> str:
        """New Action from Range: the keys between ``start`` and ``end`` become an Action of this character, placed
        over that range, without changing the motion. ``loop`` sets its Loop in the same step. Returns the Action's
        source ID. One undo step. Refused (``invalid_target``) until the character is defined (Define Character)."""
        return self.session.mutate(self._timeline.new_action_from_range, self.id, start, end, name=name,
                                   loop=loop)["sources"][0]

    def new_action_from_keys(self, name: str | None = None, *, loop: bool | None = None) -> str:
        """New Action from Keys: this character's keyed frames, first to last key outside its Actions, become an
        Action. With ``loop`` the last key frame repeats the first, so the cycle ends just before it; without, the
        Action includes it. ``loop`` defaults to whether every keyed channel ends where it starts. Returns the
        Action's source ID. One undo step. Refused (``invalid_target``) until the character is defined."""
        return self.session.mutate(self._timeline.new_action_from_keys, self.id, name=name, loop=loop)["sources"][0]

    def assign_action(self, source):
        """Make a clip source, or each listed source, an Action of this character. One undo step. Refused
        (``invalid_target``) until the character is defined (Define Character)."""
        self.session.mutate(self._timeline.assign_action, source, self.id)
        return self

    def unassign_action(self, source):
        """Make a clip source, or each listed source, an Action of no character. One undo step."""
        self.session.mutate(self._timeline.assign_action, source, None)
        return self

    def set_action_loop(self, source, loop: bool = True):
        """Loop of an Action, or each listed Action. One undo step."""
        self.session.mutate(self._timeline.set_action_loop, source, loop)
        return self

    def rename_action(self, source: str, name: str):
        """Rename an Action. One undo step."""
        self.session.mutate(self._timeline.rename_action, source, name)
        return self

    # Events of an Action (GAME-031): named moments in source frames (footstep, hit) with an integer, a number and a
    # text; a game receives them when playback passes them. Time-located records like keys, never keyed themselves.
    def action_events(self, source: str) -> list:
        """The events of one of this character's Actions, ordered by frame: ``id``, ``name``, ``frame`` (source
        frames), ``integer``, ``number`` and ``text``."""
        return self.session.call(self._timeline.events, source, self.id)

    def add_action_event(self, source: str, name: str, frame: float, *, integer: int | None = None,
                         number: float | None = None, text: str | None = None) -> str:
        """Add an event to an Action at ``frame`` (source frames, clamped into its range). Returns the event's ID.
        One undo step."""
        return self.session.mutate(self._timeline.add_event, source, name, frame, integer=integer, number=number,
                                   text=text)["events"][0]

    def edit_action_events(self, source: str, event, *, name: str | None = None, frame: float | None = None,
                           integer: int | None = None, number: float | None = None, text: str | None = None):
        """Set the given fields on an event, or on each listed event, of an Action. One undo step."""
        self.session.mutate(self._timeline.edit_events, source, event, name=name, frame=frame, integer=integer,
                            number=number, text=text)
        return self

    def delete_action_events(self, source: str, event):
        """Delete an event, or each listed event, of an Action. One undo step."""
        self.session.mutate(self._timeline.delete_events, source, event)
        return self

    def action_events_from_markers(self, clip: str) -> list:
        """Events from Markers: the ruler markers inside ``clip`` become events of its Action, named after the
        markers; the markers stay. Returns the new events' IDs (at most 64 listed). One undo step."""
        return self.session.mutate(self._timeline.events_from_markers, clip).get("events", [])

    # Game Character (GAME-004, GAME-045 decision D10): a defined character is the export unit for game engines;
    # there is no separate mark. Its Game Export settings are delivery configuration (owner decision D5): saved
    # and undoable, never keyed. Removing the definition removes them with it.
    def _game_settings(self, output_name, atlas_scale, padding, deformation=None, tolerance=None,
                       sizes=None, page_size=None, alpha=None, shared_atlas=None) -> dict:
        fields = {"output_name": output_name, "atlas_scale": atlas_scale, "padding": padding,
                  "deformation": deformation, "tolerance": tolerance,  # GAME-013: deformation, tolerance
                  "sizes": list(sizes) if sizes is not None else None,  # GAME-044: the atlas options
                  "page_size": page_size, "alpha": alpha, "shared_atlas": shared_atlas}
        return {name: value for name, value in fields.items() if value is not None}

    @property
    def game_character(self) -> dict | None:
        """The Game Export settings of this defined character (``output_name``, ``atlas_scale``, ``padding``,
        ``deformation``, ``tolerance``, ``sizes``, ``page_size``, ``alpha``, ``shared_atlas``), or ``None`` when
        this object is not a defined character."""
        described = self.character
        return described["game_export"] if described else None

    def set_game_character(self, *, output_name: str | None = None, atlas_scale: float | None = None,
                           padding: int | None = None, deformation: str | None = None,
                           tolerance: float | None = None, sizes: list[float] | None = None,
                           page_size: int | None = None, alpha: str | None = None,
                           shared_atlas: str | None = None):
        """Edits the given Game Export settings of this defined character; the others keep their values (defaults:
        the root's name, Atlas Scale 1, Padding 2 pixels, Deformation ``"live_mesh"``, Tolerance 0.25 px, Sizes
        ``[1]``, Page Size 4096, Alpha ``"premultiplied"``, no Shared Atlas).
        ``deformation`` is how the game deforms Mesh-bound parts: ``"live_mesh"``, ``"corrections"`` (fitted when
        exported) or ``"both"``; ``tolerance`` (0.01 to 10 px, document pixels) is the largest drift a Corrections fit
        aims for and also sets the render-mesh detail of Live Mesh parts (smaller is denser). GAME-044:
        ``sizes`` lists the atlas sizes written, each a multiple of Atlas Scale (``0.5``, ``1``, ``2``; at least
        one); ``page_size`` is the largest atlas page (1024, 2048, 4096 or 8192 pixels; more pages are written
        when the pictures do not fit); ``alpha`` is ``"premultiplied"`` or ``"straight"`` (with edge bleed);
        ``shared_atlas`` names an atlas that characters with the same name share (``""``: none).
        Refused (``invalid_target``) unless the object is a defined character: call ``define_character`` first.
        One undo step."""
        self.session.mutate(self._characters.game_character, self.id,
                            self._game_settings(output_name, atlas_scale, padding, deformation, tolerance,
                                                sizes, page_size, alpha, shared_atlas))
        return self

    # Skins (GAME-032, owner decision D11): a Slot is a Drawing Layer inside the character; a Skin records the
    # drawing some of them show. Skins are structure (never keyed); Active Skin is keyable with Step keys.
    @property
    def skins(self) -> list:
        """The Skins of this defined character: ``{id, name, entries: [{layer, drawing}]}`` in the order they were
        made; ``[]`` when there are none or the object is not a defined character."""
        settings = self.game_character
        return settings.get("skins", []) if settings else []

    @property
    def active_skin(self) -> str | None:
        """Active Skin's base value: the id of the Skin Vecto shows and the game starts with, or ``None``."""
        settings = self.game_character
        return settings.get("active_skin") if settings else None

    def _skin_id(self, skin: str | None) -> str:
        if not skin:
            return ""
        for item in self.skins:
            if skin in (item["id"], item["name"]):
                return item["id"]
        raise KeyError(f"This character has no Skin {skin!r}")

    def new_skin(self) -> str:
        """New Skin from Current: a Skin named "Skin" (numbered when taken) from the drawing each Drawing Layer's
        Show drawing picks at the current frame (layers on Follow Timing are left out). Returns its id. One undo
        step."""
        return self.session.mutate(self._characters.game_skin, self.id, "new")["skin"]

    def rename_skin(self, skin: str, name: str):
        """Renames a Skin (its id or name). One undo step."""
        self.session.mutate(self._characters.game_skin, self.id, "rename", self._skin_id(skin), name)
        return self

    def delete_skin(self, skin: str):
        """Deletes a Skin (its id or name); Active Skin keys that chose it then show None. One undo step."""
        self.session.mutate(self._characters.game_skin, self.id, "delete", self._skin_id(skin))
        return self

    def set_active_skin(self, skin: str | None):
        """Sets Active Skin (a Skin's id or name, ``None`` for None) as the Attributes field does: a key where the
        property is keyed or Auto Key is on, otherwise its base value. One undo step."""
        return self.set({"game.active_skin": self._skin_id(skin)})

    def key_active_skin(self, frame: int, skin: str | None):
        """Keys Active Skin (Step) at ``frame`` to a Skin (id or name) or ``None``. One undo step."""
        return self.key("game.active_skin", frame=frame, value=self._skin_id(skin))

    def game_character_report(self, *, exclude: list[str] | None = None) -> dict:
        """The Export Game Character preflight: ``name``, ``settings``, ``exportable``, ``counts`` and ``rows`` (one
        per contribution: ``id``, ``object``, ``name``, ``feature``, ``status``, ``reason``, ``excluded``,
        ``drift``: a row's measured largest drift in px (document pixels), ``None`` until an export measured it, and
        ``drift_action`` / ``drift_frame``: where it is largest, an Action name and frame; ``None`` and 0 for the
        rest pose; both ``None`` for a test pose of the corrections fit). An excluded row keeps its own status and
        reason."""
        return export_game_character(self.session, self.id, dry_run=True, exclude=exclude).result["report"]

    def fit_game_character_corrections(self, *, exclude: list[str] | None = None) -> dict | None:
        """Fits the corrections of Deformation ``"corrections"`` or ``"both"`` without writing anything (GAME-013),
        as the export does: ``line`` (the report's result line) and ``bindings`` (per fitted Mesh binding:
        ``drift_max``, ``drift_p95``, ``tolerance``, ``reached``, ``problem``, ``part``, ``action``, ``frame``,
        ``drivers``, ``samples``, ``bytes``, ``seconds``, ``rest_order``: True when a keyed In Front, which
        Corrections do not follow, leaves it in its rest triangle order); ``None`` with Live Mesh or while a Refused
        row blocks.
        Fitting takes seconds to minutes; the job reports the phase ``fitting`` and can be cancelled."""
        return export_game_character(self.session, self.id, dry_run=True, check=True, exclude=exclude).result.get(
            "corrections")

    def check_game_character(self, *, exclude: list[str] | None = None) -> dict | None:
        """The export's conformance check without writing anything (GAME-007): the runtime's pose of the exported
        file against Vecto at rest and at every Action frame. Returns ``passed``, ``line`` (the report's last line),
        ``largest`` and ``allowed`` (units), ``action`` and ``frame`` where it is, ``element``, ``quantity``,
        ``largest_matrix``, ``poses``, ``values``, ``failures``, ``first_failure`` and ``error``; ``None`` while a
        Refused row blocks the export."""
        return export_game_character(self.session, self.id, dry_run=True, check=True, exclude=exclude).result.get(
            "conformance")

    def game_character_preview(self, *, exclude: list[str] | None = None, fit: bool = False,
                               action: str | None = None, blend_to: str | None = None, mix: float = 0.2,
                               frame: int | None = None, skin: str | None = None) -> dict | None:
        """The drift the Export Game Character window's Game Preview shows (GAME-041), without writing anything:
        the runtime's pose of the exported file against Vecto at every Action frame, per render vertex. Returns
        ``tolerance`` (px) and ``modes``: per data set (``mode`` ``"live_mesh"`` or ``"corrections"``) its
        ``actions``, each with ``name``, ``frames``, ``frame_rate``, ``loop``, ``largest`` (the worst point over
        the Action) and ``frame_drift`` (per frame); a point is ``{drift, frame, part, point}`` or ``None`` when
        nothing is compared. ``fit`` False (the default) skips the corrections fit, as the preview does until
        Fit Corrections; True fits them first (seconds to minutes). ``None`` while a Refused row blocks.

        GAME-042, Blend To: with ``action`` and ``blend_to`` (two Action names) the result also holds ``blend``:
        ``action`` plays one cycle, then the runtime's mixer starts ``blend_to`` as a queued Action, crossfading
        over ``mix`` seconds (0 to 2). It lists ``frames``, ``frame_rate``, ``switch_frame``, ``crossfade_end``,
        ``loop``, ``crossfade`` (``compared`` with Vecto's own crossfade, or its ``failure``) and per data set
        ``mode`` its ``frames``: ``frame``, ``share`` of ``blend_to``, ``crossfade`` and ``drift``; ``frame``
        limits the list to that frame of the transition.

        PREVIEW-POLISH, Skin: ``skin`` (a Skin name, ``""`` for None) measures the preview with that Skin as
        Active Skin, as the preview's Skin list shows it; the document's Active Skin is unchanged."""
        blend = None
        if blend_to is not None:
            if action is None:
                raise ValueError("blend_to needs action, the Action played first")
            blend = {"from": action, "to": blend_to, "mix": float(mix)}
            if frame is not None:
                blend["frame"] = int(frame)
        return export_game_character(self.session, self.id, dry_run=True, check=True, preview=True, fit=fit,
                                     exclude=exclude, preview_blend=blend, preview_skin=skin).result.get("preview")

    def export_game_character(self, folder, *, overwrite: bool = False, exclude: list[str] | None = None,
                              json: bool = True, binary: bool = True):
        """Export Game Character into the existing ``folder`` as a ``Job``: ``<name>.vchar.json``, the binary
        ``<name>.vchar`` and the atlas ``<name>@<scale>x_0.png``; ``json`` or ``binary`` False leaves that file out.
        Refused rows block unless their ``id`` is in ``exclude``. The result holds ``files`` and ``conformance``,
        and ``corrections`` when Deformation fitted corrections (GAME-013)."""
        return export_game_character(self.session, self.id, folder, overwrite=overwrite, exclude=exclude, json=json,
                                     binary=binary)
