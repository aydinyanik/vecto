"""Flat binding of the Vecto native automation protocol (the SDK in `vecto` builds on it). Never imports Qt or MCP."""
from .client import Connection, OutcomeUnknown, Preview, VectoError, connect
from .discovery import Instance, instances

__all__ = ["Connection", "Instance", "OutcomeUnknown", "Preview", "VectoError", "connect", "instances"]
