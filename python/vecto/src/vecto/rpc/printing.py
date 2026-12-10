"""Everyday printing through the desktop's shared captured-job controller."""
import os


class Printing:
    """Prepare a capture, inspect its findings, then explicitly save or submit it.

    Printer discovery and rendering are asynchronous. Poll ``describe`` while
    ``busy`` is true. No method retries an uncertain physical submission.
    """

    def __init__(self, connection):
        self.connection = connection

    def describe(self) -> dict:
        """Read configured capabilities, artboards, current job and bounded reports."""
        return self.connection.call("print_describe")

    def refresh(self) -> dict:
        """Start asynchronous discovery of configured local CUPS queues."""
        return self.connection.call("print_refresh")

    def prepare_preset(self, preset: str, artboards: list[str], **overrides) -> dict:
        """Prepare explicit artboards with a named portable layout and optional job overrides.

        Portable presets default to PDF and retain physical paper dimensions. A printer
        override must explicitly supply its identity and advertised media. No output is submitted.
        """
        return self.connection.call("print_prepare_preset", dict(preset=preset, artboards=list(artboards), overrides=overrides))

    def save_preset(self, job: str, name: str) -> dict:
        """Save a validated job's portable layout; excludes printers, trays, document IDs and paths."""
        return self.connection.call("print_preset", dict(kind="save", job=job, name=name))

    def rename_preset(self, name: str, new_name: str) -> dict:
        return self.connection.call("print_preset", dict(kind="rename", name=name, new_name=new_name))

    def duplicate_preset(self, name: str, new_name: str) -> dict:
        return self.connection.call("print_preset", dict(kind="duplicate", name=name, new_name=new_name))

    def delete_preset(self, name: str) -> dict:
        """Delete a user preset; built-in presets and document artwork are unaffected."""
        return self.connection.call("print_preset", dict(kind="delete", name=name))

    def import_preset(self, path, *, name: str | None = None) -> dict:
        """Validate and import a portable JSON preset. Duplicate names refuse."""
        parameters = dict(kind="import", path=os.fspath(path))
        if name is not None:
            parameters["name"] = name
        return self.connection.call("print_preset", parameters)

    def export_preset(self, name: str, path) -> dict:
        """Export a portable preset atomically to a new absolute .json filename."""
        return self.connection.call("print_preset", dict(kind="export", name=name, path=os.fspath(path)))

    def prepare(self, artboards: list[str], *, destination: str = "pdf", media: str = "A4",
                printer: str | None = None, media_source: str = "auto", media_type: str = "auto",
                scaling: str = "shrink", percent: float = 100,
                landscape: bool = False, paper_width_mm: float = 210, paper_height_mm: float = 297,
                sides: str = "one-sided", copies: int = 1, collate: bool = True, reverse_order: bool = False,
                auto_rotate: bool = True, grayscale: bool = False,
                frame: int | None = None, quantities: dict[str, int] | None = None,
                rows: int = 1, columns: int = 1, gap_x_mm: float = 0, gap_y_mm: float = 0,
                layout: str = "grid", binding: str = "left", signature_pages: int = 16, creep_mm: float = 0,
                poster_overlap_mm: float = 5, poster_tiles: list[int] | None = None,
                margin_mm: float = 0, offset_x_mm: float = 0, offset_y_mm: float = 0,
                bleed_mm: float = 0, trim_marks: bool = False, mark_offset_mm: float = 2,
                mark_length_mm: float = 3, mark_width_pt: float = .25) -> dict:
        """Stage one captured frame as sheets; does not save or submit a job.

        ``scaling``: shrink|actual|fit|custom. Printer media IDs come from describe.
        Collate repeats complete sets; false repeats each sheet. Reverse order reverses
        whole sheets before copying, preserving duplex front/back pairs.
        Sides: one-sided|two-sided-long-edge|two-sided-short-edge; odd sets add a blank back.
        PDF media="custom" uses paper_width_mm/paper_height_mm (10–5000 mm each);
        landscape chooses the long edge horizontally, portrait vertically.
        Printers own duplication; PDF includes all copies.
        Quantities repeat selected artboards into a row-major grid (rows/columns 1–20).
        layout="booklet" uses equal trim sizes, two upright pages per side, and
        independently folded signatures (4–64 pages, multiples of four), padding
        the final signature to a multiple of four. binding: left|right. creep_mm is
        the innermost physical inward compensation. Requires short-edge duplex
        for landscape paper or long-edge for portrait paper.
        layout="paired_cards" uses exactly two equal-size artboards, front then back,
        with equal quantities and explicit duplex. Back slots reflect the physical
        flip axis; artwork remains upright. Automatic rotation is disabled.
        layout="poster" tiles at actual/custom scale with physical overlap and assembly labels.
        One-sided output and zero offsets are required. poster_tiles selects one-based resolved
        tiles in assembly order; empty selects all. It does not select source artboards.
        Gaps, extra sheet margin, placement offsets and bleed are in millimetres.
        Mark gap is measured outside the scaled bleed; line weight is in points.
        At most 2000 items, 32 unique sources, and 10000 PDF pages including copies.
        Bleed includes existing artwork beyond trim; it does not create artwork.
        Clipping requires explicit acceptance before output.
        """
        parameters = dict(artboards=list(artboards), destination=destination, media=media,
                          scaling=scaling, percent=percent, copies=copies,
                          collate=collate, reverse_order=reverse_order, sides=sides,
                          landscape=landscape, paper_width_mm=paper_width_mm, paper_height_mm=paper_height_mm,
                          media_source=media_source, media_type=media_type,
                          auto_rotate=auto_rotate, grayscale=grayscale, quantities=dict(quantities or {}),
                          rows=rows, columns=columns, gap_x_mm=gap_x_mm, gap_y_mm=gap_y_mm,
                          layout=layout, binding=binding, signature_pages=signature_pages, creep_mm=creep_mm,
                          poster_overlap_mm=poster_overlap_mm, poster_tiles=list(poster_tiles or []),
                          margin_mm=margin_mm, offset_x_mm=offset_x_mm, offset_y_mm=offset_y_mm,
                          bleed_mm=bleed_mm, trim_marks=trim_marks, mark_offset_mm=mark_offset_mm,
                          mark_length_mm=mark_length_mm, mark_width_pt=mark_width_pt)
        if printer is not None:
            parameters["printer"] = printer
        if frame is not None:
            parameters["frame"] = frame
        return self.connection.call("print_prepare", parameters)

    def preview(self, page: int = 0) -> dict:
        """Render the zero-based captured sheet's scene preview in the Print window."""
        return self.connection.call("print_preview", {"page": page})

    def prepare_test(self, job: str, page: int = 0) -> dict:
        """Prepare one copy of the selected captured physical sheet, including its paired back.

        page is a zero-based resolved preview side. Original placement, signature
        positions and creep are retained. Poll describe, review findings, then submit.
        This does not print or recapture changed artwork.
        """
        return self.connection.call("print_prepare_test", {"job": job, "page": page})

    def report(self, job: str, path) -> dict:
        """Export current job settings, mapping, findings and PDF SHA-256 to a new absolute .json file."""
        return self.connection.call("print_report", {"job": job, "path": os.fspath(path)})

    def reprint(self, job: str, *, accept_warnings: bool, path=None) -> dict:
        """Explicitly repeat the identical retained successful job, including its copies.

        Retained for ten minutes from capture; changing artwork does not change this
        output. Printer capabilities and artifact integrity are checked again. PDF
        requires a new absolute filename. Uncertain submissions cannot be repeated.
        """
        parameters = {"job": job, "accept_warnings": accept_warnings}
        if path is not None:
            parameters["path"] = os.fspath(path)
        return self.connection.call("print_reprint", parameters)

    def submit(self, job: str, *, accept_warnings: bool, path=None) -> dict:
        """Submit the ready capture once, or atomically save a new PDF filename.

        Review findings before accepting. Submitted is not physically printed.
        Existing filenames, changed documents and changed capabilities refuse.
        """
        parameters = {"job": job, "accept_warnings": accept_warnings}
        if path is not None:
            parameters["path"] = os.fspath(path)
        return self.connection.call("print_submit", parameters)

    def status(self, job: str) -> dict:
        """Refresh CUPS queue status asynchronously; poll describe for its result."""
        return self.connection.call("print_status", {"job": job})

    def cancel(self, job: str) -> dict:
        """Cancel application work or request CUPS cancellation of this job."""
        return self.connection.call("print_cancel", {"job": job})
