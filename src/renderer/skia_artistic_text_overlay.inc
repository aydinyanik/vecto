  if (overlay.show_artistic_text_handles || overlay.sampler_probe || overlay.graph_preview) {
    constexpr SkColor accent = SkColorSetARGB(255, 212, 134, 67);
    constexpr SkColor fill_color = SkColorSetARGB(255, 255, 255, 255);
    paint.setAntiAlias(true);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(1.5 * device_scale));
    paint.setColor(accent);
    const auto& guide_path = overlay.graph_preview ? *overlay.graph_preview : overlay.sampler_probe ? *overlay.sampler_probe : overlay.artistic_text_guide;
    if (!guide_path.elements.empty()) {
      SkPathBuilder guide;
      for (const auto& element : guide_path.elements) {
        const auto physical = [&](core::Point point) {
          const auto value = projection.world_to_physical(point);
          return SkPoint::Make(static_cast<float>(value.x),
                               static_cast<float>(value.y));
        };
        switch (element.verb) {
          case core::PathVerb::move:
            guide.moveTo(physical(element.points[0])); break;
          case core::PathVerb::line:
            guide.lineTo(physical(element.points[0])); break;
          case core::PathVerb::quadratic:
            guide.quadTo(physical(element.points[0]),
                         physical(element.points[1])); break;
          case core::PathVerb::cubic:
            guide.cubicTo(physical(element.points[0]),
                          physical(element.points[1]),
                          physical(element.points[2])); break;
          case core::PathVerb::close: guide.close(); break;
        }
      }
      canvas.drawPath(guide.detach(), paint);
    }
    if (overlay.show_artistic_text_handles) {
    const auto physical = [&](core::Point point) {
      const auto value = projection.world_to_physical(point);
      return SkPoint::Make(static_cast<float>(value.x),
                           static_cast<float>(value.y));
    };
    const SkPoint start = physical(overlay.artistic_text_start);
    const SkPoint end = physical(overlay.artistic_text_end);
    canvas.drawLine(physical(overlay.artistic_text_start_curve), start, paint);
    canvas.drawLine(physical(overlay.artistic_text_end_curve), end, paint);
    const float size = static_cast<float>(16.0 * device_scale);
    const auto draw_bookend = [&](SkPoint point, core::Point world_tangent,
                                  float direction, bool hovered) {
      const auto base = projection.world_to_physical({});
      const auto tip = projection.world_to_physical(world_tangent);
      float tx = static_cast<float>(tip.x - base.x);
      float ty = static_cast<float>(tip.y - base.y);
      const float length = std::hypot(tx, ty);
      if (length > 1.0e-6F) { tx /= length; ty /= length; }
      else { tx = 1.0F; ty = 0.0F; }
      const float nx = -ty;
      const float ny = tx;
      const SkPoint leg = SkPoint::Make(point.x() + tx * size * direction,
                                         point.y() + ty * size * direction);
      // The right-angle corner belongs at the range endpoint: its normal leg
      // is the flat bookend touching the text, while the tangent leg extends
      // away from the occupied interval. Building the corner from `leg`
      // mirrors that bracket and points its flat face away from the text.
      const SkPoint corner = SkPoint::Make(
          point.x() - nx * size, point.y() - ny * size);
      SkPathBuilder triangle;
      triangle.moveTo(point).lineTo(leg).lineTo(corner).close();
      paint.setStyle(SkPaint::kFill_Style);
      paint.setColor(hovered ? accent : fill_color);
      canvas.drawPath(triangle.detach(), paint);
      SkPathBuilder outline;
      outline.moveTo(point).lineTo(leg).lineTo(corner).close();
      paint.setStyle(SkPaint::kStroke_Style);
      paint.setStrokeWidth(static_cast<float>(1.5 * device_scale));
      paint.setColor(accent);
      canvas.drawPath(outline.detach(), paint);
    };
    // Bookends extend away from the occupied text interval: the start shelf
    // points backward and the end shelf points forward.
    draw_bookend(start, overlay.artistic_text_start_tangent, -1.0F,
                 overlay.artistic_text_start_hovered);
    draw_bookend(end, overlay.artistic_text_end_tangent, 1.0F,
                 overlay.artistic_text_end_hovered);
    }
  }
