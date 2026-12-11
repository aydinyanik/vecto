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


def _process_alive(pid: int) -> bool:
    if os.name == "nt":
        return True  # Windows has no cheap existence probe; the connect handshake decides there.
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
            if not _process_alive(int(data["pid"])):
                continue
            result.append(Instance(data["instance"], data["endpoint"], int(data["pid"]), 1, data["credential"]))
        except (OSError, ValueError, KeyError, TypeError):
            continue  # A desktop may replace/remove its record during discovery.
    return result
