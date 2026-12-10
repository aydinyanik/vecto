"""``Entity`` (anything with a native ID), ``node_id`` and ``Record`` (a structured describe entry)."""


class Entity:
    """Anything with a native ID in one session's document; equal by ID."""

    def __init__(self, document, id: str):
        object.__setattr__(self, "document", document)
        object.__setattr__(self, "id", id)

    @property
    def session(self):
        return self.document.session

    def __eq__(self, other):
        return isinstance(other, Entity) and other.id == self.id and other.document is self.document

    def __hash__(self):
        return hash(self.id)

    def __repr__(self):
        return f"{type(self).__name__}({self.id!r})"


def node_id(value) -> str:
    """The native ID of a ``Node``/``Artboard`` or an ID string (node references)."""
    if isinstance(value, Entity):
        return value.id
    if isinstance(value, str) and value:
        return value
    raise TypeError(f"Expected a Node, Artboard or ID, got {value!r}")


class Record:
    """A structured describe entry (an anchor, a fill, an FX, a Field layer, …): its fields read as attributes
    (``record.data`` is the native describe). Records are snapshots; edits go through their methods."""

    def __init__(self, node, data: dict):
        self.node, self.data = node, data

    def __getattr__(self, name):
        if name.startswith("_") or name in ("node", "data"):
            raise AttributeError(name)
        try:
            return self.data[name]
        except KeyError:
            raise AttributeError(f"{type(self).__name__} has no field {name!r}") from None

    def __eq__(self, other):
        return type(other) is type(self) and other.node == self.node and other.data.get("id") == self.data.get("id")

    def __hash__(self):
        return hash((type(self), self.data.get("id")))

    def __repr__(self):
        return f"{type(self).__name__}({self.data.get('id', self.data.get('property'))!r})"


__all__ = ["Entity", "Record", "node_id"]
