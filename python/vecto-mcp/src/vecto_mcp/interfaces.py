"""Shared Custom/Asset control interface tools."""


def register(server, attached, invoke, read, edit):
    @server.tool(annotations=read)
    def vecto_interface_describe(targets: list[str], asset_interface: bool = False) -> dict:
        """Read Custom (or Asset) controls/groups: IDs, order, defaults, values and paired-row UUIDs."""
        return invoke(attached().document.interfaces.describe, targets, asset_interface=asset_interface)

    @server.tool(annotations=edit)
    def vecto_interface_replace(targets: list[str], interface: dict, expected: dict,
                                asset_interface: bool = False, operation_id: str | None = None) -> dict:
        """Replace shared controls/groups through Edit Interface in one undo step. Interface: groups
        [{id,title,collapsed}], controls [{id,name,type,default,minimum,maximum,step,decimals,clamp_min,clamp_max,options,
        description,group,row}]. Types number/boolean/choice/color; color default is a serialized Vecto
        color. Keep IDs to preserve values/keys; omitted IDs create controls. Adjacent controls can share
        a row UUID (max 2). Private controls and other tabs survive; destructive range edits are refused."""
        return invoke(attached().document.interfaces.replace, targets, interface, asset_interface=asset_interface,
                      expected=expected, operation_id=operation_id)
