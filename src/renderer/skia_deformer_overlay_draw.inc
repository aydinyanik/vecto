  if (!overlay.deformer_guides.empty()) {
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(1.25*device_scale));
    paint.setColor(SkColorSetARGB(230,212,134,67));
    paint.setPathEffect(nullptr);
    for (const auto& guide:overlay.deformer_guides) {
      if (guide.empty()) continue;
      SkPathBuilder path;
      for (std::size_t i=0;i<guide.size();++i) {
        const auto p=projection.world_to_physical(guide[i]);
        if (i==0) path.moveTo(static_cast<float>(p.x),static_cast<float>(p.y));
        else path.lineTo(static_cast<float>(p.x),static_cast<float>(p.y));
      }
      canvas.drawPath(path.detach(),paint);
    }
  }
  if (overlay.show_deformer_handles) {
    if (overlay.show_deformer_radius) {
      const auto center = projection.world_to_physical(overlay.deformer_radius_frame[0]);
      const auto x = projection.world_to_physical(overlay.deformer_radius_frame[1]);
      const auto y = projection.world_to_physical(overlay.deformer_radius_frame[2]);
      const auto at = [&](double u, double v) {
        return SkPoint::Make(static_cast<float>(center.x + u * (x.x - center.x) + v * (y.x - center.x)),
                             static_cast<float>(center.y + u * (x.y - center.y) + v * (y.y - center.y)));
      };
      constexpr double k = 0.5522847498307936;
      SkPathBuilder circle;
      circle.moveTo(at(1, 0));
      circle.cubicTo(at(1, k), at(k, 1), at(0, 1));
      circle.cubicTo(at(-k, 1), at(-1, k), at(-1, 0));
      circle.cubicTo(at(-1, -k), at(-k, -1), at(0, -1));
      circle.cubicTo(at(k, -1), at(1, -k), at(1, 0)); circle.close();
      paint.setStyle(SkPaint::kStroke_Style);
      paint.setStrokeWidth(static_cast<float>(1.25 * device_scale));
      paint.setColor(SkColorSetARGB(220, 212, 134, 67));
      canvas.drawPath(circle.detach(), paint);
      const auto rotation = projection.world_to_physical(overlay.deformer_handles[2]);
      canvas.drawLine(at(0, 0), SkPoint::Make(static_cast<float>(rotation.x), static_cast<float>(rotation.y)), paint);
    }
    const std::size_t count = std::min<std::size_t>(
        overlay.deformer_handle_count, overlay.deformer_handles.size());
    std::array<SkPoint, 260> handles{};
    for (std::size_t index = 0; index < count; ++index) {
      const auto physical = projection.world_to_physical(overlay.deformer_handles[index]);
      handles[index] = SkPoint::Make(static_cast<float>(physical.x),
                                     static_cast<float>(physical.y));
    }
    if (overlay.deformer_grid_columns >= 2 && overlay.deformer_grid_rows >= 2) {
      paint.setStyle(SkPaint::kStroke_Style);
      paint.setStrokeWidth(static_cast<float>(1.0 * device_scale));
      paint.setColor(SkColorSetARGB(150, 212, 134, 67));
      const auto columns = static_cast<std::size_t>(overlay.deformer_grid_columns);
      const auto rows = static_cast<std::size_t>(overlay.deformer_grid_rows);
      for (std::size_t row = 0; row < rows; ++row)
        for (std::size_t column = 1; column < columns; ++column)
          canvas.drawLine(handles[row * columns + column - 1],
                          handles[row * columns + column], paint);
      for (std::size_t column = 0; column < columns; ++column)
        for (std::size_t row = 1; row < rows; ++row)
          canvas.drawLine(handles[(row - 1) * columns + column],
                          handles[row * columns + column], paint);
      const auto knot_count = columns * rows;
      if (knot_count + 4 <= count && overlay.deformer_grid_selected_knot < knot_count) {
        paint.setStrokeWidth(static_cast<float>(1.25 * device_scale));
        paint.setColor(SkColorSetARGB(220, 212, 134, 67));
        for (std::size_t index = 0; index < 4; ++index)
          canvas.drawLine(handles[overlay.deformer_grid_selected_knot],
                          handles[knot_count + index], paint);
      }
    }
    for (std::size_t index = 0; index < count; ++index) {
      const std::int16_t ordinal = index == 0 ? 10 : overlay.show_deformer_radius
          ? static_cast<std::int16_t>(17 + index) : 14;
      detail::draw_parameter_handle(canvas,handles[index],overlay.deformer_symbols[index],device_scale,
          overlay.deformer_handles_read_only ? SK_ColorTRANSPARENT
              : overlay.hovered_handle == ordinal ? SkColorSetRGB(212,134,67) : SK_ColorWHITE);
    }
  }
