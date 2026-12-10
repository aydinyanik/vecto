"""``Session``: one attached desktop with the automatic state guard."""
from . import rpc
from .errors import Refused, translate
from .rpc.client import VectoError


class Session:
    """One explicitly selected desktop launch.

    The session keeps the document state it last saw (``state``) and passes it as ``expected`` to every mutation.
    When the desktop changed in between (an edit, Undo, selection, artboard, playhead or Auto Key), the native guard
    refuses and the SDK raises ``StaleState``; it never retries a mutation. Successful mutations adopt the state of
    their receipt. Reads never adopt a newer state; call ``refresh()`` to accept the desktop's current one.
    """

    def __init__(self, connection: rpc.Connection):
        from .catalog import Catalog  # noqa: PLC0415 - catalog imports the node classes
        from .document import Document  # noqa: PLC0415
        self.rpc = connection
        self.state = None
        try:
            self.catalog = Catalog(self.read("catalog"))
            self.refresh()
            self.document = Document(self)
        except BaseException:
            connection.close()
            raise

    @property
    def instance(self) -> rpc.Instance:
        return self.rpc.instance

    def close(self):
        self.rpc.close()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def refresh(self) -> dict:
        """Adopt the desktop's current document state (after inspecting a ``StaleState``)."""
        self.state = self.read("document")["state"]
        return self.state

    def read(self, method: str, params: dict | None = None) -> dict:
        """A side-effect-free native request; refusals raise ``Refused``."""
        try:
            return self.rpc.call(method, params)
        except VectoError as error:
            raise translate(error) from None

    def call(self, operation, *args, **kwargs) -> dict:
        """A side-effect-free ``vecto.rpc`` describe; refusals raise ``Refused``."""
        try:
            return operation(*args, **kwargs)
        except VectoError as error:
            raise translate(error) from None

    def mutate(self, operation, *args, **kwargs) -> dict:
        """Run one ``vecto.rpc`` mutation with ``expected`` = the tracked state and adopt its receipt's state."""
        try:
            receipt = operation(*args, expected=self.state, **kwargs)
        except VectoError as error:
            raise translate(error) from None
        # Job submissions (previews) complete with committed false; refusals carry an error or a refused status.
        if "error" in receipt or receipt.get("status") in ("refused", "cancelled", "failed"):
            error = receipt.get("error") or {}
            raise Refused(error.get("code", receipt.get("status", "refused")),
                          error.get("message", "The desktop refused the operation"), receipt.get("refused"), receipt)
        if isinstance(receipt.get("state"), dict):
            self.state = receipt["state"]
        return receipt


    # Project tabs (API-002): the desktop's own File handlers, without prompts; each switches ``document``.
    @property
    def status(self) -> dict:
        """Path, name, dirty state, ``storage`` (``"single_file"``/``"folder"``, ``None`` while unsaved) and state token
        of the active document plus every open tab (``projects``)."""
        return self.read("document_status")

    @property
    def projects(self) -> list:
        """Open project tabs: ``id``, ``path``, ``name``, ``dirty``, ``active``, ``storage``."""
        return self.status["projects"]

    def backups(self, *, project: int | None = None, current_only: bool = False) -> list:
        """File > Restore from Backup's list, newest first: ``path``, ``document`` (the stored name), UTC ``time``,
        ``size`` and ``current`` (a backup of tab ``project``, default the active one; ``current_only`` keeps just
        those). Searches the backup folder and the Backups folders beside open and recent documents (up to 1024)."""
        return self.call(self.rpc.documents.backups, project=project, current_only=current_only)["backups"]

    def restore_backup(self, path):
        """File > Restore from Backup: open a backup ``path`` from ``backups()`` as a new unsaved project tab (never
        over the original document); returns its ``Document``. Other paths raise ``Refused`` (``not_found``)."""
        return self._switched(self.mutate(self.rpc.documents.restore_backup, path))

    def _switched(self, receipt: dict):
        from .document import Document  # noqa: PLC0415
        self.document = Document(self)
        return self.document

    def new_document(self):
        """File > New: a new active project tab; returns its ``Document``."""
        return self._switched(self.mutate(self.rpc.documents.new))

    def open(self, path):
        """File > Open an absolute project path as the active tab; returns its ``Document``."""
        return self._switched(self.mutate(self.rpc.documents.open, path))

    def activate(self, project: int):
        """Switch to the tab ``project`` (an ``id`` from ``projects``); returns its ``Document``."""
        return self._switched(self.mutate(self.rpc.documents.activate, project))

    def save(self) -> dict:
        return self.mutate(self.rpc.documents.save)

    def save_as(self, path, *, overwrite: bool = False, storage: str | None = None) -> dict:
        """File > Save As. ``storage="single_file"`` writes one .vecto; ``"folder"`` creates the new .vectoproject
        folder ``path`` holding Project.vecto and Paint/ (an existing folder refuses, ``file_exists``). Omitted, a new
        path is a single file and Save As over an existing folder project's Project.vecto keeps the folder form."""
        return self.mutate(self.rpc.documents.save_as, path, overwrite=overwrite, storage=storage)

    def close_document(self, *, unsaved: str = "refuse"):
        """Close the active tab (unsaved edits refuse unless ``unsaved`` is ``"save"`` or ``"discard"``); returns
        the ``Document`` that becomes active."""
        return self._switched(self.mutate(self.rpc.documents.close, unsaved=unsaved))

    # Operations and jobs.
    def operation(self, operation_id: str) -> dict:
        """The recorded outcome of a mutation by its operation ID (after ``OutcomeUnknown``)."""
        return self.read("operation", {"operation_id": operation_id})

    def cancel_operation(self, operation_id: str) -> dict:
        try:
            return self.rpc.operations.cancel(operation_id)
        except VectoError as error:
            raise translate(error) from None

    def job(self, job_id: str):
        """A ``Job`` handle for a known job ID."""
        from .jobs import Job  # noqa: PLC0415
        return Job(self, job_id)


def _connect_single(timeout: float) -> rpc.Connection:
    selected = None
    try:
        for launch in rpc.instances():
            try:
                connection = rpc.Connection(launch, timeout)
            except (FileNotFoundError, ConnectionRefusedError):
                continue  # A crashed desktop can leave its discovery record behind.
            if selected is not None:
                connection.close()
                raise VectoError("instance_ambiguous", "Multiple Vecto desktops are running. Close the extra "
                                 "desktops or pass an Instance from vecto.instances() or its launch ID to connect().")
            selected = connection
        if selected is None:
            raise VectoError("instance_unavailable", "No reachable Vecto desktop was found. Open Vecto and enable "
                             "Settings > Python & MCP, then try again.")
        return selected
    except BaseException:
        if selected is not None:
            selected.close()
        raise


def connect(instance: "rpc.Instance | str | None" = None, *, timeout: float = 5) -> Session:
    """Connect to the sole running desktop, or select an ``Instance`` from ``vecto.instances()`` or its ID.

    Without a selection, verifies advertised desktops with a read-only handshake, ignoring missing/refused endpoints.
    Zero reachable desktops raises ``VectoError`` with code ``instance_unavailable``; multiple desktops raises
    ``instance_ambiguous``. Open Vecto and enable Settings > Python & MCP, or explicitly select a launch.
    Other failures (including timeouts) propagate rather than silently choosing another desktop.
    Loads its type catalog, generating leaf classes such as ``vecto.Rectangle``.
    """
    if instance is None:
        return Session(_connect_single(timeout))
    instance_id = instance.id if isinstance(instance, rpc.Instance) else instance
    return Session(rpc.connect(instance_id, timeout=timeout))
