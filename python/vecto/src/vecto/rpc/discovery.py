"""Read per-launch records from the current user's private discovery directory."""
from dataclasses import dataclass, field
import json
import os
from pathlib import Path
import stat
import sys


@dataclass(frozen=True)
class Instance:
    id: str
    endpoint: str
    pid: int
    protocol: int
    credential: str = field(repr=False)


def discovery_directory() -> Path:
    if os.name == "nt":
        return Path(os.environ["LOCALAPPDATA"]) / "vecto" / "automation"
    base = Path.home() / ("Library/Caches" if sys.platform == "darwin" else ".cache")
    return base / "vecto" / "automation"


def _discovery_directories() -> list[Path]:
    """The normal directory and, on Windows, the private one of each installed Microsoft Store package:
    Windows redirects a packaged app's new AppData folders there."""
    directories = [discovery_directory()]
    if os.name == "nt":
        packages = Path(os.environ["LOCALAPPDATA"]) / "Packages"
        directories += sorted(packages.glob("*Vecto*/LocalCache/Local/vecto/automation"))
    return directories


def _windows_process_alive(pid: int, written: float | None) -> bool:
    """True while ``pid`` runs and, when ``written`` (the record's write time, Unix seconds) is given, the
    process started before the record was written: a later process reusing the PID is not the launch."""
    import ctypes
    from ctypes import wintypes

    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenProcess.restype = wintypes.HANDLE
    kernel32.OpenProcess.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
    kernel32.GetExitCodeProcess.argtypes = (wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD))
    kernel32.GetProcessTimes.argtypes = (wintypes.HANDLE,) + (ctypes.POINTER(wintypes.FILETIME),) * 4
    kernel32.CloseHandle.argtypes = (wintypes.HANDLE,)
    process_query_limited_information = 0x1000
    still_active = 259
    error_access_denied = 5
    handle = kernel32.OpenProcess(process_query_limited_information, False, pid)
    if not handle:
        # Access denied means the process exists under another account; any other error means it is gone.
        return ctypes.get_last_error() == error_access_denied
    try:
        code = wintypes.DWORD()
        if kernel32.GetExitCodeProcess(handle, ctypes.byref(code)) and code.value != still_active:
            return False
        if written is None:
            return True
        times = [wintypes.FILETIME() for _ in range(4)]
        if not kernel32.GetProcessTimes(handle, *(ctypes.byref(t) for t in times)):
            return True
        ticks = (times[0].dwHighDateTime << 32) | times[0].dwLowDateTime
        started = ticks / 10_000_000 - 11_644_473_600  # FILETIME (100 ns since 1601) to Unix seconds.
        return started <= written + 1.0
    finally:
        kernel32.CloseHandle(handle)


def _process_alive(pid: int, written: float | None = None) -> bool:
    if os.name == "nt":
        return _windows_process_alive(pid, written)
    try:
        os.kill(pid, 0)  # Signal 0 only tests that the process exists.
    except ProcessLookupError:
        return False
    except PermissionError:
        return True
    return True


def instances() -> list[Instance]:
    """List advertised instances whose process still exists; records of ended launches stay on disk but are
    skipped. A connect handshake still determines whether each listed one is live."""
    return [instance for directory in _discovery_directories() for instance in _instances_in(directory)]


def _instances_in(directory: Path) -> list[Instance]:
    try:
        info = directory.lstat()
    except FileNotFoundError:
        return []
    if not stat.S_ISDIR(info.st_mode):
        raise PermissionError("Discovery directory must not be a symbolic link")
    if os.name != "nt" and (info.st_uid != os.getuid() or info.st_mode & 0o077):
        raise PermissionError("Discovery directory is not private to this user")
    result = []
    for path in sorted(directory.glob("*.json")):
        try:
            fd = os.open(path, os.O_RDONLY | getattr(os, "O_NOFOLLOW", 0))
            with os.fdopen(fd, "rb") as stream:
                info = os.fstat(stream.fileno())
                if not stat.S_ISREG(info.st_mode) or info.st_size > 4096:
                    continue
                if os.name != "nt" and (info.st_uid != os.getuid() or info.st_mode & 0o077):
                    continue
                data = json.loads(stream.read(4097))
            if data["instance"] != path.stem or data["protocol"] != 1:
                continue
            if not _process_alive(int(data["pid"]), info.st_mtime):
                continue
            result.append(Instance(data["instance"], data["endpoint"], int(data["pid"]), 1, data["credential"]))
        except (OSError, ValueError, KeyError, TypeError):
            continue  # A desktop may replace/remove its record during discovery.
    return result
