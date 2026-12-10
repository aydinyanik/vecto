"""API-013 text and typography tools, registered on the stdio server by ``register``."""


def register(server, attached, invoke, read, edit):
    @server.tool(annotations=read)
    def vecto_text_catalog() -> dict:
        """Typography properties for vecto_text_style (id, label, type, group, default, minimum/maximum or
        choices, paragraph), the Text kinds (point, area, artistic) and the index unit (code points)."""
        return invoke(attached().document.text.catalog)

    @server.tool(annotations=read)
    def vecto_text_fonts(query: str = "", offset: int = 0, limit: int = 100) -> dict:
        """A page (limit 1-256) of installed font faces {family, style, weight, stretch} whose family or
        style contains query (case-insensitive), with total and the font browser status."""
        return invoke(attached().document.text.fonts, query, offset=offset, limit=limit)

    @server.tool(annotations=read)
    def vecto_text_describe(targets: list[str]) -> dict:
        """Per Text: kind (point/area/artistic), content (UTF-8), length (code points), font, size, tracking,
        leading, alignment, frame, path binding, object typography, rich-text spans {start, end, style},
        formatting ranges and text animation tracks. Indices are Unicode code points."""
        return invoke(attached().document.text.describe, targets)

    @server.tool(annotations=edit)
    def vecto_text_create(content: str, expected: dict, kind: str = "point", position: dict | None = None,
                          frame: dict | None = None, path: str | None = None, contour: str | None = None,
                          start: float = 0.0, font: dict | None = None, space: str = "world",
                          operation_id: str | None = None) -> dict:
        """Create Text with content (1-4096 UTF-8 bytes) in one undo step: kind point (position {x, y}), area
        (frame {x, y, width, height}) or artistic (on path, a Curve or shape; contour a Curve contour id;
        start 0-1). font {family, style?, weight?, stretch?} is an installed face (vecto_text_fonts). space
        world or artboard. The new Text is selected; created lists it."""
        return invoke(attached().document.text.create, content, kind=kind, position=position, frame=frame, path=path,
                      contour=contour, start=start, font=font, space=space, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_text_replace(target: str, start: int, end: int, content: str, expected: dict,
                           operation_id: str | None = None) -> dict:
        """Replace Unicode code points start..end of a Text with content; start == end inserts, empty content
        deletes. Inserted text takes the replaced range's first character's style, as typing does."""
        return invoke(attached().document.text.replace, target, start, end, content, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_text_style(target: str, edits: dict, expected: dict, start: int | None = None, end: int | None = None,
                         operation_id: str | None = None) -> dict:
        """Apply typography {property: value} (vecto_text_catalog ids, e.g. text.size, text.font.family,
        text.alignment start/center/end) to code points start..end, or the whole Text without them. Paragraph
        properties widen to the touched paragraphs; Auto Key and enabled tracks key at the current frame."""
        return invoke(attached().document.text.style, target, edits, start=start, end=end, expected=expected,
                      operation_id=operation_id)
