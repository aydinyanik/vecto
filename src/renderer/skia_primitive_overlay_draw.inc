  if (overlay.show_primitive_handles) {
    const auto count = std::min<std::size_t>(overlay.primitive_handle_count,
                                            overlay.primitive_handles.size());
    std::array<SkPoint,7> handles{};
    const auto origin = projection.world_to_physical(overlay.primitive_handle_center);
    const auto center = SkPoint::Make(static_cast<float>(origin.x),static_cast<float>(origin.y));
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(device_scale));
    paint.setColor(SkColorSetARGB(190,212,134,67));
    for (std::size_t index = 0; index < count; ++index) {
      const auto point = projection.world_to_physical(overlay.primitive_handles[index]);
      handles[index] = SkPoint::Make(static_cast<float>(point.x),static_cast<float>(point.y));
      canvas.drawLine(center,handles[index],paint);
    }
    // Keep the actively targeted glyph readable when parameter circles overlap.
    for (int pass = 0; pass < 2; ++pass) for (std::size_t index = 0; index < count; ++index) {
      const bool hovered = overlay.hovered_handle == static_cast<std::int16_t>(11+index);
      if (hovered != (pass == 1)) continue;
      detail::draw_parameter_handle(canvas,handles[index],overlay.primitive_symbols[index],device_scale,
          hovered ? SkColorSetRGB(212,134,67) : SK_ColorWHITE);
    }
  }
