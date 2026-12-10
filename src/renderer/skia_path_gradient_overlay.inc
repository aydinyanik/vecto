  if (overlay.show_gradient_sample_stroke && overlay.gradient_sample_stroke.size() > 1U) {
    SkPathBuilder stroke;
    const auto first = projection.world_to_physical(overlay.gradient_sample_stroke.front());
    stroke.moveTo(static_cast<float>(first.x), static_cast<float>(first.y));
    for (std::size_t index = 1; index < overlay.gradient_sample_stroke.size(); ++index) {
      const auto point = projection.world_to_physical(overlay.gradient_sample_stroke[index]);
      stroke.lineTo(static_cast<float>(point.x), static_cast<float>(point.y));
    }
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeCap(SkPaint::kRound_Cap); paint.setStrokeJoin(SkPaint::kRound_Join);
    paint.setStrokeWidth(static_cast<float>(4.0 * device_scale));
    paint.setColor(SkColorSetARGB(220, 255, 255, 255));
    canvas.drawPath(stroke.detach(), paint);
  }
  if (!overlay.freeform_gradient_points.empty()) {
    for (const auto& point : overlay.freeform_gradient_points) {
      const auto view = projection.world_to_physical(point.world);
      const float radius = static_cast<float>(6.0 * device_scale);
      const auto color = core::color_in_space(point.color, core::ColorSpace::srgb);
      paint.setStyle(SkPaint::kFill_Style);
      paint.setColor(SkColorSetARGB(core::sdr_byte(color.alpha), core::sdr_byte(color.red),
          core::sdr_byte(color.green), core::sdr_byte(color.blue)));
      canvas.drawCircle(static_cast<float>(view.x), static_cast<float>(view.y), radius, paint);
      paint.setStyle(SkPaint::kStroke_Style); paint.setStrokeWidth(static_cast<float>(2.0 * device_scale));
      paint.setColor(point.endpoint ? SkColorSetRGB(212, 134, 67) : SK_ColorWHITE);
      canvas.drawCircle(static_cast<float>(view.x), static_cast<float>(view.y), radius, paint);
    }
    canvas.restore(); return;
  }
  if (overlay.show_material_gradient) {
    constexpr SkColor accent = SkColorSetARGB(255, 212, 134, 67);
    const auto origin = projection.world_to_physical(overlay.material_gradient_origin);
    const auto axis = projection.world_to_physical(overlay.material_gradient_axis);
    paint.setStyle(SkPaint::kStroke_Style); paint.setColor(accent);
    paint.setStrokeCap(SkPaint::kRound_Cap);
    paint.setStrokeWidth(static_cast<float>(2.0 * device_scale));
    const SkScalar intervals[]{static_cast<SkScalar>(1.5 * device_scale),
                               static_cast<SkScalar>(7.0 * device_scale)};
    paint.setPathEffect(SkDashPathEffect::Make(intervals, 0.0F));
    canvas.drawLine(static_cast<float>(origin.x), static_cast<float>(origin.y),
                    static_cast<float>(axis.x), static_cast<float>(axis.y), paint);
    paint.setPathEffect(nullptr);
    paint.setStyle(SkPaint::kFill_Style);
    const float radius = static_cast<float>(6.0 * device_scale);
    paint.setColor(SK_ColorWHITE);
    canvas.drawCircle(static_cast<float>(origin.x), static_cast<float>(origin.y), radius, paint);
    canvas.drawCircle(static_cast<float>(axis.x), static_cast<float>(axis.y), radius, paint);
    const std::size_t first_visible_stop =
        overlay.material_gradient_move_origin ? 1U : 0U;
    for (std::size_t index = first_visible_stop;
         index < overlay.material_gradient_stops.size(); ++index) {
      const auto& stop = overlay.material_gradient_stops[index];
      const auto point = projection.world_to_physical(stop.world);
      const bool hovered = overlay.material_gradient_hovered_handle == index + 1U;
      const auto display = core::color_in_space(stop.color, core::ColorSpace::srgb);
      paint.setColor(hovered ? accent : SkColorSetARGB(core::sdr_byte(display.alpha),
          core::sdr_byte(display.red), core::sdr_byte(display.green), core::sdr_byte(display.blue)));
      canvas.drawCircle(static_cast<float>(point.x), static_cast<float>(point.y), radius, paint);
      paint.setStyle(SkPaint::kStroke_Style); paint.setColor(accent);
      paint.setStrokeWidth(static_cast<float>(2.0 * device_scale));
      canvas.drawCircle(static_cast<float>(point.x), static_cast<float>(point.y), radius, paint);
      paint.setStyle(SkPaint::kFill_Style);
    }
    const SkPoint center{
        static_cast<float>(overlay.material_gradient_move_origin
            ? origin.x : (origin.x + axis.x) * 0.5),
        static_cast<float>(overlay.material_gradient_move_origin
            ? origin.y : (origin.y + axis.y) * 0.5)};
    const float center_radius = static_cast<float>(9.0 * device_scale);
    paint.setColor(accent); canvas.drawCircle(center.x(), center.y(), center_radius, paint);
    paint.setColor(SK_ColorWHITE);
    canvas.drawCircle(center.x(), center.y(),
                      static_cast<float>(4.0 * device_scale), paint);
    canvas.restore();
    return;
  }
  if (overlay.show_path_gradient) {
    constexpr SkColor accent = SkColorSetARGB(255, 212, 134, 67);
    const float radius = static_cast<float>(5.0 * device_scale);
    for (const auto& stop : overlay.path_gradient_stops) {
      const auto value = projection.world_to_physical(stop.world);
      paint.setStyle(SkPaint::kFill_Style);
      paint.setColor(sk_color(stop.color));
      canvas.drawCircle(static_cast<float>(value.x), static_cast<float>(value.y),
                        radius, paint);
      paint.setStyle(SkPaint::kStroke_Style); paint.setColor(accent);
      paint.setStrokeWidth(static_cast<float>(2.0 * device_scale));
      canvas.drawCircle(static_cast<float>(value.x), static_cast<float>(value.y),
                        radius, paint);
      if (stop.endpoint) {
        canvas.drawCircle(static_cast<float>(value.x), static_cast<float>(value.y),
                          radius + static_cast<float>(2.0 * device_scale), paint);
      }
    }
    if (overlay.path_gradient_closed) {
      const auto seam = projection.world_to_physical(overlay.path_gradient_seam);
      const float half = static_cast<float>(7.0 * device_scale);
      SkPathBuilder marker;
      marker.moveTo(static_cast<float>(seam.x), static_cast<float>(seam.y) - half);
      marker.lineTo(static_cast<float>(seam.x) + half, static_cast<float>(seam.y));
      marker.lineTo(static_cast<float>(seam.x), static_cast<float>(seam.y) + half);
      marker.lineTo(static_cast<float>(seam.x) - half, static_cast<float>(seam.y));
      marker.close();
      canvas.drawPath(marker.detach(), paint);
    }
    canvas.restore();
    return;
  }
