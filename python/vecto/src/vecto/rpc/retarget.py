"""Retarget Maps through the Retarget Map window (retargeting slices R2 and R3).

A map says how one defined character's motion plays on another: ``pairs`` of a source chain and a target chain
(``{source_chain, target_chain, transfer, translation, ratio}``: transfer ``rotation``, ``ik`` or ``off``;
translation ``none``, ``scaled`` (default) or ``absolute``, how the chain's parts carry the source parts' moves;
``ratio`` overrides the measured target/source chain length, a number above 0, or null for the measured one,
used by IK and Scaled translation), the ``skipped`` source chains and parts, ``skip_later`` (drawings and
controls, carried by a later slice), the default ``root_motion`` (``absolute``, ``in_place`` or ``relative``),
``facing`` (``same`` or ``opposite``) and an optional ``size_ratio`` override (null: the measured ratio). One map
per direction, stored with the clips; rig setup, never animated. Each edit is one desktop command and one undo step
(``history``) and changes every clip playing through the map; refusals change nothing.
"""
from .constraints import _Edits


class RetargetMaps(_Edits):
    """Retarget Maps between explicit character roots."""

    def __init__(self, connection):
        super().__init__(connection, "retarget_map_edit")

    def describe(self, maps: list[str] | None = None, *, source: str | None = None, target: str | None = None,
                 clip_source: str | None = None, suggest: bool = False):
        """Up to 64 maps (``maps`` IDs, else every map, filtered by the ``source``/``target`` character roots):
        each map as ``set`` takes it (``id``, ``source``, ``target``, ``pairs``, ``skipped``, ``skip_later``,
        ``root_motion``, ``facing``, ``size_ratio``) plus ``measured_size_ratio`` and ``report``: per pair the chain
        names, part ``parts`` links ``{source, target}``, ``by_fraction`` (part counts differ: each target part
        takes the turn at the same fraction of the chain's length), ``measured_ratio``, the played ``ratio`` and
        the pair's ``ratio_override`` (null: measured), ``held_ik_tags`` (IK Strength held at 0 while the clip
        plays), ``driven_ik_tags`` (IK transfer: the target IK Chains the source chain's end drives) and
        ``problem`` (why this pair cannot play; null when it can); ``unpaired`` rows ``{kind chain|part|later,
        item, name, skipped}``, ``target_only_chains``, the two ``source_root``/``target_root`` parts, the played ``size_ratio``,
        ``problem`` (invalid map) and ``refusal`` (why Apply and playback refuse). With ``clip_source`` (an
        animation source ID) the report adds the parts that source moves outside the paired chains. With
        ``suggest`` each map adds Suggest Pairs ``suggestions`` from the installed synonym list (nothing stored).
        Side-effect free."""
        params = {}
        if maps is not None:
            params["maps"] = list(maps)
        for key, value in (("source", source), ("target", target), ("clip_source", clip_source)):
            if value is not None:
                params[key] = value
        if suggest:
            params["suggest"] = True
        return self.connection.call("retarget_map_describe", params)

    def create(self, source: str, target: str, *, expected: dict | None = None, **options):
        """New Retarget Map from the ``source`` character root to the ``target`` one (both defined), without pairs.
        Refused when that direction already has a map. The receipt's ``map`` is the new ID."""
        return self._edit("create", {"source": source, "target": target}, expected, options)

    def set(self, map: dict, *, expected: dict | None = None, **options):
        """Replaces the whole map named by ``map["id"]`` after validation (each chain paired once, chains of the two
        definitions). ``pairs`` is required; other absent fields take their defaults (a pair's ``transfer``
        ``rotation``, ``translation`` ``scaled``, ``ratio`` measured), absent ``source``/``target`` keep the
        stored ones. A pair's ``ratio`` is a number above 0, or null to go back to the measured one. Report
        fields from ``describe`` are ignored."""
        return self._edit("set", {"map": dict(map)}, expected, options)

    def remove(self, map: str, *, expected: dict | None = None, **options):
        """Deletes the map; refused while a clip plays through it."""
        return self._edit("remove", {"map": map}, expected, options)

    def reverse(self, map: str, *, expected: dict | None = None, **options):
        """Make Reverse Map: the other direction with the pairs swapped and the ratio override inverted, no skips.
        Refused when the reverse map exists. The receipt's ``map`` is the new ID."""
        return self._edit("reverse", {"map": map}, expected, options)

    def mirror(self, map: str, *, expected: dict | None = None, **options):
        """Mirror: every pair whose chains have a mirrored partner on both characters gains the partner pair with
        the same transfer, translation and ratio (symmetry pairs, then side words from the installed synonym
        list). Refused with ``no_change`` when nothing is added."""
        return self._edit("mirror", {"map": map}, expected, options)
