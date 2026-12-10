"""API-039 File > Restore from Backup tools, registered on the stdio server by ``register``."""


def register(server, attached, invoke, read, edit):
    @server.tool(annotations=read)
    def vecto_document_backups(project: int | None = None, current_only: bool = False,
                               limit: int | None = None) -> dict:
        """List what File > Restore from Backup lists, newest first: folders searched (the backup folder and the
        Backups folders beside open and recent documents) and backups (path, document, UTC time, size, current =
        a backup of the open tab project, default the active one). current_only keeps those; limit 1-1024."""
        return invoke(attached().documents.backups, project=project, current_only=current_only, limit=limit)

    @server.tool(annotations=edit)
    def vecto_document_restore_backup(path: str, expected: dict, operation_id: str | None = None) -> dict:
        """Open a backup path from vecto_document_backups as a new unsaved project tab (other tabs stay open; the
        backup and its original document are never written). Unlisted paths refuse with not_found."""
        return invoke(attached().documents.restore_backup, path, expected=expected, operation_id=operation_id)
