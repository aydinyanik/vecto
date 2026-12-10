"""The Material object (docs/features/procedural-materials.md, section 8): a primitive covering its artboard
whose channels are the Image Outputs of its channel graph. Channel edits are the inspector channel list's own
native graph edits (one undo step each); channel structure is not animated."""
from .shape import Primitive


class MaterialObject(Primitive):
    """A Material (``material``). ``channels`` are its channel graph's Image Outputs in order (Base Color, Height,
    Normal, Roughness, Metallic, AO by default); each is a ``GraphNode`` whose ``image_output`` gives its name,
    interpretation, Main mark and normal convention. Its children are its graph's sources: read them with Object
    Image or Object Properties nodes; they do not draw separately while the Material is enabled."""
    type_token = "material"

    @property
    def channel_graph(self):
        """The graph holding the channels: the first graph with an Image Output, else the first graph."""
        graphs = self.graphs
        if not graphs:
            raise LookupError(f"{self!r} has no Node Graph to hold its channels")
        for graph in graphs:
            if any(node.image_output for node in graph.nodes):
                return graph
        return graphs[0]

    @property
    def channels(self) -> list:
        """The channel graph's Image Output nodes, in channel order."""
        return [node for node in self.channel_graph.nodes if node.image_output]

    def channel(self, name: str):
        """The channel (Image Output node) named ``name``."""
        for node in self.channels:
            if node.image_output["name"] == name:
                return node
        raise KeyError(f"{self!r} has no channel {name!r}")

    def add_channel(self, name: str = "Channel", *, interpretation: str | None = None):
        """Add Channel: ``"Emissive"`` (Color, black) and ``"Opacity"`` (Data, 1) use their presets, other names
        a Data channel holding 0.5 (``interpretation`` overrides). Returns the new channel's Image Output node."""
        graph = self.channel_graph
        receipt = graph._edit(graph._g.add_material_channel, name, interpretation=interpretation)
        created = [node for node in graph._created_nodes(receipt) if node.image_output]
        return created[0]

    def remove_channel(self, name: str):
        """Remove the channel's Image Output (the nodes that fed it stay in the graph)."""
        self.channel(name).delete()

    def rename_channel(self, name: str, new_name: str):
        """Rename a channel; names are unique within the Material."""
        return self.channel(name).rename(new_name)

    def set_channel(self, name: str, *, interpretation: str | None = None, normal: str | None = None):
        """A channel's ``interpretation`` (``"color"`` or ``"data"``) and, for Normal, its ``normal`` convention
        (``"opengl"`` or ``"directx"``)."""
        return self.channel(name).set_image_output(interpretation=interpretation, normal=normal)

    @property
    def output_size(self) -> int:
        """Output Size (MAT-013): the texture's pixels on the artboard's longer side (256 ... 8192)."""
        return self.record["output_size"]

    @output_size.setter
    def output_size(self, value: int):
        self.set_output_size(value)

    def set_output_size(self, size: int):
        """Set Output Size: 256, 512, 1024, 2048, 4096 or 8192. Changes texture detail only; nothing on the
        artboard moves. One undo step; not animatable."""
        self.document.materials.edit("output_size", [self.id], output_size=size)
        return self

    @property
    def preview_size(self) -> int:
        """Preview Size (MAT-013): the largest texture the canvas, the 3D Preview and material tags draw this
        Material at (1024, 2048 or 4096); 0 is the full Output Size. Rendered files always use Output Size."""
        return self.record["preview_size"]

    @preview_size.setter
    def preview_size(self, value: int):
        self.set_preview_size(value)

    def set_preview_size(self, size: int):
        """Set Preview Size: 1024, 2048 or 4096, or 0 for the full Output Size. It limits GPU memory while
        editing and never changes rendered files. One undo step; not animatable."""
        self.document.materials.edit("preview_size", [self.id], preview_size=size)
        return self

    def move_channel(self, name: str, index: int):
        """Move a channel to place ``index`` in the channel order."""
        return self.channel(name).move_image_output(index)


__all__ = ["MaterialObject"]
