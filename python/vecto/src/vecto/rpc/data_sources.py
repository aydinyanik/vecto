"""Data Sources: CSV, TSV and JSON tables in the document that drive properties (DATA-001, DATA-001b, DATA-004,
DATA-006, docs/features/data-sources.md): files, http(s) addresses, Google Sheets shared as "Anyone with the
link", and rows pushed by a script."""
from json import dumps


class DataSources:
    """The document's Data Sources over source IDs (or names), through the desktop's own commands.

    ``add``, ``set`` and ``remove`` record one undo step each. ``reload`` replaces the table from the file
    (or from ``text``) and is not an undo step and never marks the document modified. Properties are linked
    to a cell with :meth:`Graphs.link_data <vecto.rpc.graphs.Graphs.link_data>`.
    """

    def __init__(self, connection):
        self.connection = connection

    def _mutate(self, method, params, expected, options):
        params["expected"] = expected if expected is not None else self.connection.call("document")["state"]
        return self.connection.mutate(method, params, **options)

    def describe(self):
        """``sources`` (id, name, kind file|url|google_sheet|pushed, path or url, fetch_url, format, header, delimiter,
        encoding, decimal, reload, poll_seconds, status ok|warning|error|offline|missing, message, loaded_at,
        revision, rows, columns, titles, warnings, used_by, held, waiting; JSON sources also records_path and
        lists, the ``path`` and ``items`` of each list it can select) and ``limits``. Side-effect free."""
        return self.connection.call("data_source_describe", {})

    def cells(self, source: str, *, row: int = 0, rows: int = 20, column: int = 0, columns: int = 64):
        """A window of parsed cells (at most 200 rows by 64 columns) with the column titles."""
        return self.connection.call("data_source_cells", {"source": source, "row": row, "rows": rows,
                                                          "column": column, "columns": columns})

    def values(self, source: str, *, contains: str | None = None, start: int = 0):
        """Single values of a JSON source as ``values`` (``path``, ``text``), at most 500 from ``start``, with the
        ``total``. ``contains`` keeps paths holding that text. A path drives a property with
        ``link_data(row_by="path", path=...)``."""
        params = {"source": source, "start": start}
        if contains is not None:
            params["contains"] = contains
        return self.connection.call("data_source_values", params)

    def add_pushed(self, *, rows: list | None = None, titles: list[str] | None = None, json=None,
                   name: str | None = None, expected: dict | None = None, **options):
        """Adds a source without a file or address: ``rows`` (lists of text, numbers, Booleans or None) with
        optional column ``titles``, or any ``json`` value. ``push`` replaces its data later. One undo step."""
        params = _pushed(rows, titles, json)
        if name is not None:
            params["name"] = name
        return self._mutate("data_source_add", params, expected, options)

    def push(self, source: str, *, rows: list | None = None, titles: list[str] | None = None, json=None,
             expected: dict | None = None, **options):
        """Sets a source's data: ``rows`` for a CSV/TSV source (``titles`` omitted keeps the current column
        titles), ``json`` for a JSON source. Like a reload it is not an undo step, and the next reload from the
        source's own file or address replaces it. ``status`` is ``waiting`` while the source is on Hold."""
        params = _pushed(rows, titles, json)
        params["source"] = source
        return self._mutate("data_source_push", params, expected, options)

    def hold(self, source: str, hold: bool = True, *, expected: dict | None = None, **options):
        """Hold freezes what the source shows while its data keeps loading; ``hold=False`` shows the newest
        data. Not an undo step and not saved."""
        return self._mutate("data_source_hold", {"source": source, "hold": hold}, expected, options)

    def add(self, path: str | None = None, *, url: str | None = None, name: str | None = None,
            relative_path: bool = True, expected: dict | None = None, **options):
        """Adds a CSV, TSV or JSON file (absolute ``path``) or a web address (``url``: http(s), or a Google Sheets link
        shared as "Anyone with the link"; the call waits for the download). Delimiter, encoding, decimal and a
        JSON source's Records path are detected; a sheet takes its name from the download. A file or address that is
        already a source returns that source."""
        if (path is None) == (url is None):
            raise ValueError("Give either path or url")
        params = {"path": path, "relative_path": relative_path} if url is None else {"url": url}
        if name is not None:
            params["name"] = name
        return self._mutate("data_source_add", params, expected, options)

    def set(self, source: str, *, expected: dict | None = None, **settings):
        """Edits ``name``, ``format``, ``header``, ``delimiter`` (comma|semicolon|tab|pipe), ``encoding``
        (utf8|utf16le|utf16be|windows1252), ``decimal`` (point|comma), ``reload`` (manual|always_on),
        ``records_path`` (JSON: the list whose items are the rows, such as ``groups[0].teams``; empty is the whole
        document), ``poll_seconds``, ``files_folder``, ``files_folder_relative``, or relinks with ``path``/``url``.
        Toggling ``header`` keeps every link on the same cells."""
        options = {key: settings.pop(key) for key in ("operation_id", "wait", "timeout") if key in settings}
        params = {key: value for key, value in settings.items() if value is not None}
        params["source"] = source
        return self._mutate("data_source_set", params, expected, options)

    def collect(self, source: str, path: str, *, expected: dict | None = None, **options):
        """Collect to CSV: saves a URL source's current data as a file (absolute ``path``) and relinks the
        source to it. One undo step."""
        return self._mutate("data_source_collect", {"source": source, "path": path}, expected, options)

    def remove(self, source: str, *, expected: dict | None = None, **options):
        """Removes the source; ``readers`` lists the objects whose links now read nothing."""
        return self._mutate("data_source_remove", {"source": source}, expected, options)

    def reload(self, source: str, *, text: str | None = None, expected: dict | None = None, **options):
        """Reloads from the file or the address, or from ``text``; ``changed`` is false when the data is the
        same. A failed download keeps the data and reports the reason (status offline, or the private-sheet
        message)."""
        params = {"source": source}
        if text is not None:
            params["text"] = text
        return self._mutate("data_source_reload", params, expected, options)


def _pushed(rows, titles, json) -> dict:
    if (rows is None) == (json is None):
        raise ValueError("Give either rows or json")
    if json is not None:
        # As text: the key order is the column order.
        return {"json": dumps(json, ensure_ascii=False, allow_nan=False)}
    params = {"rows": [list(row) for row in rows]}
    if titles is not None:
        params["titles"] = list(titles)
    return params
