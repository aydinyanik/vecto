  if (overlay.show_command_search_preview) {
    constexpr SkColor preview_accent = SkColorSetARGB(245, 232, 145, 72);
    paint.setAntiAlias(true);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(1.5 * device_scale));
    paint.setStrokeCap(SkPaint::kRound_Cap);
    paint.setStrokeJoin(SkPaint::kRound_Join);
    paint.setColor(preview_accent);
    const float intervals[]{static_cast<float>(6.0 * device_scale),
                            static_cast<float>(4.0 * device_scale)};
    paint.setPathEffect(SkDashPathEffect::Make(
        intervals, overlay.command_search_preview_dash_phase *
                       static_cast<float>(device_scale)));
    if (overlay.command_search_preview_has_bounds) {
      std::array<SkPoint, 4> preview_quad{};
      SkPoint center = SkPoint::Make(0.0F, 0.0F);
      for (std::size_t index = 0; index < preview_quad.size(); ++index) {
        const auto physical = projection.world_to_physical(
            overlay.command_search_preview_quad[index]);
        preview_quad[index] = SkPoint::Make(static_cast<float>(physical.x),
                                            static_cast<float>(physical.y));
        center += preview_quad[index];
      }
      center.scale(0.25F);
      const float expansion = static_cast<float>(2.0 * device_scale);
      for (auto& point : preview_quad) {
        const float dx = point.x() - center.x();
        const float dy = point.y() - center.y();
        const float length = std::hypot(dx, dy);
        if (length > 1.0e-5F)
          point.offset(dx / length * expansion, dy / length * expansion);
      }
      SkPathBuilder outline;
      for (std::size_t index = 0; index < preview_quad.size(); ++index) {
        if (index == 0) outline.moveTo(preview_quad[index]);
        else outline.lineTo(preview_quad[index]);
      }
      outline.close();
      canvas.drawPath(outline.detach(), paint);
    } else {
      const auto physical = projection.world_to_physical(
          overlay.command_search_preview_pivot);
      const SkPoint pivot = SkPoint::Make(static_cast<float>(physical.x),
                                          static_cast<float>(physical.y));
      canvas.drawCircle(pivot.x(), pivot.y(),
                        static_cast<float>(8.0 * device_scale), paint);
      paint.setPathEffect(nullptr);
      const float extent = static_cast<float>(11.0 * device_scale);
      canvas.drawLine(SkPoint::Make(pivot.x() - extent, pivot.y()),
                      SkPoint::Make(pivot.x() + extent, pivot.y()), paint);
      canvas.drawLine(SkPoint::Make(pivot.x(), pivot.y() - extent),
                      SkPoint::Make(pivot.x(), pivot.y() + extent), paint);
    }
    paint.setPathEffect(nullptr);
  }
