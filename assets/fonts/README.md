# Pinned Slice 002 test fonts

The `.ttf` assets in this directory are pinned, redistributable production/test inputs:

- `NotoSans-Regular.ttf` — SIL Open Font License 1.1, Google Noto Fonts.
- `NotoSansArabic-Regular.ttf` — SIL Open Font License 1.1, Google Noto Fonts.
- `Cantarell-VF.otf` — SIL Open Font License 1.1, [GNOME Cantarell](https://gitlab.gnome.org/GNOME/cantarell-fonts).
  Pinned variable-weight CFF2 font for fractional-weight geometry and production-control regressions.

Source: <https://github.com/notofonts>. `SHA256SUMS` is checked by Slice 002 tests and the
benchmark manifest. These fonts provide deterministic Latin/combining and Arabic shaping. The
production catalog may additionally discover installed fonts, but deterministic tests never do.
