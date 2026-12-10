"""Audio FX tags (FX Chains), their effect stacks, Curve Probes and audio-driven Fields through the desktop's own
Audio FX commands (API-030)."""


class Audio:
    """Audio FX on explicit IDs (API-030).

    Targets are audio-bearing clips (editorial audio or video with sound), FX Chains (Audio FX tags), effects, Curve
    Probes or effect Field layers, by the IDs ``describe`` reports. Each edit is one desktop command and one undo step
    (``history``); the explicit IDs are the command's selection context and the caller's selection is kept; refusals
    change nothing. ``set`` keys at the playhead when the member's track is enabled or Auto Key is on, as the
    inspector does; explicit-frame keys use ``document.timeline.set_keys`` with the owner/property of
    ``describe``'s address rules (effect and layer members on the chain's ``definition``, chain Enabled and probe
    members on the clip). Full Field layer lists (groups, remaps) of an effect use ``document.fields.set_layers`` with
    the effect ID as owner.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def _edit(self, kind: str, targets, expected, options, **params):
        body = {"kind": kind, "targets": list(targets), "expected": self._state(expected)}
        body.update({key: value for key, value in params.items() if value is not None})
        return self.connection.mutate("audio_edit", body, **options)

    def catalog(self):
        """The 14 effect ``kinds`` (token, label, ``members`` with type, range, default, units, Step and mode
        ``choices``), the Curve Probe members and the Chorus preset names."""
        return self.connection.call("audio_catalog")

    def describe(self, targets: list[str] | None = None, *, artboards: list[str] | None = None):
        """``clips`` (explicit clips, else every audio-bearing clip of ``artboards``, default the active one): ``id``,
        ``name``, ``kind`` (audio|video), ``locked``, ``chains`` in signal order (``id``, shared ``definition``,
        ``name``, ``enabled``, ``keyed``, ``linked`` clips, ``effects`` in signal order with ``kind``, ``enabled``,
        ``values`` by member, ``keyed`` members and ``fields`` (Field layers with ``probe_position``)) and ``probes``
        (``curve``, ``beat_source``, ``values``, ``keyed``). Authored base values. Side-effect free."""
        params = {}
        if targets:
            params["targets"] = list(targets)
        if artboards:
            params["artboards"] = list(artboards)
        return self.connection.call("audio_describe", params)

    # FX Chains (the Object Manager's Audio FX rows and menus).
    def add_chain(self, clips: list[str], *, expected: dict | None = None, **options):
        """Add an FX Chain to each clip (Add FX Chain); ``created`` lists the new chains."""
        return self._edit("add_chain", clips, expected, options)

    def remove_chains(self, chains: list[str], *, expected: dict | None = None, **options):
        return self._edit("remove_chains", chains, expected, options)

    def rename_chain(self, chains: list[str], name: str, *, expected: dict | None = None, **options):
        """Rename chains (a linked chain's shared definition)."""
        return self._edit("rename_chain", chains, expected, options, name=name)

    def make_unique(self, chains: list[str], *, expected: dict | None = None, **options):
        """Give linked chains their own definition (effects, tracks and keys cloned with new IDs)."""
        return self._edit("make_unique", chains, expected, options)

    def transfer_chain(self, chain: str, clip: str, *, before: str | None = None, copy: bool = False,
                       linked: bool = False, expected: dict | None = None, **options):
        """Move a chain to ``clip`` before chain ``before`` (default: last), or copy it (``linked`` shares the
        definition), as the Object Manager drag does."""
        return self._edit("transfer_chain", [chain], expected, options, destination=clip, before=before, copy=copy,
                          linked=linked)

    # Effects.
    def add_effect(self, targets: list[str], kind: str, *, expected: dict | None = None, **options):
        """Append an effect of ``kind`` (``catalog()`` tokens: gain, filter, stereo, eq, wah, compressor, delay,
        reverb, distortion, chorus, tremolo, phaser, vibrato, gate) to explicit chains, or to clips' first chain (a
        clip without one gets a new chain). A linked definition gets one effect."""
        return self._edit("add_effect", targets, expected, options, effect=kind)

    def remove_effects(self, effects: list[str], *, expected: dict | None = None, **options):
        return self._edit("remove_effects", effects, expected, options)

    def duplicate_effects(self, effects: list[str], *, expected: dict | None = None, **options):
        """Duplicate effects below themselves with new IDs, their tracks and keys copied."""
        return self._edit("duplicate_effects", effects, expected, options)

    def move_effects(self, effects: list[str], direction: int, *, expected: dict | None = None, **options):
        """Move Up (``-1``) / Move Down (``1``) in signal order."""
        return self._edit("move_effects", effects, expected, options, direction=direction)

    def transfer_effect(self, effect: str, *, chain: str | None = None, before: str | None = None,
                        copy: bool = False, expected: dict | None = None, **options):
        """Reorder an effect before ``before`` (default: last) in its own chain or in ``chain``; ``copy`` copies it
        (new IDs, keys copied); a move between definitions takes its tracks along."""
        return self._edit("transfer_effect", [effect], expected, options, destination=chain, before=before, copy=copy)

    def set(self, targets: list[str], member: str, value, *, expected: dict | None = None, **options):
        """Set one member on chains (``enabled``), effects (``catalog()`` members, e.g. ``gain``, ``cutoff``,
        ``mode`` by index or choice label, ``enabled``), probes (``start``, ``timing``, ...) or Field layers
        (``strength``, ``probe_position``, ``enabled``, ...). Keys at the playhead per the inspector's rule."""
        return self._edit("set", targets, expected, options, member=member, value=value)

    def apply_preset(self, effects: list[str], preset: str, *, expected: dict | None = None, **options):
        """Apply a Chorus / Flanger preset (``catalog()["chorus_presets"]``) as one authored edit."""
        return self._edit("preset", effects, expected, options, preset=preset)

    # Curve Probes.
    def add_probe(self, clips: list[str], *, expected: dict | None = None, **options):
        return self._edit("add_probe", clips, expected, options)

    def remove_probes(self, probes: list[str], *, expected: dict | None = None, **options):
        return self._edit("remove_probes", probes, expected, options)

    def rename_probes(self, probes: list[str], name: str, *, expected: dict | None = None, **options):
        return self._edit("rename_probes", probes, expected, options, name=name)

    def reorder_probes(self, probes: list[str], position: int, *, expected: dict | None = None, **options):
        """Move probes to a zero-based ``position`` in their clip's probe list."""
        return self._edit("reorder_probes", probes, expected, options, position=position)

    def duplicate_probes(self, probes: list[str], *, expected: dict | None = None, **options):
        return self._edit("duplicate_probes", probes, expected, options)

    def set_curve(self, probes: list[str], curve: str | None, *, expected: dict | None = None, **options):
        """Point probes at a single-contour curve (``None`` clears)."""
        return self._edit("probe_curve", probes, expected, options, reference=curve)

    def set_beat_source(self, probes: list[str], source: str | None, *, expected: dict | None = None, **options):
        """Tempo timing's Beat Map: a Sound object or an audio clip (``None``: the probe's own clip)."""
        return self._edit("probe_beat_source", probes, expected, options, reference=source)

    # Audio-driven Fields.
    def add_field(self, effects: list[str], parameter: str, field: str, *, expected: dict | None = None, **options):
        """Assign Field ``field`` to numeric ``parameter`` of each effect (a per-point source layer sampled along
        the clip's Curve Probe); ``created`` lists the new layers."""
        return self._edit("add_field", effects, expected, options, parameter=parameter, field=field)

    def remove_fields(self, layers: list[str], *, expected: dict | None = None, **options):
        return self._edit("remove_fields", layers, expected, options)
