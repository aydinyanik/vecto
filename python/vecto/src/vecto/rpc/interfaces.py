"""Shared Custom/Asset interface authoring through the desktop editor's atomic command."""


class Interfaces:
    def __init__(self, connection):
        self.connection = connection

    def describe(self, targets: list[str], *, asset_interface: bool = False):
        """Read ordered controls/groups, stable IDs, defaults, values and paired-row UUIDs."""
        return self.connection.call("custom_interface_describe", {
            "targets": list(targets), "asset_interface": asset_interface})

    def replace(self, targets: list[str], interface: dict, *, asset_interface: bool = False,
                expected: dict | None = None, **options):
        """Replace shared controls/groups in one undo step; owner-specific controls and other tabs survive.

        interface contains groups [{id, title, collapsed}] and controls [{id, name, type, default,
        minimum, maximum, step, decimals, clamp_min, clamp_max, options, description, group, row}]. Types: number, boolean,
        choice, color. Color defaults use Vecto's serialized color string. Omit IDs for new controls;
        retain IDs to preserve values and animation. Adjacent controls may share a row UUID (max 2).
        Existing values/keys are preserved; destructive range/option changes are refused.
        """
        return self.connection.mutate("custom_interface_edit", {
            "targets": list(targets), "interface": dict(interface), "asset_interface": asset_interface,
            "expected": expected if expected is not None else self.connection.document.context()["state"]}, **options)
