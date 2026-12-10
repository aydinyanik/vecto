  if (overlay.show_stroke_width) {
    constexpr SkColor accent = SkColorSetARGB(255, 212, 134, 67);
    constexpr SkColor selected = SkColorSetARGB(255, 103, 181, 166);
    for (const auto& point : overlay.stroke_width_points) {
      const auto center_world = projection.world_to_physical(point.center);
      const auto left_world = projection.world_to_physical(point.left);
      const auto right_world = projection.world_to_physical(point.right);
      const SkPoint center_point = SkPoint::Make(
          static_cast<float>(center_world.x), static_cast<float>(center_world.y));
      const SkPoint left_point = SkPoint::Make(
          static_cast<float>(left_world.x), static_cast<float>(left_world.y));
      const SkPoint right_point = SkPoint::Make(
          static_cast<float>(right_world.x), static_cast<float>(right_world.y));
      paint.setStyle(SkPaint::kStroke_Style);
      paint.setStrokeWidth(static_cast<float>(1.5 * device_scale));
      paint.setColor(point.selected ? selected : accent);
      canvas.drawLine(left_point, right_point, paint);
      paint.setStyle(SkPaint::kFill_Style);
      canvas.drawCircle(center_point.x(), center_point.y(),
                        static_cast<float>(3.5 * device_scale), paint);
      paint.setColor(SK_ColorWHITE);
      canvas.drawCircle(left_point.x(), left_point.y(),
                        static_cast<float>(4.5 * device_scale), paint);
      canvas.drawCircle(right_point.x(), right_point.y(),
                        static_cast<float>(4.5 * device_scale), paint);
      paint.setStyle(SkPaint::kStroke_Style);
      paint.setColor(point.selected ? selected : accent);
      canvas.drawCircle(left_point.x(), left_point.y(),
                        static_cast<float>(4.5 * device_scale), paint);
      canvas.drawCircle(right_point.x(), right_point.y(),
                        static_cast<float>(4.5 * device_scale), paint);
    }
  }
