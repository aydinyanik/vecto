# Vecto application identity

`vecto_logo.vecto` is the owner's 512 x 512 source document for the application
logo (2026-12-07). The logo is separate from the wordmark (`vecto-wordmark.svg`)
and from the Lucide UI glyphs and their licenses.

`vecto-symbol.svg` wraps the full 512 x 512 render of the logo (the artwork uses
raster effects, so it is not pure vector paths).

`vecto-icon.png` is a transparent 256 x 256 render. Qt embeds it for the
application/window icon, and Linux installs it as the desktop icon.
`vecto.ico` contains transparent PNG frames at 16, 20, 24, 32, 40, 48, 64, 128
and 256 pixels, each rendered individually from `vecto_logo.vecto` with
`vecto-cli render --width <size>`. The Windows executable embeds this icon for
Explorer and the taskbar.
