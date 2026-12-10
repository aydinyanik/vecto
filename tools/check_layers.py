#!/usr/bin/env python3
"""Reject includes from a library layer into a higher layer (architecture plan step 32).

Layers, lowest first, are the sections of cmake/layer_headers.txt. A compiled source
belongs to the layer of the library that builds it: CMake writes that membership to
<build>/layers/sources.txt, with the sources of every other target as the top layer.
Headers, fragments and sources this build does not compile (other platforms and
options) are listed in cmake/layer_headers.txt, by exact path or by a directory prefix
ending in '/'; exact paths win over prefixes, longer prefixes over shorter ones. The last layer is the top: its files may
include anything and are not checked.

Each file owned by a lower layer may include only files of its own or a lower layer.
Includes resolve like the compiler's: next to the includer for quoted names, then in
include/, src/ and the project include directories of the layer libraries (exported
with the membership). An include that names a project file nobody owns, a "vecto/..."
or relative path that does not resolve, or a computed (macro) include is an error too,
so a new header cannot slip in unclassified. Every #include directive counts, including
ones in inactive platform branches; comments and continued lines are handled.
"""

import argparse
import os
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MANIFEST = ROOT / "cmake" / "layer_headers.txt"
PROJECT_ROOTS = ("include", "src", "runtime/solver")
CODE_SUFFIXES = (".h", ".hh", ".hpp", ".hxx", ".inc", ".inl", ".ipp", ".tpp", ".def",
                 ".c", ".cc", ".cpp", ".cxx")
COMPILED_SUFFIXES = (".c", ".cc", ".cpp", ".cxx")
# Comments and string literals, so a commented-out include is ignored and a "/*" inside
# a string does not hide the lines after it.
COMMENT_OR_STRING = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|/\*.*?\*/|//[^\n]*', re.S)
DIRECTIVE = re.compile(r"^[ \t]*#[ \t]*include(?![A-Za-z0-9_])(.*)$", re.M)
HEADER_NAME = re.compile(r'\s*([<"])([^>"]+)[>"]')


def includes(text):
    """(kind, name) per #include; kind is None for a computed include."""
    text = re.sub(r"\\\r?\n", "", text)
    text = COMMENT_OR_STRING.sub(lambda m: m.group(0) if m.group(0)[0] in "\"'" else " ", text)
    for rest in DIRECTIVE.findall(text):
        match = HEADER_NAME.match(rest)
        yield (match.group(1), match.group(2)) if match else (None, rest.strip())


def read_manifest(path):
    layers, exact, prefixes = [], {}, {}
    current = None
    for number, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        if line.startswith("[") and line.endswith("]"):
            current = line[1:-1]
            if current in layers:
                raise SystemExit(f"{path}:{number}: layer [{current}] repeats")
            layers.append(current)
            continue
        if current is None:
            raise SystemExit(f"{path}:{number}: entry before the first [layer]")
        table = prefixes if line.endswith("/") else exact
        if line in table:
            raise SystemExit(f"{path}:{number}: {line} is listed twice")
        table[line] = current
    return layers, exact, prefixes


def project_path(root, name):
    """Root-relative path of a file or directory under include/ or src/, else None."""
    path = Path(os.path.normpath(root / name))
    try:
        key = path.resolve().relative_to(root.resolve()).as_posix()
    except ValueError:
        return None  # SDK or build directory
    return key if key.startswith(tuple(f"{base}/" for base in PROJECT_ROOTS)) else None


def read_sources(path, layers, root):
    """Library membership by layer, and the project include directories of those
    libraries (the "include" line)."""
    owner, directories = {}, []
    for number, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not raw.strip():
            continue
        layer, _, entries = raw.partition(":")
        entries = [entry for entry in entries.split(";") if entry]
        if layer == "include":
            directories += [key for entry in entries if (key := project_path(root, entry))]
            continue
        if layer not in layers:
            raise SystemExit(f"{path}:{number}: unknown layer {layer}")
        for source in entries:
            key = project_path(root, source)
            if key is None:
                continue  # generated in the build directory
            if layer == layers[-1] and key in owner:
                continue  # also built into a layer library, which owns it
            if key in owner and owner[key] != layer:
                raise SystemExit(f"{key} is built by both {owner[key]} and {layer}")
            owner[key] = layer
    return owner, directories


class Layers:
    def __init__(self, root, manifest, sources):
        self.root = root
        self.names, self.exact, self.prefixes = read_manifest(manifest)
        self.rank = {name: index for index, name in enumerate(self.names)}
        self.sources, directories = read_sources(sources, self.names, root)
        self.search = list(PROJECT_ROOTS) + [d for d in directories if d not in PROJECT_ROOTS]
        self.ordered_prefixes = sorted(self.prefixes, key=len, reverse=True)

    def layer(self, path):
        if path in self.sources:
            return self.sources[path]
        if path in self.exact:
            return self.exact[path]
        for prefix in self.ordered_prefixes:
            if path.startswith(prefix):
                return self.prefixes[prefix]
        return None

    def resolve(self, includer, kind, name):
        candidates = [(self.root / includer).parent / name] if kind == '"' else []
        candidates += [self.root / base / name for base in self.search]
        for candidate in candidates:
            if candidate.is_file():
                return project_path(self.root, candidate)
        return None


def project_files(root):
    for base in PROJECT_ROOTS:
        for path in (root / base).rglob("*"):
            if path.suffix in CODE_SUFFIXES and path.is_file():
                yield path.relative_to(root).as_posix()


def check(root, manifest, sources):
    layers = Layers(root, manifest, sources)
    top = layers.names[-1]
    manifest_name = manifest.relative_to(root).as_posix() if manifest.is_relative_to(root) else manifest
    errors = []
    pending = sorted(project_files(root))
    seen = set(pending)
    while pending:
        path = pending.pop()
        layer = layers.layer(path)
        if layer is None:
            errors.append(f"{path}: no layer; list it in {manifest_name}")
            continue
        if layer == top:
            continue
        text = (root / path).read_text(encoding="utf-8", errors="replace")
        for kind, name in includes(text):
            if kind is None:
                errors.append(f"{path}: computed #include {name} is not supported")
                continue
            target = layers.resolve(path, kind, name)
            if target is None:
                if name.startswith("vecto/") or name.startswith("."):
                    errors.append(f"{path}: #include {name} does not resolve")
                continue
            if target not in seen:  # a project file of any suffix is checked too
                seen.add(target)
                pending.append(target)
            target_layer = layers.layer(target)
            if target_layer is None:
                errors.append(f"{path}: includes {target}, which has no layer")
            elif layers.rank[target_layer] > layers.rank[layer]:
                errors.append(f"{path} ({layer}) includes {target} ({target_layer})")
    return sorted(set(errors))


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--sources", required=True, type=Path,
                        help="layers/sources.txt from a configured build directory")
    parser.add_argument("--manifest", type=Path, default=MANIFEST)
    parser.add_argument("--stamp", type=Path, help="file to touch when the check passes")
    args = parser.parse_args()
    errors = check(ROOT, args.manifest.resolve(), args.sources)
    if errors:
        for error in errors:
            print(error, file=sys.stderr)
        print(f"Layer check failed: {len(errors)} upward or unclassified includes", file=sys.stderr)
        return 1
    if args.stamp:
        args.stamp.parent.mkdir(parents=True, exist_ok=True)
        args.stamp.touch()
    print("Layer check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
