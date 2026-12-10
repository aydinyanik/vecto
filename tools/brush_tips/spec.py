"""Description of one generated brush tip."""

from __future__ import annotations

import hashlib
import re
from dataclasses import dataclass
from typing import Callable


@dataclass(frozen=True)
class TipSpec:
    name: str
    category: str
    description: str
    method: str
    build: Callable

    @property
    def slug(self):
        return re.sub(r"[^a-z0-9]+", "-", self.name.lower()).strip("-")

    @property
    def path(self):
        return f"{self.category}/tips/{self.slug}.png"

    @property
    def seed(self):
        digest = hashlib.sha256(f"vecto-brush-tip:{self.slug}".encode()).digest()
        return int.from_bytes(digest[:8], "big")
