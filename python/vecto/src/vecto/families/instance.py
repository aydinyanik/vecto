"""The ``Instance`` family: source, Make Master and INSTANCE-002 overrides (API-007)."""
from ..node import Node, Record


class Instance(Node):
    """A linked Instance of a master: ``source`` (read/write), ``overrides``, ``overridable``, ``make_master()``,
    ``localize``/``unlocalize``/``reset_overrides``/``clear_inactive_overrides``."""

    family = "instance"

    @property
    def instance_info(self) -> Record:
        """``source``, ``keyed_source``, ``override_count``, ``inactive_count``, ``overrides``, ``overridable`` and
        ``make_master`` availability."""
        target = self.session.call(self.session.rpc.document.references.describe, [self.id])["targets"][0]
        return Record(self, target["instance"] or {})

    @property
    def source(self) -> Node:
        return self.document.node(self.instance_info.source)

    @source.setter
    def source(self, value):
        self.document.nodes(self).set_instance_source(value)

    @property
    def overrides(self) -> list:
        """Override records (``property``, ``target``, ``active``)."""
        return [Record(self, item) for item in self.instance_info.overrides]

    @property
    def overridable(self) -> list:
        return list(self.instance_info.overridable)

    def make_master(self) -> Node:
        """Exchange roles: returns the new editable master at this Instance's place (the old source keeps its ID
        and becomes an Instance of it)."""
        receipt = self.session.mutate(self.session.rpc.document.references.make_master, self.id)
        return self.document.node(receipt["master"])

    def localize(self, *properties: str):
        """Give this Instance its own value (the one it shows now) for the source's fields."""
        self.document.nodes(self).localize(*properties)
        return self

    def unlocalize(self, *properties: str):
        self.document.nodes(self).unlocalize(*properties)
        return self

    def reset_overrides(self):
        self.document.nodes(self).reset_overrides()
        return self

    def clear_inactive_overrides(self):
        self.document.nodes(self).clear_inactive_overrides()
        return self


__all__ = ["Instance"]
