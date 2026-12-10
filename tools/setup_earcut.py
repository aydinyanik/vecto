"""Acquire/check the pinned standalone ISC triangulation header in the SDK cache."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import urllib.request

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--source-header", type=Path,
                        help="Import an existing source header after verifying its locked checksum")
    args = parser.parse_args()
    lock = json.loads((ROOT / "dependencies.lock.json").read_text())['mapbox_earcut']
    cache = Path(os.environ.get('VECTO_SDK_CACHE', ROOT.parent / '.vecto-sdk-cache')).resolve()
    header = (cache / lock['cache_include'] / 'earcut.h').resolve()
    if not header.is_relative_to(cache):
        raise RuntimeError('Header path escapes the SDK cache')
    if header.exists():
        payload = header.read_bytes()
    elif args.check:
        raise RuntimeError('Pinned earcut header is missing; run python tools/setup_earcut.py')
    elif args.source_header:
        payload = args.source_header.read_bytes()
    else:
        # This downloads only the standalone header, not Qt or a binary package.
        url = ('https://code.qt.io/cgit/qt/qtdoc.git/plain/'
               'examples/demos/osmbuildings/3rdparty/mapbox/earcut.h?h=v6.8.4')
        with urllib.request.urlopen(url, timeout=60) as response:
            payload = response.read(256 * 1024)
    if hashlib.sha256(payload).hexdigest() != lock['header_sha256']:
        raise RuntimeError('Earcut checksum differs from dependencies.lock.json; no file changed')
    if not header.exists():
        header.parent.mkdir(parents=True, exist_ok=True)
        temporary = header.with_suffix('.verified.tmp')
        temporary.write_bytes(payload)
        temporary.replace(header)
    print('Pinned ISC earcut header verified')


if __name__ == '__main__':
    main()
