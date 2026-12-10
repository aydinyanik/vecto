"""Check the generated SDK class reference layout and every local page/fragment link without a desktop."""
import ast
import json
import os
from pathlib import Path
import subprocess
import sys
from urllib.parse import unquote, urlsplit

from bs4 import BeautifulSoup

ROOT = Path(__file__).resolve().parents[2]
SITE = ROOT / "out/sdk-help"
CLASS_SECTIONS = ["Attributes list", "Method list", "Detailed help", "Method list detailed"]
LEAF_SECTIONS = CLASS_SECTIONS


def headings(content):
    return [h.get_text(" ", strip=True).replace("¶", "").strip() for h in content.find_all("h2")]


def check():
    pages = {path.resolve(): BeautifulSoup(path.read_text(encoding="utf-8"), "html.parser")
             for path in SITE.rglob("*.html")}
    assert pages, "No generated documentation found; build it first."
    sections = json.loads((SITE / "reference/sections.json").read_text(encoding="utf-8"))
    ids = {path: {tag["id"] for tag in soup.find_all(id=True)} for path, soup in pages.items()}
    classes = {url: (SITE / url / "index.html").resolve() for urls in sections.values() for url in urls}
    assert not any(url.rstrip("/").split("/")[-1].startswith("_") for url in classes), "Private class exposed"
    for url, path in classes.items():
        assert path in pages, f"Missing class page {url}"
        soup = pages[path]
        content = soup.select_one('[role="main"]')
        found = headings(content)
        if url.startswith("reference/catalog/"):
            assert found == LEAF_SECTIONS, f"Leaf sections {url}: {found}"
            assert content.select_one("#properties ~ table code"), f"Missing property table in {url}"
            inherited = content.find(id="method-list-detailed").find_next("p")
            assert inherited.select_one("a[href]"), f"Unlinked inherited members in {url}"
            for heading_id in ("attributes-list", "method-list"):
                table = content.find(id=heading_id).find_next_sibling("table")
                assert table is not None, f"Missing summary table in {url}"
                for row in table.select("tbody tr"):
                    assert row.select_one('td a[href^="#"]'), f"Unlinked summary in {url}"
        else:
            assert found == CLASS_SECTIONS, f"Incorrect section order in {url}: {found}"
            for heading_id in ("attributes-list", "method-list"):
                table = content.find(id=heading_id).find_next_sibling()
                if table is not None and table.name == "table":
                    for row in table.select("tbody tr"):
                        assert row.select_one('td a[href^="#"]'), f"Unlinked summary in {url}"
        assert soup.select_one('.sdk-sidebar [aria-current="page"]'), f"Missing sidebar class in {url}"
        assert content.select_one('.sdk-inheritance [aria-current="page"]'), f"Missing inheritance in {url}"
        assert not any(a.get_text(strip=True).startswith("_") for a in soup.select('.sdk-tree a')), f"Private base in {url}"
        assert content.select_one("pre code"), f"Missing example in {url}"
    checked_links = 0
    for path, soup in pages.items():
        for link in soup.select("a[href]"):
            href = urlsplit(link["href"])
            if href.scheme or href.netloc or link["href"].startswith("/"):
                continue
            target = (path.parent / unquote(href.path)).resolve() if href.path else path
            if target.is_dir():
                raise AssertionError(f"Directory link needs index.html for offline use: {path}: {link['href']}")
            assert target.exists(), f"Broken link in {path}: {link['href']}"
            if href.fragment and target in ids:
                assert unquote(href.fragment) in ids[target], f"Broken fragment in {path}: {link['href']}"
            checked_links += 1

    def page(url):
        return pages[(SITE / url / "index.html").resolve()]

    # Nested catalog groups must expose their class links, not dead-end section labels.
    navigation_page = page("reference/FieldOwner")
    navigation_links = {
        (SITE / "reference/FieldOwner" / unquote(urlsplit(a["href"]).path)).resolve()
        for a in navigation_page.select('.wy-menu-vertical a[href]')
    }
    for url in classes:
        if url != "reference/FieldOwner/":
            assert (SITE / url / "index.html").resolve() in navigation_links, f"Class missing from sidebar: {url}"

    # The requested hierarchy: leaf -> family -> Node, inherited members linked to their defining class.
    field = page("reference/Field")
    assert field.find(id="attribute-profiles"), "Private helper's public properties lost"
    assert field.find(id="vecto.families.field.Field.set_profile"), "Private helper's public method lost"
    rectangle = page("reference/catalog/Rectangle")
    assert rectangle.select_one('.sdk-inheritance a[href="../../Primitive/index.html"]'), "Rectangle lacks its family base"
    assert rectangle.select_one('.sdk-inheritance a[href="../../Node/index.html"]'), "Rectangle lacks Node in its chain"
    assert rectangle.select_one('a[href^="../../Node/index.html#vecto.node.Node.key"]'), "Rectangle lacks inherited Node.key"
    assert "primitive.width" in rectangle.get_text(), "Rectangle lacks its catalog properties"
    cloner = page("reference/catalog/Cloner")
    assert cloner.find(id="enum-Distribution"), "Cloner lacks its Distribution choices"
    primitive = page("reference/Primitive")
    assert primitive.select_one('.sdk-inheritance a[href="../catalog/Rectangle/index.html"]'), "Primitive lacks its subclasses"
    outcome = page("reference/rpc/OutcomeUnknown")
    assert outcome.select_one('.sdk-inheritance a[href="../VectoError/index.html"]'), "Missing base-class link"
    stale = page("reference/StaleState")
    assert stale.select_one('.sdk-inheritance a[href="../rpc/VectoError/index.html"]'), "StaleState lacks VectoError"
    assert page("reference/Layer3D").find(id="catalog-properties"), "Layer3D lacks its merged catalog properties"
    tutorial = page("first-script")
    assert tutorial.select_one('a.sdk-symbol[href="../reference/Session/index.html"]'), "Unlinked class in prose"
    assert tutorial.select_one('code a.sdk-symbol[href="../reference/catalog/Rectangle/index.html"]'), "Unlinked catalog class"
    for example in sorted((ROOT / "docs/sdk/pages/examples").glob("*.py")):
        ast.parse(example.read_text(encoding="utf-8"))
        # Fresh process: generated classes must not be required before connect().
        environment = {**os.environ, "PYTHONPATH": str(ROOT / "python/vecto/src")}
        started = subprocess.run([sys.executable, str(example), "--help"], env=environment,
                                 capture_output=True, text=True, timeout=30)
        assert started.returncode == 0, f"Example cannot start before connecting: {example}\n{started.stderr}"
    counts = ", ".join(f"{section}: {len(urls)}" for section, urls in sections.items())
    print(f"Success: {len(classes)} class pages ({counts}); {checked_links} local links checked.")


if __name__ == "__main__":
    check()
