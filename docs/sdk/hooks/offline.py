"""Keep the generated SDK site usable from file://, including search."""
import json
from pathlib import Path
from urllib.parse import unquote, urlsplit, urlunsplit

from bs4 import BeautifulSoup


def file_url(value, directory):
    url = urlsplit(value)
    if url.scheme or url.netloc or not url.path:
        return value
    if (directory / unquote(url.path) / "index.html").is_file():
        return urlunsplit(url._replace(path=url.path.rstrip("/") + "/index.html"))
    return value


def on_post_build(config):
    site = Path(config.site_dir)
    # The server-only error page has root-relative asset URLs.
    (site / "404.html").unlink(missing_ok=True)
    for path in site.rglob("*.html"):
        soup = BeautifulSoup(path.read_text(encoding="utf-8"), "html.parser")
        for element in soup.select("a[href], form[action]"):
            attribute = "href" if element.name == "a" else "action"
            element[attribute] = file_url(element[attribute], path.parent)
        path.write_text(str(soup), encoding="utf-8")
    search = site / "search"
    data = json.loads((search / "search_index.json").read_text(encoding="utf-8"))
    for document in data["docs"]:
        location = document["location"]
        if not urlsplit(location).path:
            location = "index.html" + location
        document["location"] = file_url(location, site)
    (search / "offline-index.js").write_text(
        "window.vectoSdkSearch = " + json.dumps(data["docs"]) + ";\n", encoding="utf-8")
    (search / "main.js").write_text(
        (Path(config.docs_dir) / "assets/offline-search.js").read_text(encoding="utf-8"),
        encoding="utf-8")
