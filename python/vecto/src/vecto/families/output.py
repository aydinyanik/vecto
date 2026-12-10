"""Document printing through the shared desktop output path."""


class Printing:
    """Everyday print jobs. Settings are job state, not animated document properties."""

    def __init__(self, document):
        self.document = document

    @property
    def _rpc(self):
        return self.document.session.rpc.document.printing

    def describe(self) -> dict:
        return self.document.session.call(self._rpc.describe)

    def refresh(self) -> dict:
        return self.document.session.call(self._rpc.refresh)

    def prepare_preset(self, preset: str, artboards, **overrides) -> dict:
        """Prepare explicit artboards through a saved portable layout; never submit implicitly."""
        ids = [board.id if hasattr(board, "id") else str(board) for board in artboards]
        return self.document.session.call(self._rpc.prepare_preset, preset, ids, **overrides)

    def save_preset(self, job: str, name: str) -> dict:
        return self.document.session.call(self._rpc.save_preset, job, name)

    def rename_preset(self, name: str, new_name: str) -> dict:
        return self.document.session.call(self._rpc.rename_preset, name, new_name)

    def duplicate_preset(self, name: str, new_name: str) -> dict:
        return self.document.session.call(self._rpc.duplicate_preset, name, new_name)

    def delete_preset(self, name: str) -> dict:
        return self.document.session.call(self._rpc.delete_preset, name)

    def import_preset(self, path, *, name: str | None = None) -> dict:
        return self.document.session.call(self._rpc.import_preset, path, name=name)

    def export_preset(self, name: str, path) -> dict:
        return self.document.session.call(self._rpc.export_preset, name, path)

    def prepare(self, artboards, **settings) -> dict:
        """Capture explicit ordered Artboards or IDs; poll describe until ready.

        collate=False groups copies of each sheet; reverse_order=True reverses
        whole sheets without rearranging grid cells.
        """
        ids = [board.id if hasattr(board, "id") else str(board) for board in artboards]
        return self.document.session.call(self._rpc.prepare, ids, **settings)

    def preview(self, page: int = 0) -> dict:
        return self.document.session.call(self._rpc.preview, page)

    def prepare_test(self, job: str, page: int = 0) -> dict:
        """Stage one captured physical sheet and its paired back for explicit test output."""
        return self.document.session.call(self._rpc.prepare_test, job, page)

    def submit(self, job: str, *, accept_warnings: bool, path=None) -> dict:
        """Explicit output after reviewing captured findings. Never automatically retried."""
        return self.document.session.call(self._rpc.submit, job, accept_warnings=accept_warnings, path=path)

    def status(self, job: str) -> dict:
        return self.document.session.call(self._rpc.status, job)

    def report(self, job: str, path) -> dict:
        """Save the captured job report to a new absolute JSON filename."""
        return self.document.session.call(self._rpc.report, job, path)

    def reprint(self, job: str, *, accept_warnings: bool, path=None) -> dict:
        """Repeat the retained successful artifact with its original settings and copies."""
        return self.document.session.call(self._rpc.reprint, job, accept_warnings=accept_warnings, path=path)

    def cancel(self, job: str) -> dict:
        return self.document.session.call(self._rpc.cancel, job)
