#!/usr/bin/env python3
"""Build Vecto's relocatable, offline manual from production property metadata."""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import venv
from xml.etree.ElementTree import Element, SubElement, ElementTree
from content import generate, toml

ROOT = Path(__file__).resolve().parents[2]
ENV = ROOT / "out/help-venv"
PYTHON = ENV / ("Scripts/python.exe" if os.name == "nt" else "bin/python")


def setup() -> None:
    if importlib.util.find_spec("ensurepip") is not None:
        venv.EnvBuilder(with_pip=True).create(ENV)
    elif not PYTHON.exists():
        raise RuntimeError("Python venv/ensurepip is required (on Debian/Ubuntu: install python3-venv).")
    subprocess.run([str(PYTHON), "-m", "pip", "install", "--disable-pip-version-check",
                    "-r", str(Path(__file__).with_name("requirements.txt"))], check=True)


def build(args: argparse.Namespace) -> None:
    if not PYTHON.exists():
        raise RuntimeError("Help tools are missing. Run: python tools/help/build.py --setup")
    output = args.output.resolve()
    work = output.parent / "help-work"
    docs = work / "docs"
    site = work / "site"
    if docs.exists():
        shutil.rmtree(docs)
    shutil.copytree(ROOT / "docs/help", docs, ignore=shutil.ignore_patterns("zensical.toml", "content"))
    catalog_path = work / "properties.json"
    env = os.environ.copy()
    if args.qt_bin:
        env["PATH"] = str(args.qt_bin) + os.pathsep + env.get("PATH", "")
    subprocess.run([str(args.catalog.resolve()), str(catalog_path)], check=True, env=env)
    catalog = json.loads(catalog_path.read_text(encoding="utf-8"))
    demo_dir = work / "demos"
    wordmark = ROOT / "assets/app/brand/vecto-wordmark.svg"
    demos = []
    if args.demos:
        digest = hashlib.sha256()
        for file in (args.demos, wordmark):
            part = hashlib.sha256()
            with file.open("rb") as stream:
                for block in iter(lambda: stream.read(1024 * 1024), b""):
                    part.update(block)
            digest.update(part.digest())
        signature = digest.hexdigest()
        stamp = demo_dir / "signature.txt"
        if not stamp.exists() or stamp.read_text() != signature:
            subprocess.run([str(args.demos.resolve()), str(demo_dir), str(wordmark)], check=True, env=env)
            stamp.write_text(signature)
        demos = json.loads((demo_dir / "manifest.json").read_text(encoding="utf-8"))
    index, descriptions, navigation = generate(catalog, docs, demos)
    shutil.copytree(work / "previews", docs / "assets/previews")
    shutil.copyfile(wordmark, docs / "assets/vecto-wordmark.svg")
    assets = docs / "assets/demos"
    assets.mkdir(parents=True)
    for demo in demos:
        for suffix in (".js", "-original.svg", "-45.svg"):
            filename = demo["id"] + suffix
            shutil.copyfile(demo_dir / filename, assets / filename)
    shutil.copyfile(args.player, docs / "assets/demos/lottie_svg.min.js")
    shutil.copyfile(ROOT / "licenses/lottie-web-LICENSE.txt", docs / "assets/demos/lottie-web-LICENSE.txt")
    # Retain the license of the shipped theme/assets, not just the build tool.
    license_script = (
        "import importlib.metadata,pathlib,sys; d=importlib.metadata.distribution('zensical'); "
        "p=next(p for p in d.files if p.name=='LICENSE'); "
        "pathlib.Path(sys.argv[1]).write_bytes(d.locate_file(p).read_bytes())")
    subprocess.run([str(PYTHON), "-c", license_script, str(docs / "zensical-LICENSE.txt")], check=True)
    config = (ROOT / "docs/help/zensical.toml").read_text(encoding="utf-8")
    config = config.replace("[project]\n", '[project]\ndocs_dir = "docs"\nsite_dir = "site"\nnav = '
                            + toml(navigation) + '\n', 1)
    (work / "zensical.toml").write_text(config, encoding="utf-8")
    subprocess.run([str(PYTHON), "-m", "zensical", "build", "--clean"], cwd=work, check=True)
    # A file:// bundle has no HTTP 404 route. Zensical's server-only error page
    # deliberately uses root-relative assets, so it is not part of this bundle.
    (site / "404.html").unlink(missing_ok=True)
    # Ship the SDK beside the manual; both open directly with file://.
    subprocess.run([str(PYTHON), "-m", "mkdocs", "build", "--strict",
                    "-f", str(ROOT / "docs/sdk/mkdocs.yml"),
                    "--site-dir", str(site / "sdk")], check=True)
    # Instant navigation remaps this reserved origin to the current host/base path.
    # Keep the bundle relocatable without baking a deployment URL into every page.
    sitemap = Element("urlset", xmlns="http://www.sitemaps.org/schemas/sitemap/0.9")
    for path in [""] + sorted(file.relative_to(site).as_posix() for file in site.rglob("*.html")):
        SubElement(SubElement(sitemap, "url"), "loc").text = "https://vecto.invalid/" + path
    ElementTree(sitemap).write(site / "sitemap.xml", encoding="utf-8", xml_declaration=True)
    (site / "attribute-index.json").write_text(json.dumps(index, indent=2) + "\n", encoding="utf-8")
    (site / "attribute-tooltips.json").write_text(json.dumps(descriptions, indent=2) + "\n", encoding="utf-8")
    (site / "modifier-demos.json").write_text(json.dumps(demos, indent=2) + "\n", encoding="utf-8")
    subprocess.run([sys.executable, str(Path(__file__).with_name("check.py")), str(site)]
                   + ([] if args.demos else ["--no-demos"]), check=True)
    if output.exists():
        shutil.rmtree(output)
    shutil.move(str(site), str(output))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--setup", action="store_true", help="Provision pinned build-time dependencies")
    parser.add_argument("--catalog", type=Path, help="Compiled vecto-help-catalog executable")
    parser.add_argument("--output", type=Path, help="Destination help directory")
    parser.add_argument("--qt-bin", type=Path, help="Runtime directory for the catalog's Qt library")
    parser.add_argument("--demos", type=Path, help="Compiled modifier example exporter (optional until release)")
    parser.add_argument("--player", type=Path, help="Hash-pinned local lottie-web SVG player")
    args = parser.parse_args()
    try:
        if args.setup:
            setup()
        else:
            if not args.catalog or not args.output or not args.player:
                parser.error("--catalog, --output and --player are required to build")
            build(args)
    except (OSError, ValueError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f"ERROR: help: {error}", file=sys.stderr)
        return 1
    print("OK: Vecto help tools ready" if args.setup else "OK: Vecto offline help generated and checked")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
