  if (overlay.show_cloner_handles) {
    if (overlay.cloner_reference_points.size() > 1) {
      SkPathBuilder reference_path;
      const auto first = projection.world_to_physical(overlay.cloner_reference_points.front());
      reference_path.moveTo(static_cast<float>(first.x), static_cast<float>(first.y));
      for (std::size_t index = 1; index < overlay.cloner_reference_points.size(); ++index) {
        const auto point = projection.world_to_physical(overlay.cloner_reference_points[index]);
        reference_path.lineTo(static_cast<float>(point.x), static_cast<float>(point.y));
      }
      paint.setStyle(SkPaint::kStroke_Style);
      paint.setStrokeWidth(static_cast<float>(1.0 * device_scale));
      paint.setColor(SkColorSetARGB(150, 212, 134, 67));
      canvas.drawPath(reference_path.detach(), paint);
    }
    const auto center_point = projection.world_to_physical(overlay.cloner_center);
    const SkPoint cloner_center = SkPoint::Make(static_cast<float>(center_point.x),
                                                static_cast<float>(center_point.y));
    const std::size_t count = std::min<std::size_t>(
        overlay.cloner_handle_count, overlay.cloner_handles.size());
    std::array<SkPoint, 5> handles{};
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(1.5 * device_scale));
    paint.setColor(SkColorSetARGB(220, 212, 134, 67));
    for (std::size_t index = 0; index < count; ++index) {
      const auto point = projection.world_to_physical(overlay.cloner_handles[index]);
      handles[index] = SkPoint::Make(static_cast<float>(point.x),
                                     static_cast<float>(point.y));
      canvas.drawLine(cloner_center, handles[index], paint);
    }
    const float radius = static_cast<float>(5.5 * device_scale);
    paint.setStyle(SkPaint::kFill_Style);
    paint.setColor(SK_ColorWHITE);
    canvas.drawCircle(cloner_center.x(), cloner_center.y(), radius, paint);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(2.0 * device_scale));
    paint.setColor(SkColorSetARGB(255, 212, 134, 67));
    canvas.drawCircle(cloner_center.x(), cloner_center.y(), radius, paint);
    for (std::size_t index = 0; index < count; ++index)
      detail::draw_parameter_handle(canvas,handles[index],overlay.cloner_symbols[index],device_scale,
          overlay.hovered_handle == static_cast<std::int16_t>(11+index)
              ? SkColorSetRGB(212,134,67) : SK_ColorWHITE);
  }
