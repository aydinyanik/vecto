"""Character Definitions through Attributes › Character › Character and Define Character (retargeting slice R1).

Templates keep a definition's chain names, order and part hints without object IDs, saved in the document and used as
the starting suggestion on the next character. A definition describes one character for retargeting: user-named ``chains`` of parts (``{id, name, parts, contact}``),
the ``root_part`` that moves the whole character and the ``size`` measure (``rest_height`` or one chain's rest
length). Definitions are rig setup, never animated. Each edit is one desktop command and one undo step (``history``); refusals change nothing.
"""
from .constraints import _Edits


class Characters(_Edits):
    """Character Definitions of explicit character roots."""

    def __init__(self, connection):
        super().__init__(connection, "character_edit")

    def describe(self, roots: list[str]):
        """The definitions of up to 64 roots: ``characters`` (``root``, ``root_part``, ``size`` ``{measure, chain,
        value}``, ``chains`` with their rest ``length`` and ``problem``, set when a later hierarchy edit
        made the definition invalid) and ``undefined`` (roots without one). Side-effect free."""
        return self.connection.call("character_describe", {"targets": list(roots)})

    def suggest(self, root: str, template: str | None = None):
        """Suggest Chains with the installed synonym list: a whole definition (``suggestion``) whose chains carry their
        ``source`` (``ik_chain``, ``names``, ``structure`` or ``placement``). With ``template`` (a template ID, see
        ``templates``) the chains take that template's names, order and Contact; a template chain the rig lacks stays
        empty. Nothing is stored; pass it to ``define`` or ``set`` to keep it."""
        params = {"root": root}
        if template is not None:
            params["template"] = template
        return self.connection.call("character_suggest", params)

    def templates(self):
        """The document's character templates: ``{id, name, size {measure, chain (index)}, chains}``, each chain
        ``{name, contact, parts (one meaning word per part), side, qualifier, placement}``. No object IDs.
        Side-effect free."""
        return self.connection.call("character_describe", {"targets": []})["templates"]

    def save_template(self, root: str, name: str, *, expected: dict | None = None, **options):
        """Save as Template: stores ``root``'s chain names, order, Contact, size measure and part hints as a template
        in the document (part meanings from the installed synonym list). The receipt's ``template`` is its ID."""
        return self._edit("save_template", {"root": root, "name": name}, expected, options)

    def rename_template(self, template: str, name: str, *, expected: dict | None = None, **options):
        """Renames a template (names are unique without case)."""
        return self._edit("rename_template", {"template": template, "name": name}, expected, options)

    def remove_template(self, template: str, *, expected: dict | None = None, **options):
        """Deletes a template; definitions made from it are unchanged."""
        return self._edit("remove_template", {"template": template}, expected, options)

    def add_template(self, template: dict, *, expected: dict | None = None, **options):
        """Adds a whole template (as ``templates`` returns it, from this or another document) under a new ID and a
        free name, like placing a Character Template from the Asset Library. ``size.chain`` is an index or a chain
        name. The receipt's ``template`` is the new ID."""
        return self._edit("add_template", {"template": dict(template)}, expected, options)

    def define(self, root: str, definition: dict | None = None, *, expected: dict | None = None, **options):
        """Define Character: gives ``root`` a definition, empty or ``definition`` (as ``describe``/``suggest`` return
        it; chains without ``id`` get new ones)."""
        params = {"root": root}
        if definition is not None:
            params["definition"] = dict(definition)
        return self._edit("define", params, expected, options)

    def set(self, root: str, definition: dict, *, expected: dict | None = None, **options):
        """Replaces the whole definition after validation (a part in one chain only, each part inside the one before,
        unique names). ``size.chain`` names a chain by ID or name."""
        return self._edit("set", {"root": root, "definition": dict(definition)}, expected, options)

    def remove(self, root: str, *, expected: dict | None = None, **options):
        """Deletes the definition; the rig and its animation are unchanged."""
        return self._edit("remove", {"root": root}, expected, options)

    def capture_pose(self, root: str, *, expected: dict | None = None, **options):
        """Set from Current Pose: stores the pose shown at the current frame (keys, Poses tags and solved IK
        chains; not other constraint tags) where it differs from rest as the retarget pose (``retarget_pose`` ``[{part, property, value}]``).
        Rest is a Bone's captured rest (Stretch 1), otherwise the authored base value. Refused when nothing
        changes."""
        return self._edit("capture_pose", {"root": root}, expected, options)

    def apply_pose(self, root: str, *, expected: dict | None = None, **options):
        """Reset Rig to Retarget Pose: puts the rig's own values in the stored pose like Attributes edits (keys
        where tracks are active or Auto Key is on). Refused when the rig is already in it."""
        return self._edit("apply_pose", {"root": root}, expected, options)

    def clear_pose(self, root: str, *, expected: dict | None = None, **options):
        """Use Rest Pose: the rest pose becomes the retarget pose again (the rig itself does not move)."""
        return self._edit("clear_pose", {"root": root}, expected, options)

    def game_character(self, root: str, settings: dict, *, expected: dict | None = None, **options):
        """Game Export (GAME-004, GAME-045): edits the export settings of the character defined on ``root``.
        ``settings``: ``output_name``, ``atlas_scale`` 0.1-8, ``padding`` 0-64 pixels, GAME-013 ``deformation``
        ``"live_mesh"`` | ``"corrections"`` | ``"both"`` and ``tolerance`` 0.01-10 units, GAME-044 ``sizes`` (a list
        of 0.5, 1, 2), ``page_size`` 1024 | 2048 | 4096 | 8192, ``alpha`` ``"premultiplied"`` | ``"straight"`` and
        ``shared_atlas`` (a name, ``""`` for none); missing fields keep their values. A root without a Character Definition is refused (``invalid_target``): define it first. Export
        settings are delivery configuration, never keyed. One undo step."""
        return self._edit("game_character", {"root": root, "settings": dict(settings)}, expected, options)

    def game_skin(self, root: str, action: str, skin: str | None = None, name: str | None = None, *,
                  expected: dict | None = None, **options):
        """Skins (GAME-032) of the character defined on ``root``: ``action`` ``"new"`` (New Skin from Current: the
        drawing each of its Drawing Layers' Show drawing picks at the current frame, named "Skin"; returns its id as
        ``skin``), ``"rename"`` (``skin`` id, ``name``) or ``"delete"`` (``skin`` id; Active Skin keys that chose it
        then show None). Returns ``skins`` and ``active_skin``. Active Skin itself is the keyable property
        ``game.active_skin`` of the root (a Skin id, ``""`` for None): set and key it through the property path.
        One undo step."""
        params = {"root": root, "action": action}
        if skin is not None:
            params["skin"] = skin
        if name is not None:
            params["name"] = name
        return self._edit("game_skin", params, expected, options)
