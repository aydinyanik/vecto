  const auto draw_guides = [&](const std::vector<std::vector<core::Point>>& guides) {
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(device_scale));
    paint.setColor(SkColorSetARGB(220, 103, 181, 166));
    for (std::size_t i = 0; i < guides.size(); ++i) {
      const auto& guide = guides[i];
      if (guide.empty()) continue;
      const float intervals[]{static_cast<float>(4 * device_scale), static_cast<float>(4 * device_scale)};
      paint.setPathEffect(i ? SkDashPathEffect::Make(intervals, 0) : nullptr);
      SkPathBuilder path;
      auto p = projection.world_to_physical(guide.front());
      path.moveTo(static_cast<float>(p.x), static_cast<float>(p.y));
      for (std::size_t j = 1; j < guide.size(); ++j) {
        p = projection.world_to_physical(guide[j]);
        path.lineTo(static_cast<float>(p.x), static_cast<float>(p.y));
      }
      canvas.drawPath(path.detach(), paint);
    }
    paint.setPathEffect(nullptr);
  };
  if (!overlay.pattern_cells.empty()) draw_guides(overlay.pattern_cells);
  if (!overlay.layout_guides.empty()) {
    draw_guides(overlay.layout_guides);
    for (std::size_t i = 0; i < overlay.layout_handles.size(); ++i) {
      if (!overlay.layout_handle_visible[i]) continue;
      const auto p = projection.world_to_physical(overlay.layout_handles[i]);
      const auto color = overlay.layout_hovered_handle == i + 1
          ? SkColorSetRGB(103, 181, 166) : SkColorSetRGB(212, 134, 67);
      detail::draw_parameter_handle(canvas, SkPoint::Make(static_cast<float>(p.x), static_cast<float>(p.y)),
          overlay.layout_symbols[i], device_scale, SK_ColorWHITE, color);
    }
  }
