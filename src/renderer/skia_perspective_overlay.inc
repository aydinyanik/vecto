  {
    SkPaint guide; guide.setAntiAlias(true);
    guide.setStrokeWidth(static_cast<float>(device_scale));
    for (const auto& line : overlay.perspective_guides) {
      const auto a = projection.world_to_physical(line.first);
      const auto b = projection.world_to_physical(line.second);
      guide.setColor4f(sk_color(line.color));
      canvas.drawLine(static_cast<float>(a.x), static_cast<float>(a.y),
          static_cast<float>(b.x), static_cast<float>(b.y), guide);
    }
    for (const auto& handle : overlay.perspective_handles) {
      const auto p = projection.world_to_physical(handle.world);
      const float x = static_cast<float>(p.x), y = static_cast<float>(p.y);
      const float r = static_cast<float>((handle.diamond ? 6 : 5) * device_scale);
      SkPathBuilder diamond;
      diamond.moveTo(x, y - r).lineTo(x + r, y).lineTo(x, y + r).lineTo(x - r, y).close();
      const auto path = diamond.detach();
      const auto draw = [&] {
        if (handle.diamond) canvas.drawPath(path, guide);
        else canvas.drawCircle(x, y, r, guide);
      };
      guide.setColor(handle.hovered ? SkColorSetRGB(240, 157, 80) : SK_ColorWHITE);
      draw();
      guide.setStrokeWidth(static_cast<float>(1.75 * device_scale));
      guide.setStyle(SkPaint::kStroke_Style);
      guide.setColor(handle.hovered ? SkColorSetRGB(172, 99, 39) : SkColorSetRGB(112, 116, 118));
      draw();
      guide.setStyle(SkPaint::kFill_Style);
    }
    guide.setStrokeWidth(static_cast<float>(device_scale));
    guide.setColor(SkColorSetARGB(165, 240, 145, 68));
    for (const auto& polygon : overlay.text_selection_polygons) {
      if (polygon.empty()) continue;
      SkPathBuilder path;
      for (std::size_t i = 0; i < polygon.size(); ++i) {
        const auto point = projection.world_to_physical(polygon[i]);
        if (i == 0) path.moveTo(static_cast<float>(point.x), static_cast<float>(point.y));
        else path.lineTo(static_cast<float>(point.x), static_cast<float>(point.y));
      }
      path.close(); canvas.drawPath(path.detach(), guide);
    }
    if (overlay.text_caret) {
      const auto a = projection.world_to_physical((*overlay.text_caret)[0]);
      const auto b = projection.world_to_physical((*overlay.text_caret)[1]);
      guide.setColor(SkColorSetRGB(24, 24, 24));
      canvas.drawLine(static_cast<float>(a.x), static_cast<float>(a.y),
          static_cast<float>(b.x), static_cast<float>(b.y), guide);
    }
  }
