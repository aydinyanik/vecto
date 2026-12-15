"""DATA-001/DATA-001b/DATA-004/DATA-006 Data Source tools (docs/features/data-sources.md), registered on the
stdio server by ``register``."""


def register(server, attached, invoke, read, edit):
    def sources():
        return attached().document.data_sources

    @server.tool(annotations=read)
    def vecto_data_source_describe() -> dict:
        """Data Sources in the document: id, name, kind (file|url|google_sheet|pushed), path or url, fetch_url, format,
        header, delimiter, encoding, decimal, reload, poll_seconds, status (ok|warning|error|offline|missing),
        message, loaded_at, revision, rows, columns, titles, warnings, used_by (objects whose links read the
        source), held, waiting (newer data came in while on Hold); JSON sources also records_path and lists
        (path and items of each list records_path can select); and, when cells name files for an
        image's Image Source, images: folder, files, ready, missing (file, message), session_loading and session_decodes (each distinct file is decoded once)."""
        return invoke(sources().describe)

    @server.tool(annotations=read)
    def vecto_data_source_cells(source: str, row: int = 0, rows: int = 20, column: int = 0,
                                columns: int = 64) -> dict:
        """Parsed cell text of a Data Source (id or name): at most 200 rows by 64 columns from row/column, with
        the column titles. Row 0 is the first data row (after the header row when the source has one)."""
        return invoke(sources().cells, source, row=row, rows=rows, column=column, columns=columns)

    @server.tool(annotations=read)
    def vecto_data_source_values(source: str, contains: str | None = None, start: int = 0) -> dict:
        """Single values of a JSON Data Source with their paths (such as match.home.score), at most 500 from
        start, with the total; contains keeps the paths holding that text. Use a path with vecto_link_data
        row_by=path."""
        return invoke(sources().values, source, contains=contains, start=start)

    @server.tool(annotations=edit)
    def vecto_data_source_add_pushed(rows: list[list] | None = None, titles: list[str] | None = None,
                                     json: dict | list | None = None, name: str | None = None,
                                     operation_id: str | None = None) -> dict:
        """Add a Data Source without a file or address: rows (lists of text, numbers, Booleans or null) with
        optional column titles, or json. vecto_data_source_push replaces its data later. One undo step."""
        return invoke(sources().add_pushed, rows=rows, titles=titles, json=json, name=name,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_data_source_push(source: str, rows: list[list] | None = None, titles: list[str] | None = None,
                               json: dict | list | None = None, operation_id: str | None = None) -> dict:
        """Set a Data Source's data: rows for a CSV/TSV source (without titles the current column titles stay),
        json for a JSON source. Linked objects update at once. Not an undo step; the next reload from the
        source's own file or address replaces it. status is waiting while the source is on Hold."""
        return invoke(sources().push, source, rows=rows, titles=titles, json=json, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_data_source_hold(source: str, hold: bool, operation_id: str | None = None) -> dict:
        """Hold on freezes what a Data Source shows while its data keeps loading (waiting tells when newer data
        came); off shows the newest data. Not an undo step and not saved."""
        return invoke(sources().hold, source, hold, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_data_source_add(path: str | None = None, url: str | None = None, name: str | None = None,
                              relative_path: bool = True, operation_id: str | None = None) -> dict:
        """Add a Data Source: a CSV, TSV or JSON file (absolute path), or a web address (url: http(s), or a Google
        Sheets share/edit link shared as Anyone with the link; the tab comes from its gid). Delimiter, encoding
        and decimal mark are detected; a sheet takes its name from the download. A file or address that is
        already a source returns that source. One undo step."""
        return invoke(sources().add, path, url=url, name=name, relative_path=relative_path,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_data_source_collect(source: str, path: str, operation_id: str | None = None) -> dict:
        """Collect to CSV: save a URL source's current data as a file (absolute path) and relink the source to
        that file. One undo step."""
        return invoke(sources().collect, source, path, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_data_source_set(source: str, name: str | None = None, header: bool | None = None,
                              delimiter: str | None = None, encoding: str | None = None, decimal: str | None = None,
                              reload: str | None = None, records_path: str | None = None,
                              poll_seconds: float | None = None,
                              files_folder: str | None = None, path: str | None = None, url: str | None = None,
                              operation_id: str | None = None) -> dict:
        """Edit a Data Source: name, header (first row is the header; links keep their cells), delimiter
        comma|semicolon|tab|pipe, encoding utf8|utf16le|utf16be|windows1252, decimal point|comma, reload
        manual|always_on, records_path (JSON: the list whose items are the rows, such as groups[0].teams; empty is
        the whole document), poll_seconds (10 to 86400, default 30; Google Sheets poll at most every 30 s), files_folder
        (absolute; where relative file names in cells start, empty = the data file's folder), or relink to another file (path)
        or URL. One undo step."""
        return invoke(sources().set, source, name=name, header=header, delimiter=delimiter, encoding=encoding,
                      decimal=decimal, reload=reload, records_path=records_path, poll_seconds=poll_seconds,
                      files_folder=files_folder,
                      path=path, url=url, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_data_source_remove(source: str, operation_id: str | None = None) -> dict:
        """Remove a Data Source (one undo step); readers lists objects whose links now read nothing."""
        return invoke(sources().remove, source, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_data_source_reload(source: str, text: str | None = None, operation_id: str | None = None) -> dict:
        """Reload a Data Source from its file or address, or from text. Not an undo step and does not mark the
        document modified; changed is false when the data is the same. Links by key follow re-sorted rows. A
        failed download keeps the data (status offline, or the private-sheet message)."""
        return invoke(sources().reload, source, text=text, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_link_data(addresses: list[dict], source: str, expected: dict, column: str | None = None,
                        column_position: int | None = None, row_by: str = "index", row: float = 0,
                        key_column: str | None = None, key: str | None = None, path: str | None = None,
                        interpolate: bool = False, factorize: bool = False, remap: bool = False, rows: str = "same",
                        operation_id: str | None = None) -> dict:
        """Link to Data Source: each {target, property} address reads one cell of source (id or name) in column.
        row_by index uses row (0 = first data row); row_by key uses the row whose key_column cell is key;
        row_by path reads the single value at path of a JSON source (vecto_data_source_values), without a column.
        Number, Integer, a Vec2D component, Boolean, a choice, Color, String, Text Content (text.content) or
        an image's Image Source (image.source: the cell names a file) can be
        linked. rows=one_per_object gives each object the next row in Object Manager order. rows=per_clone (Fixed
        Row off) adds a Data Source Field so each clone reads its own row from row on: Text Content and other
        Field targets through the object's own Fields list, a clone's position, rotation, scale or opacity through
        a new Plain Effector on the nearest Cloner. remap adds a Curve Map (Number targets). One undo step; returns
        the created link graph IDs (none for per_clone)."""
        return invoke(attached().document.graphs.link_data, addresses, source, column=column,
                      column_position=column_position, row_by=row_by, row=row, key_column=key_column, key=key,
                      path=path, interpolate=interpolate, factorize=factorize, remap=remap, rows=rows, expected=expected,
                      operation_id=operation_id)
