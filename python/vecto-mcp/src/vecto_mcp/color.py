"""API-040 document color management tools, registered on the stdio server by ``register``."""
from typing import Literal


def register(server, attached, invoke, read, edit):
    def color():
        return attached().document.color

    @server.tool(annotations=read)
    def vecto_color_describe(targets: list[str] | None = None) -> dict:
        """The document's color settings: editing profile, working space, CMYK profile, saved proof setup (printer
        profile, intent, paper/ink simulation), Blend Mode Space, Compositing Precision (+ float_supported on this
        GPU), 3D Rendering Space, objects with their own General > Precision, the Precision of explicit targets
        (precision inherit/half/float and effective) and every accepted token (choices)."""
        return invoke(color().describe, targets)

    @server.tool(annotations=edit)
    def vecto_color_set_profile(profile: str, change: Literal["editing", "assign", "convert"], expected: dict,
                                operation_id: str | None = None) -> dict:
        """Document RGB profile (srgb, adobe-rgb-1998, display-p3). editing: new colors only (Edit > Document Color
        Profile). assign: keep every document color's RGB numbers and retag them (appearance may change). convert:
        change the numbers to keep appearance. Placed images keep their own profiles. One undo step."""
        return invoke(color().set_profile, profile, change=change, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_color_set_cmyk_profile(path: str | None, change: Literal["assign", "convert"], expected: dict,
                                     operation_id: str | None = None) -> dict:
        """Document CMYK profile from an absolute .icc/.icm path (needs A2B and B2A tables), or null for none.
        assign keeps ink numbers; convert re-derives inks to keep CMYK colors' appearance. One undo step."""
        return invoke(color().set_cmyk_profile, path, change=change, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_color_set_proof(expected: dict, profile: str | None = None, clear_profile: bool = False,
                              intent: Literal["perceptual", "relative_colorimetric", "saturation",
                                              "absolute_colorimetric"] | None = None,
                              simulate_paper: bool | None = None, simulate_ink: bool | None = None,
                              operation_id: str | None = None) -> dict:
        """Proof Setup saved with the document: printer profile (absolute ICC path; clear_profile removes it),
        rendering intent, Simulate Paper Color / Black Ink. Settings not given stay. One undo step."""
        options = {"profile": None} if clear_profile else ({"profile": profile} if profile is not None else {})
        return invoke(color().set_proof, intent=intent, simulate_paper=simulate_paper, simulate_ink=simulate_ink,
                      expected=expected, operation_id=operation_id, **options)

    @server.tool(annotations=edit)
    def vecto_color_set_document(setting: Literal["blend_mode_space", "compositing_precision", "rendering_space"],
                                 value: str, expected: dict, operation_id: str | None = None) -> dict:
        """Blend Mode Space (perceptual, linear), Compositing Precision (half = 16-bit, float = 32-bit) or Convert 3D
        Rendering Space (acescg, linear-rec2020; refused when a 3D color lies outside it). One undo step."""
        method = {"blend_mode_space": color().set_blend_mode_space,
                  "compositing_precision": color().set_compositing_precision,
                  "rendering_space": color().set_rendering_space}[setting]
        return invoke(method, value, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_color_set_precision(targets: list[str], value: Literal["inherit", "half", "float"], expected: dict,
                                  operation_id: str | None = None) -> dict:
        """General > Precision of explicit objects (inherited down each branch; the branch still composites at the
        document precision). One undo step for all targets."""
        return invoke(color().set_precision, targets, value, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_color_set_artboard_output(artboard: str, expected: dict, profile: str | None = None,
                                        path: str | None = None, operation_id: str | None = None) -> dict:
        """Artboard Settings > Output of one artboard (PNG/JPEG/TIFF delivery profile): a built-in profile token
        (choices.profiles), an absolute custom ICC path (RGB or CMYK output), or neither for Same as document. One
        Artboard Settings undo step; refuses not_found, invalid_path, unsupported_profile."""
        return invoke(color().set_artboard_output, artboard, profile=profile, path=path, expected=expected,
                      operation_id=operation_id)
