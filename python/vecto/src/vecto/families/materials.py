"""Edit shared document Material resources through the native property commands."""
from ..errors import Refused
from ..records import Record


class Material(Record):
    """A shared document Material; edits use the inspector property path and native undo."""

    def refresh(self):
        return self.node.materials[self.id]

    def set(self, values: dict | None = None, /, **named):
        """Edit Surface values (the Surface Output's inputs: ``base_color``, ``roughness``, ``alpha_mode`` ...),
        one step each, following active tracks and Auto Key like the Surface tab."""
        surface = self.surface
        for key, value in {**(values or {}), **named}.items():
            surface = surface.set(key if key.startswith("shader.") else "shader." + key, value)
        return self.refresh()

    def rename(self, name: str):
        """Rename this shared Material in one undo step."""
        self.node.materials.rename(self.id, name)
        return self.refresh()

    @property
    def document(self):
        return self.node

    @property
    def graph(self):
        """The Material graph (docs/features/shader-graph.md 12): a ``Graph`` owned by this Material, edited
        with the ordinary graph methods. Every Material has one; an imported Material's is built from its file."""
        from ..graph import Graph
        described = self.node.session.call(self.node.session.rpc.document.graphs.describe, targets=[self.id])
        graphs = described["targets"][0]["graphs"] if described.get("targets") else []
        if not graphs:
            raise Refused("not_applicable", f"Material {self.id} has no graph")
        return Graph(self, graphs[0])

    @property
    def surface(self):
        """The graph's Surface Output node; its unconnected inputs are the Material's Surface values."""
        for node in self.graph.nodes:
            if node.data.get("kind") == "shader_output":
                return node
        raise Refused("not_found", f"Material {self.id} has no Surface Output")

    def properties(self, names=None, *, frame=None):
        """Describe the Material's own properties (its name); Surface values are the Surface Output's parameters."""
        addresses = None if names is None else [name if name.startswith("surface_material.") else "surface_material." + name for name in names]
        return self.node.session.call(self.node.session.rpc.document.properties.describe, [self.id], properties=addresses, frame=frame)

class Materials:
    def __init__(self, document):
        self.document = document

    def describe(self, ids=None, *, owners=None):
        return self.document.session.call(self.document.session.rpc.document.materials.describe, ids, owners=owners)

    def __iter__(self):
        return iter(Material(self.document, item) for item in self.describe()["materials"])

    def __getitem__(self, id: str) -> Material:
        items = self.describe([id])["materials"]
        if not items:
            raise Refused("not_found", "Material does not exist")
        return Material(self.document, items[0])

    def edit(self, kind: str, targets=None, **options):
        """Apply one native command and refresh the session state."""
        return self.document.session.mutate(self.document.session.rpc.document.materials.edit, kind, targets, **options)

    def create(self, name: str = "Material", **options):
        """Create through the desktop command path."""
        return self.edit("create", name=name, **options)

    def duplicate(self, material: str, **options):
        """Duplicate through the desktop command path."""
        return self.edit("duplicate", [material], **options)

    def rename(self, material: str, name: str, **options):
        """Rename through the desktop command path."""
        return self.edit("rename", [material], name=name, **options)

    def delete(self, materials: list[str], **options):
        """Delete through the desktop command path."""
        return self.edit("delete", materials, **options)

    def delete_unused(self, **options):
        """Delete unused through the desktop command path."""
        return self.edit("delete_unused", **options)

    def reset_imported(self, materials: list[str], **options):
        """Reset imported through the desktop command path."""
        return self.edit("reset_imported", materials, **options)

    def add_tag(self, owners: list[str], material: str | None = None, surface: dict | None = None, **options):
        """Add tag through the desktop command path. `material` is a document Material or a Material
        object (kind `material`), whose channels then show live on the mesh."""
        return self.edit("assign", owners, material=material, surface=surface, **options)

    def remove_tags(self, tags: list[str], **options):
        """Remove tags through the desktop command path."""
        return self.edit("remove_tags", tags, **options)

    def relink(self, tags: list[str], material: str | None, **options):
        """Relink through the desktop command path; `material` may be a Material object."""
        return self.edit("relink", tags, material=material, **options)

    def set_surface(self, tags: list[str], surface: dict | None, **options):
        """Set surface through the desktop command path."""
        return self.edit("surface", tags, surface=surface, **options)

    def make_unique(self, tag: str, **options):
        """Make unique through the desktop command path."""
        return self.edit("make_unique", [tag], **options)

    def restore_imported_assignments(self, reference: str, **options):
        """Restore imported assignments through the desktop command path."""
        return self.edit("restore_imported", [reference], **options)

    def select_users(self, materials: list[str], **options):
        """Select users through the desktop command path."""
        return self.edit("select_users", materials, **options)
