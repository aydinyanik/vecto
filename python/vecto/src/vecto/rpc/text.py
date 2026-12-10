"""Text and typography through the desktop's own text commands (API-013)."""


class Text:
    """Text and typography through the desktop's own text commands (API-013).

    Indices are Unicode code points (Python ``str`` indices); the desktop stores UTF-8. ``create`` makes
    point, area or Artistic Text with explicit content; ``replace``/``insert``/``delete`` edit a range
    through the in-place editing session; ``style`` applies typography catalog properties to a range or the
    whole object as the inspector does (Auto Key and enabled tracks key at the current frame). Each call
    records at most one undo step; refusals change nothing.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def catalog(self):
        """The typography properties (``id``, ``label``, ``type``, ``group``, ``default``, range or
        ``choices``, ``paragraph``), the Text kinds and the index unit."""
        return self.connection.call("text_catalog")

    def fonts(self, query: str = "", *, offset: int = 0, limit: int = 100):
        """A page of the installed font faces (``family``, ``style``, ``weight``, ``stretch``) matching
        ``query`` (case-insensitive family/style search), with ``total`` and the browser ``status``."""
        return self.connection.call("text_fonts", {"query": query, "offset": offset, "limit": limit})

    def describe(self, targets: list[str]):
        """Per Text: ``kind``, ``content``, ``length``, ``font``, size/tracking/leading/alignment, ``frame``,
        ``path`` binding, object ``typography``, rich-text ``spans``, formatting ``ranges`` and ``tracks``."""
        return self.connection.call("text_describe", {"targets": list(targets)})

    def _edit(self, kind, params, expected, options):
        params.update(kind=kind, expected=self._state(expected))
        return self.connection.mutate("text_edit", params, **options)

    def create(self, content: str, *, kind: str = "point", position: dict | None = None, frame: dict | None = None,
               path: str | None = None, contour: str | None = None, start: float = 0.0, font: dict | None = None,
               space: str = "world", expected: dict | None = None, **options):
        """Create Text with ``content``: ``kind`` point (``position={"x", "y"}``), area
        (``frame={"x", "y", "width", "height"}``) or artistic (on ``path``, a Curve ``contour`` ID or the
        first, from ``start`` 0-1). ``font={"family", "style"?, "weight"?, "stretch"?}`` is an installed
        face. ``space`` world or artboard. The new Text is selected; ``created`` lists it."""
        params = {"content": content, "text_kind": kind, "space": space}
        if position is not None:
            params["position"] = position
        if frame is not None:
            params["frame"] = frame
        if path is not None:
            params.update(path=path, start=start)
        if contour is not None:
            params["contour"] = contour
        if font is not None:
            params["font"] = font
        return self._edit("create", params, expected, options)

    def replace(self, target: str, start: int, end: int, content: str, *, expected: dict | None = None, **options):
        """Replace code points ``start``..``end`` of a Text with ``content`` (typing semantics: the new text
        takes the replaced range's first character's style)."""
        return self._edit("replace", {"target": target, "start": start, "end": end, "content": content},
                          expected, options)

    def insert(self, target: str, index: int, content: str, **options):
        """Insert ``content`` at code point ``index``."""
        return self.replace(target, index, index, content, **options)

    def delete(self, target: str, start: int, end: int, **options):
        """Delete code points ``start``..``end``."""
        return self.replace(target, start, end, "", **options)

    def style(self, target: str, edits: dict, *, start: int | None = None, end: int | None = None,
              expected: dict | None = None, **options):
        """Apply typography ``{property: value}`` (catalog ids such as ``text.size``, ``text.font.family``,
        ``text.alignment``) to code points ``start``..``end`` or, without them, the whole Text."""
        params = {"target": target, "edits": [{"property": name, "value": value} for name, value in edits.items()]}
        if start is not None or end is not None:
            params.update(start=start, end=end)
        return self._edit("style", params, expected, options)
