"""Data Sources (DATA-001, DATA-001b, DATA-004, DATA-006, docs/features/data-sources.md): ``doc.data`` and
``DataSource`` records."""
from ..records import Record


class DataSource(Record):
    """A CSV, TSV or JSON table in the document: ``id``, ``name``, ``kind`` (file, url, google_sheet, pushed),
    ``path`` or ``url``,
    ``format``, ``header``, ``delimiter``, ``encoding``, ``decimal``, ``reload``, ``poll_seconds``, ``status``
    (ok, warning, error, offline, missing), ``message``, ``loaded_at``, ``revision``, ``rows``, ``columns``,
    ``titles``, ``warnings``, ``used_by``, ``held`` and ``waiting``; JSON sources also ``records_path``
    and ``lists``. Link a property to one of its cells with ``node.link_data``."""

    def __init__(self, data_sources: "DataSources", data: dict):
        super().__init__(data_sources.document, data)
        self.data_sources = data_sources

    @property
    def id(self) -> str:
        return self.data["id"]

    def _fresh(self) -> "DataSource":
        return self.data_sources.get(self.data["id"]) or self

    def cells(self, *, row: int = 0, rows: int = 20, column: int = 0, columns: int = 64) -> list:
        """Up to 200 rows by 64 columns of cell text, from ``row``/``column``."""
        return self.data_sources._call(self.data_sources._rpc.cells, self.id, row=row, rows=rows, column=column,
                                       columns=columns)["cells"]

    def values(self, contains: str | None = None) -> dict:
        """A JSON source's single values as ``{path: text}`` (at most 500; ``contains`` filters the paths). Link
        one with ``node.link_data(source, prop, row_by="path", path=...)``."""
        found = self.data_sources._call(self.data_sources._rpc.values, self.id, contains=contains)["values"]
        return {value["path"]: value["text"] for value in found}

    def push(self, rows=None, *, titles: list[str] | None = None, json=None) -> bool:
        """Sets the data from the script: ``rows`` as lists of cells (``titles`` omitted keeps the current ones)
        or as dicts by column title, or ``json`` for a JSON source. Returns whether the shown data changed;
        on Hold it waits. Not an undo step; the next reload from a file or address replaces it."""
        rows, titles = _rows(rows, titles)
        return bool(self.data_sources._mutate(self.data_sources._rpc.push, self.id, rows=rows, titles=titles,
                                              json=json).get("changed"))

    def hold(self, hold: bool = True) -> "DataSource":
        """Freezes what the source shows while its data keeps loading (``waiting`` tells when newer data came);
        ``hold(False)`` shows the newest data. Not an undo step and not saved."""
        self.data_sources._mutate(self.data_sources._rpc.hold, self.id, hold)
        return self._fresh()

    @property
    def images(self) -> dict:
        """Files named by cells that drive images (Image Source): ``folder``, ``files`` (distinct names), ``ready``,
        ``missing`` (``file`` and ``message`` each), ``session_loading`` and ``session_decodes``. Empty when no
        image reads this source."""
        return self._fresh().data.get("images", {})

    def set(self, **settings) -> "DataSource":
        """``name``, ``header``, ``delimiter``, ``encoding``, ``decimal``, ``records_path`` (JSON),
        ``reload``, ``poll_seconds``,
        ``files_folder`` (where relative file names in cells start; empty: the data file's
        folder) or a relink by ``path``/``url``. One undo step; a header toggle keeps links on their cells."""
        self.data_sources._mutate(self.data_sources._rpc.set, self.id, **settings)
        return self._fresh()

    def rename(self, name: str) -> "DataSource":
        return self.set(name=name)

    def reload(self, *, text: str | None = None) -> bool:
        """Reloads from the file or the address (or ``text``); returns whether the data changed. Not an undo
        step. A failed download keeps the data and raises with the reason."""
        return bool(self.data_sources._mutate(self.data_sources._rpc.reload, self.id, text=text).get("changed"))

    def collect(self, path) -> "DataSource":
        """Collect to CSV: saves this URL source's data as a file (absolute path) and relinks to it."""
        self.data_sources._mutate(self.data_sources._rpc.collect, self.id, os_path(path))
        return self._fresh()

    def remove(self) -> list:
        """Removes the source; returns the IDs of objects whose links now read nothing."""
        return list(self.data_sources._mutate(self.data_sources._rpc.remove, self.id).get("readers") or ())


class DataSources:
    """The document's Data Sources (``doc.data``): iterable ``DataSource`` records and ``add``."""

    def __init__(self, document):
        self.document = document

    @property
    def _rpc(self):
        return self.document.session.rpc.document.data_sources

    def _call(self, operation, *args, **kwargs) -> dict:
        return self.document.session.call(operation, *args, **kwargs)

    def _mutate(self, operation, *args, **kwargs) -> dict:
        return self.document.session.mutate(operation, *args, **kwargs)

    def describe(self) -> dict:
        return self._call(self._rpc.describe)

    def _items(self) -> list:
        return [DataSource(self, s) for s in self.describe()["sources"]]

    def __iter__(self):
        return iter(self._items())

    def __len__(self):
        return len(self.describe()["sources"])

    def get(self, source: str) -> DataSource | None:
        """By ID or name."""
        return next((s for s in self._items() if source in (s.data["id"], s.data["name"])), None)

    def add(self, path: str, *, name: str | None = None, relative_path: bool = True) -> DataSource:
        """Adds a CSV, TSV or JSON file (absolute path); an already added file returns its source."""
        receipt = self._mutate(self._rpc.add, os_path(path), name=name, relative_path=relative_path)
        return DataSource(self, receipt["source"])

    def add_pushed(self, rows=None, *, titles: list[str] | None = None, json=None,
                   name: str | None = None) -> DataSource:
        """Adds a source that only scripts feed, from ``rows`` (lists of cells, or dicts by column title) or any
        ``json`` value; ``DataSource.push`` replaces its data later."""
        rows, titles = _rows(rows, titles)
        receipt = self._mutate(self._rpc.add_pushed, rows=rows, titles=titles, json=json, name=name)
        return DataSource(self, receipt["source"])

    def add_url(self, url: str, *, name: str | None = None) -> DataSource:
        """Adds an http(s) address or a Google Sheets link shared as "Anyone with the link" (the call waits
        for the download); a sheet is named from the download. An already added address returns its source."""
        receipt = self._mutate(self._rpc.add, url=url, name=name)
        return DataSource(self, receipt["source"])


def _rows(rows, titles):
    """Rows given as dicts become lists, with the keys as titles in the order first seen."""
    rows = None if rows is None else list(rows)
    if not rows or not all(isinstance(row, dict) for row in rows):
        return rows, titles
    if titles is None:
        titles = list(dict.fromkeys(key for row in rows for key in row))
    return [[row.get(title) for title in titles] for row in rows], titles


def os_path(path) -> str:
    import os  # noqa: PLC0415
    return os.fspath(path)
