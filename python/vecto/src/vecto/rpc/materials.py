"""Document Materials and their assignment tags."""


class Materials:
    def __init__(self, connection):
        self.connection = connection

    def describe(self, materials: list[str] | None = None, *, owners: list[str] | None = None):
        """Authored Materials and tags; surface=null means All Slots. Bounded to 512 per collection."""
        return self.connection.call("material_describe", {"materials": materials or [], "owners": owners or []})

    def edit(self, kind: str, targets=None, *, material=None, surface=None, name=None, output_size=None,
             preview_size=None, expected=None, **options):
        """Atomic Material lifecycle or assignment command; Surface is null for All Slots."""
        params = {"kind": kind, "targets": list(targets or []), "material": material, "surface": surface,
                  "expected": expected if expected is not None else self.connection.call("document")["state"]}
        if name is not None:
            params["name"] = name
        if output_size is not None:
            params["output_size"] = output_size
        if preview_size is not None:
            params["preview_size"] = preview_size
        return self.connection.mutate("material_edit", params, **options)

    def set_output_size(self, materials: list[str], output_size: int, **options):
        """Output Size of Material objects (MAT-013): 256, 512, 1024, 2048, 4096 or 8192; one undo step."""
        return self.edit("output_size", materials, output_size=output_size, **options)

    def set_preview_size(self, materials: list[str], preview_size: int, **options):
        """Preview Size of Material objects (MAT-013): 1024, 2048 or 4096, or 0 for the Output Size. The canvas,
        the 3D Preview and material tags draw at most this size; rendered files keep Output Size. One undo step."""
        return self.edit("preview_size", materials, preview_size=preview_size, **options)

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
