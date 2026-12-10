# SDK documentation preview

This standalone MkDocs site uses the built-in Read the Docs theme. It does not
build or launch the C++ desktop. From the repository root:

```sh
python -m venv out/sdk-docs-venv
out/sdk-docs-venv/bin/python -m pip install -r docs/sdk/requirements.txt
out/sdk-docs-venv/bin/python -m mkdocs serve -f docs/sdk/mkdocs.yml
```

On Windows use `out/sdk-docs-venv/Scripts/python.exe` instead. Where the system
Python lacks `ensurepip`, create the venv with `--without-pip` and install with
another environment's pip: `<python> -m pip --python out/sdk-docs-venv/bin/python
install pip -r docs/sdk/requirements.txt`. For a static build:

```sh
python tools/quiet_tool.py --label "SDK documentation" -- out/sdk-docs-venv/bin/python -m mkdocs build --strict -f docs/sdk/mkdocs.yml
python tools/quiet_tool.py --label "SDK documentation links" -- out/sdk-docs-venv/bin/python docs/sdk/check_site.py
```

Output is under `out/sdk-help/`. Open `out/sdk-help/index.html` directly in a
browser: navigation and search work offline, without a documentation server.
The desktop Help homepage links to the SDK copy bundled under `help/sdk/`.
Only running scripts needs a live Vecto automation connection; reading the docs
does not. The shared Help build environment includes the SDK requirements;
refresh an existing environment with `python tools/help/build.py --setup`.

Class pages are virtual build inputs generated
by `hooks/reference.py`; do not hand-edit output. The class reference follows the
SDK's class tree (API-034): Session/Document/Artboard → Node → families → catalog
classes → Tags → values/records/errors/jobs → `vecto.rpc` (low level, its own
section). Each section lists its shared-base mixins separately.

- Hand-written classes come from `python/vecto/src/vecto` through Griffe;
  signatures and docstrings are rendered by mkdocstrings. Transport and Windows
  pipe implementation classes are excluded.
- Catalog classes (`vecto.Rectangle`, `vecto.Cloner`, …) come from the checked-in
  native catalog snapshot `python/vecto/src/vecto/catalog_snapshot.json`, turned
  into classes by the SDK's own `vecto.catalog.Catalog` (`hooks/object_catalog.py`).
  The same snapshot generates the IDE stubs; refresh both with
  `python tools/python_sdk_stubs.py` (ctest `vecto.python.sdk_stubs` fails while
  they are stale). A catalog type sharing its name with the hand-written class it
  extends (`Layer3D`, `LiveBoolean`) is merged onto that class page.

The shared class layout is: title, class path, inheritance, one-line summary,
attributes, methods, detailed help and usage example, method details. Catalog
class pages use the same summary-first layout, including inherited attributes and
methods. Detailed help contains a creation example, property addresses, types,
units, ranges, and `Choice` enums; method details link to the defining class's
signature and parameter reference. The inheritance tree shows the primary-base chain from
`object` with shared-base mixins inline, plus direct subclasses; the left sidebar
repeats it. Inherited attributes and methods link to the class that defines them.

The guide pages include the scripts in `pages/examples/` (`<!-- example: name -->`);
`tests/automation_sdk_docs_test.py` runs those scripts unchanged against a real
desktop and checks that its live catalog equals the snapshot. A final HTML pass
links class names in prose and code, including generated catalog classes.

Add editorial class explanations, examples and section order to
`hooks/class_help.py`; add method documentation to SDK docstrings. Missing method
explanations remain explicit.
