# UI asset manifest

`icons/info.svg` is a verbatim `lucide-static@1.35.0` ISC import from
`https://unpkg.com/lucide-static@1.35.0/icons/info.svg` for disabled parenting
animation choices. The shared SVG adapter renders the original asset.

`icons/square-arrow-right-exit.svg` is a verbatim `lucide-static@1.35.0` ISC
import from `https://unpkg.com/lucide-static@1.35.0/icons/square-arrow-right-exit.svg`
for the unsaved-close dialog. The SVG adapter preserves the upstream paths; the
save action uses the existing canonical `icons/save.svg`.

`icons/chart-spline.svg`, `icons/chart-bar-stacked.svg`, `icons/film.svg`, `icons/sheet.svg`, `icons/fold-horizontal.svg`, `icons/fold-vertical.svg`, `icons/eraser.svg`,
`icons/arrow-down-to-line.svg`, `icons/arrow-down-up.svg`, `icons/iteration-ccw.svg` and `icons/repeat-2.svg` are verbatim
`lucide-static@1.35.0` ISC imports from
`https://unpkg.com/lucide-static@1.35.0/icons/` for the timeline mode rail, the Dope Sheet hold join button and the Xsheet selection bar.
The SVG adapter renders the original assets.

`icons/triangle-alert.svg` is a verbatim `lucide-static@1.35.0` ISC import from
`https://unpkg.com/lucide-static@1.35.0/icons/triangle-alert.svg` for the muted-blue
Transform auto-key notice. The SVG adapter renders the original asset.

`icons/activity.svg` is a verbatim `lucide-static@1.35.0` ISC import from
`https://unpkg.com/lucide-static@1.35.0/icons/activity.svg`, assigned to the Motion
tab by the owner (https://lucide.dev/icons/activity). The shared SVG adapter
renders its original paths and rounded arcs.

`icons/arrow-left-from-line.svg`, `icons/arrow-right-from-line.svg`, and
`icons/trash.svg` are verbatim `lucide-static@1.35.0` ISC imports from
`https://unpkg.com/lucide-static@1.35.0/icons/` for the owner-requested Motion
key-side segments and removal action. They use the shared SVG adapter.

Except the two gap icons noted below, the SVG files in `icons/` are individually selected Lucide icons from `lucide-static` 1.35.0 (`https://lucide.dev`, package repository `https://github.com/lucide-icons/lucide`). They are used under the ISC license in `LUCIDE-LICENSE.txt`; Feather-derived icons retain the upstream MIT notice in that file.

Only markup whitespace, the generated CSS class, and redundant presentation formatting were removed. View boxes, geometry, stroke width, line caps, line joins, fill, and `currentColor` behavior are unchanged. Every SVG retains its source package, version, and license comment.

`icons/pen-tool.svg`, `icons/baseline.svg`, and `icons/book-open.svg` are canonical Lucide static 1.35.0 (ISC) sources for the Pen, Artistic Text, and Font Manager controls. The SVG adapter renders these assets; the earlier custom upright pen nib is retired.

The shared Gradient tool action uses the original Lucide `icons/blend.svg`. The authored left toolrail SVG remains unchanged.

The canonical component assignment and deferred reservations are recorded in `docs/ui/icon-catalog.md`.

UI-008 imports `radius`, `move-horizontal`, `move-vertical`, `corner-up-right`,
`hash`, and `rotate-cw` verbatim from `https://unpkg.com/lucide-static@1.35.0/icons/`.
`gap-horizontal` and `gap-vertical` are not in that release: they are pinned to
Lucide commit `94e4cb9d9db5907053ebf3636a97c45529cf776b`, from
`https://github.com/lucide-icons/lucide/tree/94e4cb9d9db5907053ebf3636a97c45529cf776b/icons`,
under the same ISC license. Their markup retains upstream geometry plus a provenance
comment. `tools/embed_lucide_icons.py` embeds the original SVG geometry at build
time; the renderer parses it once and paints the icons in their original 24-unit
view box with 2-unit round strokes. Combined XY arrows use Lucide's original
`move.svg`. The assets remain the source of truth; there are no hand-maintained
path copies or runtime file reads.

The UI-008 follow-up replaces rotation/rounding artwork with `angle` and `spline`,
and uses `ellipsis` / `ellipsis-vertical` for X/Y segment counts. `angle` and both
ellipsis assets are verbatim `lucide-static@1.35.0` imports from the same URL;
`spline.svg` was already vendored from that release. The renderer consumes their
original SVG paths/circles. Nondirectional counts retain `hash`.

`move-diagonal.svg` is a verbatim `lucide-static@1.35.0` ISC import for the
combined elliptical size handle. Its three upstream paths are cached unchanged
in the renderer; it edits paired dimensions rather than adding a new property.

Canvas light/anchor handles and viewport navigation controls likewise use the
original `sun`, `crosshair`, `search`, `hand`, `video`, `lock-open`, and `lock`
SVG assets, embedded by the same renderer adapter. Newly imported `move`, `sun`,
`crosshair`, and `hand` files are verbatim `lucide-static@1.35.0` ISC assets.

Shared UI icons, including status-bar zoom controls, render original Lucide SVG
assets through resvg. Additional imports are verbatim `lucide-static@1.35.0`
files from `https://unpkg.com/lucide-static@1.35.0/icons/`, under the ISC license;
each retains its upstream license comment. `currentColor` supplies the active
interface tint. Application-specific names map to existing Lucide icons in
`src/ui/windows/ui_svg_icons.cpp`; no replacement geometry is drawn in C++.
The authored left-toolrail and selection SVGs in `icons/rail/` retain their
original dark-theme artwork and colors. `icons/rail/light/` contains color-only
Light variants (ink, teal, burnt orange), with identical geometry and opacity.
Regenerate these copies with `python tools/generate_light_rail_icons.py` after
editing a source rail SVG.
