  if (overlay.show_extrude_handles) {
    const auto center_value = projection.world_to_physical(overlay.extrude_center);
    const auto handle_value = projection.world_to_physical(overlay.extrude_handle);
    const SkPoint center = SkPoint::Make(static_cast<float>(center_value.x),
                                         static_cast<float>(center_value.y));
    const SkPoint handle = SkPoint::Make(static_cast<float>(handle_value.x),
                                         static_cast<float>(handle_value.y));
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(1.5 * device_scale));
    const float dx = handle.x() - center.x();
    const float dy = handle.y() - center.y();
    const float vector_length = std::hypot(dx, dy);
    if (vector_length > 1.0e-5F) {
      const float extension = static_cast<float>(18.0 * device_scale);
      paint.setColor(SkColorSetARGB(110, 212, 134, 67));
      canvas.drawLine(center, SkPoint::Make(
          handle.x() + dx * extension / vector_length,
          handle.y() + dy * extension / vector_length), paint);
    }
    paint.setColor(SkColorSetARGB(230, 212, 134, 67));
    canvas.drawLine(center, handle, paint);

    const float center_radius = static_cast<float>(3.0 * device_scale);
    paint.setStyle(SkPaint::kFill_Style);
    paint.setColor(SK_ColorWHITE);
    canvas.drawCircle(center.x(), center.y(), center_radius, paint);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(1.5 * device_scale));
    paint.setColor(SkColorSetARGB(255, 212, 134, 67));
    canvas.drawCircle(center.x(), center.y(), center_radius, paint);

    detail::draw_parameter_handle(canvas,handle,ParameterHandleSymbol::axes_xy,device_scale,
        overlay.extrude_hovered ? SkColorSetRGB(212,134,67) : SK_ColorWHITE);
  }
