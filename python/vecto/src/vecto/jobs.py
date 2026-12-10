"""``Job``: a native background job (previews, exports, bakes, tracking runs, media/library preparation, OTIO) with
``wait()``, ``progress``, ``cancel()`` and ``result``."""
import time

from .errors import Refused, translate
from .rpc.client import VectoError

_DONE = ("completed", "failed", "cancelled")


class Job:
    """One desktop job. ``wait()`` blocks until it finishes: a preview returns its PNG ``Preview``; every other job
    returns its final native record (a commit receipt for jobs that edit the document, whose ``state`` the session
    adopts). A failed job raises ``Refused`` with the job's code; a cancelled one returns its record."""

    def __init__(self, session, job_id: str, *, preview: bool = False, receipt: dict | None = None, adopt=None):
        self.session, self.id, self.preview = session, job_id, preview
        self.receipt = receipt or {}  # the submission receipt
        self._adopt = adopt  # maps the final record to the caller's result (e.g. created nodes)
        self._result = None
        self._done = False

    def __repr__(self):
        return f"Job({self.id!r})"

    @property
    def status(self) -> dict:
        """The native job record (``status``: queued, running, completed, cancelled or failed)."""
        return self.session.read("job", {"job_id": self.id})

    @property
    def progress(self):
        return self.status.get("progress")

    def wait(self, timeout: float = 120, interval: float = 0.05):
        """Block until the job completes and return its result."""
        if self._done:
            return self._result
        if self.preview:
            try:
                self._result = self.session.rpc.jobs.result(self.id, timeout=timeout)
            except VectoError as error:
                raise translate(error) from None
        else:
            deadline = time.monotonic() + timeout
            while True:
                record = self.status
                if record.get("status") in _DONE:
                    break
                if time.monotonic() >= deadline:
                    raise TimeoutError(f"Job {self.id} is still {record.get('status')}; wait again or cancel()")
                time.sleep(interval)
            if record["status"] == "failed":
                error = record.get("error") or {}
                raise Refused(record.get("code") or error.get("code") or "job_failed",
                              record.get("message") or error.get("message") or f"Job {self.id} failed",
                              record.get("refused"), record)
            if isinstance(record.get("state"), dict):
                self.session.state = record["state"]  # the job's commit is the session's newest state
            self._result = self._adopt(record) if self._adopt and record["status"] == "completed" else record
        self._done = True
        return self._result

    @property
    def result(self):
        return self.wait()

    def cancel(self):
        try:
            return self.session.rpc.jobs.cancel(self.id)
        except VectoError as error:
            raise translate(error) from None


def submit(session, operation, *args, adopt=None, waits: bool = True, **kwargs) -> Job:
    """Submit one job-backed ``vecto.rpc`` operation under the state guard (``wait=False`` for operations whose
    ``waits`` on the job themselves); a dry run or an immediately final receipt comes back as a finished ``Job``."""
    if waits:
        kwargs["wait"] = False
    receipt = session.mutate(operation, *args, **kwargs)
    if "job_id" not in receipt:
        job = Job(session, "", receipt=receipt, adopt=adopt)
        job._result, job._done = (adopt(receipt) if adopt else receipt), True
        return job
    return Job(session, receipt["job_id"], receipt=receipt, adopt=adopt)


__all__ = ["Job", "submit"]
