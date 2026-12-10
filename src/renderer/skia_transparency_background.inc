// The clip follows the artboard; the pattern's pitch is device-space and its
// origin is the document origin, so the cells scroll with the artwork.
// This decoration is excluded from output renders and never changes saved intent.
if (!output_projection && canvas_overlay) {
  canvas.save();
  canvas.clipRect(bounds);
  canvas.resetMatrix();
  const auto mode = canvas_overlay->transparency_background;
  const bool checker = mode == TransparencyBackground::checkerboard_light ||
                       mode == TransparencyBackground::checkerboard_dark;
  const bool dark = mode == TransparencyBackground::checkerboard_dark;
  const auto& colors = dark ? canvas_overlay->background_palette.checker_dark
                            : canvas_overlay->background_palette.checker_light;
  SkPaint background;
  set_working_color(background, checker ? colors[0] : mode == TransparencyBackground::black
      ? core::Color{0, 0, 0, 255} : core::Color{255, 255, 255, 255});
  const auto clip = canvas.getDeviceClipBounds();
  canvas.drawRect(SkRect::MakeLTRB(static_cast<float>(clip.left()), static_cast<float>(clip.top()),
      static_cast<float>(clip.right()), static_cast<float>(clip.bottom())), background);
  if (checker) {
    set_working_color(background, colors[1]);
    const int pitch = std::max(1, static_cast<int>(std::round(8.0 * device_scale)));
    // Keep the device-aligned, non-antialiased cells, but submit them together.
    // Per-cell drawRect calls create a Ganesh operation for every hidden/visible tile.
    SkPathBuilder cells;
    cells.setIsVolatile(true);
    const auto anchor_x = static_cast<int>(std::lround(document_origin.x()));
    const auto anchor_y = static_cast<int>(std::lround(document_origin.y()));
    const auto first_cell = [pitch](int edge, int anchor) {
      return static_cast<int>(std::floor(static_cast<double>(edge - anchor) / pitch));
    };
    for (int y = first_cell(clip.top(), anchor_y); anchor_y + y * pitch < clip.bottom(); ++y)
      for (int x = first_cell(clip.left(), anchor_x); anchor_x + x * pitch < clip.right(); ++x)
        if ((x + y) % 2 != 0)
          cells.addRect(SkRect::MakeXYWH(static_cast<float>(anchor_x + x * pitch),
              static_cast<float>(anchor_y + y * pitch), static_cast<float>(pitch),
              static_cast<float>(pitch)));
    canvas.drawPath(cells.detach(), background);
  }
  canvas.restore();
}
