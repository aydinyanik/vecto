  if (overlay.show_field_handles) {
    const SkColor field_accent = overlay.field_locked
        ? SkColorSetARGB(255, 135, 143, 140)
        : SkColorSetARGB(255, 208, 119, 185);
    constexpr SkColor field_hover = SkColorSetARGB(255, 103, 181, 166);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(1.35 * device_scale));
    paint.setColor(overlay.field_locked ? SkColorSetARGB(185, 135, 143, 140)
                                        : SkColorSetARGB(235, 208, 119, 185));
    const float intervals[]{static_cast<float>(6.0 * device_scale),
                            static_cast<float>(4.0 * device_scale)};
    paint.setPathEffect(SkDashPathEffect::Make(intervals, 0.0F));
    for (const auto& guide : overlay.field_guides) {
      if (guide.size() < 2) continue;
      SkPathBuilder path;
      const auto first = projection.world_to_physical(guide.front());
      path.moveTo(static_cast<float>(first.x), static_cast<float>(first.y));
      for (std::size_t index = 1; index < guide.size(); ++index) {
        const auto point = projection.world_to_physical(guide[index]);
        path.lineTo(static_cast<float>(point.x), static_cast<float>(point.y));
      }
      canvas.drawPath(path.detach(), paint);
    }
    paint.setPathEffect(nullptr);
    const auto rotation_anchor = projection.world_to_physical(
        overlay.field_rotation_anchor);
    if (overlay.field_handle_count > 1) {
      const auto rotation = projection.world_to_physical(overlay.field_handles[1]);
      canvas.drawLine(SkPoint::Make(static_cast<float>(rotation_anchor.x),
                                    static_cast<float>(rotation_anchor.y)),
                      SkPoint::Make(static_cast<float>(rotation.x),
                                    static_cast<float>(rotation.y)), paint);
    }
    const std::size_t count = std::min<std::size_t>(
        overlay.field_handle_count, overlay.field_handles.size());
    for (std::size_t index = 0; index < count; ++index) {
      const auto point = projection.world_to_physical(overlay.field_handles[index]);
      const SkPoint center = SkPoint::Make(static_cast<float>(point.x),
                                           static_cast<float>(point.y));
      const bool hovered = !overlay.field_locked &&
          overlay.field_hovered_handle == index + 1;
      const SkColor color = hovered ? field_hover : field_accent;
      detail::draw_parameter_handle(canvas,center,overlay.field_symbols[index],device_scale,
          overlay.field_locked ? SkColorSetRGB(197,200,198) : hovered ? field_hover : SK_ColorWHITE,color);
      paint.setStyle(SkPaint::kStroke_Style); paint.setColor(color);
      if (index == 0) {
        const float cross = static_cast<float>(8.0 * device_scale);
        canvas.drawLine(SkPoint::Make(center.x() - cross, center.y()),
                        SkPoint::Make(center.x() + cross, center.y()), paint);
        canvas.drawLine(SkPoint::Make(center.x(), center.y() - cross),
                        SkPoint::Make(center.x(), center.y() + cross), paint);
      }
    }
    canvas.restore();
    return;
  }
