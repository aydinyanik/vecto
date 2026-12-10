"""API-030 Audio FX tools, registered on the stdio server by ``register``."""

CHAIN_ACTIONS = ("add", "remove", "rename", "make_unique", "transfer")
EFFECT_ACTIONS = ("add", "remove", "duplicate", "move", "transfer", "preset")
PROBE_ACTIONS = ("add", "remove", "rename", "reorder", "duplicate", "curve", "beat_source")


def register(server, attached, invoke, read, edit):
    def audio():
        return attached().document.audio

    @server.tool(annotations=read)
    def vecto_audio_catalog() -> dict:
        """Audio FX effect kinds (token, label, members with type, range, default, units, Step flag and mode choices),
        Curve Probe members and Chorus preset names."""
        return invoke(audio().catalog)

    @server.tool(annotations=read)
    def vecto_audio_describe(targets: list[str] | None = None, artboards: list[str] | None = None) -> dict:
        """Audio-bearing clips (explicit, else every one on the artboards, default: active): FX Chains in signal
        order (id, shared definition, name, enabled, linked clips) with their effects in signal order (id, kind,
        enabled, values by member, keyed members, Field layers with probe_position) and Curve Probes (curve,
        beat_source, values). Authored base values."""
        return invoke(audio().describe, targets, artboards=artboards)

    @server.tool(annotations=edit)
    def vecto_audio_chain(action: str, targets: list[str], expected: dict, name: str | None = None,
                          clip: str | None = None, before: str | None = None, copy: bool = False,
                          linked: bool = False, operation_id: str | None = None) -> dict:
        """FX Chain (Audio FX tag) commands: add (targets = clips), remove, rename (name), make_unique, transfer (one
        chain to clip, before a chain; copy, linked = shared definition). One undo step."""
        if action not in CHAIN_ACTIONS:
            raise ValueError(f"action is one of {', '.join(CHAIN_ACTIONS)}")
        a, options = audio(), {"expected": expected, "operation_id": operation_id}
        if action == "add":
            return invoke(a.add_chain, targets, **options)
        if action == "remove":
            return invoke(a.remove_chains, targets, **options)
        if action == "rename":
            return invoke(a.rename_chain, targets, name, **options)
        if action == "make_unique":
            return invoke(a.make_unique, targets, **options)
        return invoke(a.transfer_chain, targets[0] if targets else "", clip, before=before, copy=copy, linked=linked,
                      **options)

    @server.tool(annotations=edit)
    def vecto_audio_effect(action: str, targets: list[str], expected: dict, kind: str | None = None,
                           direction: int | None = None, chain: str | None = None, before: str | None = None,
                           copy: bool = False, preset: str | None = None, operation_id: str | None = None) -> dict:
        """Audio effect stack commands: add (kind from vecto_audio_catalog onto chains, or clips' first chain),
        remove, duplicate, move (direction -1 up / 1 down), transfer (one effect before an effect, in its chain or
        chain; copy) and preset (Chorus preset name). One undo step."""
        if action not in EFFECT_ACTIONS:
            raise ValueError(f"action is one of {', '.join(EFFECT_ACTIONS)}")
        a, options = audio(), {"expected": expected, "operation_id": operation_id}
        if action == "add":
            return invoke(a.add_effect, targets, kind, **options)
        if action == "remove":
            return invoke(a.remove_effects, targets, **options)
        if action == "duplicate":
            return invoke(a.duplicate_effects, targets, **options)
        if action == "move":
            return invoke(a.move_effects, targets, direction, **options)
        if action == "preset":
            return invoke(a.apply_preset, targets, preset, **options)
        return invoke(a.transfer_effect, targets[0] if targets else "", chain=chain, before=before, copy=copy,
                      **options)

    @server.tool(annotations=edit)
    def vecto_audio_set(targets: list[str], member: str, value: float | int | bool | str, expected: dict,
                        operation_id: str | None = None) -> dict:
        """Set one member on chains (enabled), effects (catalog members; modes by index or choice label), Curve
        Probes or Field layers (strength, probe_position, ...). Keys at the playhead when the track is enabled or
        Auto Key is on, as the inspector does. One undo step."""
        return invoke(audio().set, targets, member, value, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_audio_probe(action: str, targets: list[str], expected: dict, name: str | None = None,
                          position: int | None = None, reference: str | None = None,
                          operation_id: str | None = None) -> dict:
        """Curve Probe commands: add (targets = clips), remove, rename (name), reorder (position), duplicate, curve
        (reference = a single-contour curve, null clears) and beat_source (a Sound or audio clip, null = own clip).
        One undo step."""
        if action not in PROBE_ACTIONS:
            raise ValueError(f"action is one of {', '.join(PROBE_ACTIONS)}")
        a, options = audio(), {"expected": expected, "operation_id": operation_id}
        if action == "add":
            return invoke(a.add_probe, targets, **options)
        if action == "remove":
            return invoke(a.remove_probes, targets, **options)
        if action == "rename":
            return invoke(a.rename_probes, targets, name, **options)
        if action == "reorder":
            return invoke(a.reorder_probes, targets, position, **options)
        if action == "duplicate":
            return invoke(a.duplicate_probes, targets, **options)
        if action == "curve":
            return invoke(a.set_curve, targets, reference, **options)
        return invoke(a.set_beat_source, targets, reference, **options)

    @server.tool(annotations=edit)
    def vecto_audio_field(action: str, targets: list[str], expected: dict, parameter: str | None = None,
                          field: str | None = None, operation_id: str | None = None) -> dict:
        """Audio-driven Fields: add (assign Field `field` to numeric `parameter` of each target effect, sampled along
        the clip's Curve Probe) or remove (targets = Field layers). Full layer lists: vecto_field_layers with the
        effect as owner. One undo step."""
        if action == "add":
            return invoke(audio().add_field, targets, parameter, field, expected=expected, operation_id=operation_id)
        if action == "remove":
            return invoke(audio().remove_fields, targets, expected=expected, operation_id=operation_id)
        raise ValueError("action is add or remove")
