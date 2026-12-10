"""The ``Text`` family: content, ranges and typography through the desktop's text commands (API-013).

Indices are Unicode code points (Python ``str`` indices). Creation is ``Artboard.create_text``.
"""
from ..node import Record
from .shape import Shape, plain


class Text(Shape):
    """Point, area or Artistic Text: ``content`` (read/write), ``replace``/``insert``/``delete``/``append`` on code
    point ranges and ``style`` (typography on a range or the whole object); ``info`` is the full describe."""

    family = "text"

    @property
    def info(self) -> Record:
        """``kind``, ``content``, ``length``, ``font``, ``size``, ``tracking``, ``leading``, ``alignment``, ``frame``,
        ``path`` binding, ``typography``, ``spans``, ``ranges`` and ``tracks``."""
        return Record(self, self.session.call(self.session.rpc.document.text.describe, [self.id])["targets"][0])

    @property
    def content(self) -> str:
        return self.info.content

    @content.setter
    def content(self, value: str):
        self.replace(0, self.info.length, value)

    @property
    def spans(self) -> list:
        """Rich-text runs (``start``, ``end``, ``style``)."""
        return [Record(self, span) for span in self.info.spans]

    def _text_edit(self, operation, *args, **kwargs):
        self.session.mutate(operation, *args, **kwargs)
        return self

    def replace(self, start: int, end: int, content: str) -> "Text":
        """Replace code points ``start``..``end`` (the new text takes the replaced range's first style)."""
        return self._text_edit(self.session.rpc.document.text.replace, self.id, start, end, content)

    def insert(self, index: int, content: str) -> "Text":
        return self.replace(index, index, content)

    def delete(self, start: int | None = None, end: int | None = None):
        """Delete code points ``start``..``end``; without a range, delete the Text object itself."""
        if start is None and end is None:
            return super().delete()
        return self.replace(start, end, "")

    def append(self, content: str) -> "Text":
        length = self.info.length
        return self.replace(length, length, content)

    def style(self, values: dict | None = None, /, *, start: int | None = None, end: int | None = None,
              **named) -> "Text":
        """Typography (catalog ids such as ``text.size``, ``text.font.family``; a bare name gets the ``text.``
        prefix: ``size=24``) on code points ``start``..``end`` or the whole Text (inspector keying rules)."""
        edits = {(name if "." in name else "text." + name): plain(value)
                 for name, value in {**(values or {}), **named}.items()}
        return self._text_edit(self.session.rpc.document.text.style, self.id, edits, start=start, end=end)


__all__ = ["Text"]
