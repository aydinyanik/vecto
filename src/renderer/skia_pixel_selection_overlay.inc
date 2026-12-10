  {
    const auto screen = [&](core::Point world) {
      const auto p = projection.world_to_physical(world);
      return SkPoint::Make(static_cast<float>(p.x), static_cast<float>(p.y));
    };
    const auto ants = [&](const SkPath& path) {
      SkPaint line;
      line.setAntiAlias(true);
      line.setStyle(SkPaint::kStroke_Style);
      line.setStrokeWidth(static_cast<float>(device_scale));
      line.setColor(SK_ColorWHITE);
      canvas.drawPath(path, line);
      const float intervals[]{static_cast<float>(4*device_scale), static_cast<float>(4*device_scale)};
      line.setPathEffect(SkDashPathEffect::Make(intervals, overlay.pixel_selection_dash_phase * static_cast<float>(device_scale)));
      line.setColor(SK_ColorBLACK);
      canvas.drawPath(path, line);
    };
    if (overlay.pixel_selection_display == core::PixelSelectionDisplay::marching_ants)
      draw_pixel_selection_ants(canvas, projection, overlay, device_scale);
    if (!overlay.pixel_selection_gesture.empty()) {
      SkPathBuilder builder;
      builder.moveTo(screen(overlay.pixel_selection_gesture.front()));
      for (std::size_t i = 1; i < overlay.pixel_selection_gesture.size(); ++i) builder.lineTo(screen(overlay.pixel_selection_gesture[i]));
      ants(builder.detach());
    }
    if (!overlay.pixel_selection_anchors.empty() || !overlay.pixel_selection_exclusions.empty()) {
      // Prompt markers, styled like the pixel transform handles.
      SkPaint marker;
      marker.setAntiAlias(true);
      marker.setStrokeWidth(static_cast<float>(device_scale));
      const auto radius = static_cast<float>(3 * device_scale);
      const auto draw = [&](const core::Point& world, bool square) {
        const auto p = screen(world);
        const auto box = SkRect::MakeLTRB(p.x() - radius, p.y() - radius, p.x() + radius, p.y() + radius);
        for (const bool fill : {true, false}) {
          marker.setStyle(fill ? SkPaint::kFill_Style : SkPaint::kStroke_Style);
          marker.setColor(fill ? SK_ColorWHITE : SkColorSetRGB(103, 181, 240));
          if (square) canvas.drawRect(box, marker);
          else canvas.drawCircle(p, radius, marker);
        }
      };
      for (const auto& p : overlay.pixel_selection_anchors) draw(p, true);
      for (const auto& p : overlay.pixel_selection_exclusions) draw(p, false);
    }
    if (overlay.fill_preview_contours) {
      struct FillPreviewCache {
        std::shared_ptr<const core::PixelSelectionContours> region, closures;
        core::AffineTransform to_world;
        core::AffineTransform world_to_physical;
        SkPath region_path, closure_path;
      };
      auto& cache = detail::render_caches().get<FillPreviewCache>();
      const auto origin = projection.world_to_physical({0, 0}), x = projection.world_to_physical({1, 0}),
                 y = projection.world_to_physical({0, 1});
      const core::AffineTransform world_to_physical{x.x - origin.x, x.y - origin.y, y.x - origin.x, y.y - origin.y,
                                                    origin.x, origin.y};
      if (cache.region != overlay.fill_preview_contours || cache.closures != overlay.fill_closure_contours ||
          cache.to_world != overlay.fill_preview_to_world || cache.world_to_physical != world_to_physical) {
        const auto build = [&](const core::PixelSelectionContours* contours) {
          SkPathBuilder builder(SkPathFillType::kEvenOdd);
          if (contours)
            for (const auto& ring : contours->paths) {
              if (ring.size() < 3) continue;
              builder.moveTo(screen(core::transform_point(overlay.fill_preview_to_world, ring.front())));
              for (std::size_t i = 1; i < ring.size(); ++i)
                builder.lineTo(screen(core::transform_point(overlay.fill_preview_to_world, ring[i])));
              builder.close();
            }
          return builder.detach();
        };
        cache = {overlay.fill_preview_contours, overlay.fill_closure_contours, overlay.fill_preview_to_world,
                 world_to_physical, build(overlay.fill_preview_contours.get()), build(overlay.fill_closure_contours.get())};
      }
      SkPaint tint;
      tint.setAntiAlias(true);
      const auto& c = overlay.fill_preview_color;
      tint.setColor(SkColor4f{static_cast<float>(c.red), static_cast<float>(c.green), static_cast<float>(c.blue), .45F},
                    nullptr);
      canvas.drawPath(cache.region_path, tint);
      if (overlay.fill_closure_contours) ants(cache.closure_path);
    }
    if (overlay.pixel_transform_handles) {
      const auto& h = *overlay.pixel_transform_handles;
      SkPaint line;
      line.setAntiAlias(true); line.setStyle(SkPaint::kStroke_Style);
      line.setColor(SkColorSetRGB(103,181,240)); line.setStrokeWidth(static_cast<float>(device_scale));
      for (std::size_t i = 0; i < 8; i += 2) canvas.drawLine(screen(h[i]), screen(h[(i+2)%8]), line);
      canvas.drawLine(screen(h[1]), screen(h[8]), line);
      const auto radius = static_cast<float>(3.5*device_scale);
      for (std::size_t i = 0; i < h.size(); ++i) {
        const auto p = screen(h[i]);
        line.setStyle(SkPaint::kFill_Style); line.setColor(SK_ColorWHITE);
        if (i == 8) canvas.drawCircle(p, radius, line);
        else canvas.drawRect(SkRect::MakeLTRB(p.x()-radius,p.y()-radius,p.x()+radius,p.y()+radius), line);
        line.setStyle(SkPaint::kStroke_Style); line.setColor(SkColorSetRGB(103,181,240));
        if (i == 8) canvas.drawCircle(p, radius, line);
        else canvas.drawRect(SkRect::MakeLTRB(p.x()-radius,p.y()-radius,p.x()+radius,p.y()+radius), line);
      }
    }
  }
