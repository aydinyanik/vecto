  for (const auto& marker : overlay.parent_markers) {
    const auto point = projection.world_to_physical(marker.world);
    const float x = static_cast<float>(point.x), y = static_cast<float>(point.y);
    const float radius = static_cast<float>(6.5 * device_scale);
    paint.setStyle(SkPaint::kFill_Style);
    paint.setColor(SkColorSetARGB(255, 39, 43, 48));
    canvas.drawCircle(x, y, radius, paint);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(device_scale));
    paint.setStrokeCap(SkPaint::kButt_Cap);
    paint.setColor(marker.selected ? SkColorSetARGB(255, 212, 134, 67)
                                  : SkColorSetARGB(255, 172, 184, 196));
    canvas.drawCircle(x, y, radius, paint);
    const float cross = static_cast<float>(4.0 * device_scale);
    canvas.drawLine(x - cross, y, x + cross, y, paint);
    canvas.drawLine(x, y - cross, x, y + cross, paint);
  }
