  if (overlay.show_effect_handles && overlay.effect_is_corner_pin) {
    const auto pixel = [&](core::Point p) {
      const auto v = projection.world_to_physical(p); return SkPoint::Make(float(v.x), float(v.y));
    };
    const auto color = [](const core::Color& c) {
      const auto byte = [](double v) { return static_cast<U8CPU>(std::lround(std::clamp(v,0.,1.)*255)); };
      return SkColorSetARGB(byte(c.alpha),byte(c.red),byte(c.green),byte(c.blue));
    };
    const auto& palette = overlay.background_palette;
    paint.setStyle(SkPaint::kStroke_Style); paint.setStrokeWidth(float(device_scale));
    paint.setColor(color(palette.view_control_icon));
    for (unsigned i = 0; i < 4; ++i) canvas.drawLine(pixel(overlay.effect_quad[i]), pixel(overlay.effect_quad[(i+1)%4]), paint);
    const auto count = std::min<std::size_t>(overlay.effect_handle_count, overlay.effect_handles.size());
    for (std::size_t i = 0; i < count; ++i)
      detail::draw_parameter_handle(canvas, pixel(overlay.effect_handles[i]), ParameterHandleSymbol::none, device_scale,
          overlay.effect_handles_read_only ? SK_ColorTRANSPARENT
              : color(overlay.effect_hovered_handle == i+1 ? palette.view_control_active : palette.view_control),
          color(palette.view_control_icon));
  } else if (overlay.show_effect_handles && overlay.effect_is_transition) {
    const auto pixel = [&](core::Point p) {
      const auto v = projection.world_to_physical(p);
      return SkPoint::Make(static_cast<float>(v.x),static_cast<float>(v.y));
    };
    paint.setStyle(SkPaint::kStroke_Style); paint.setStrokeWidth(static_cast<float>(device_scale));
    paint.setColor(detail::parameter_palette_color(overlay.background_palette.view_control_icon));
    const auto count=std::min<std::size_t>(overlay.effect_handle_count,overlay.effect_handles.size());
    for (std::size_t i=0;i<count;++i) canvas.drawLine(pixel(overlay.effect_anchor),pixel(overlay.effect_handles[i]),paint);
    for (std::size_t i=0;i<count;++i)
      detail::draw_themed_parameter_handle(canvas,pixel(overlay.effect_handles[i]),overlay.effect_symbols[i],device_scale,
          overlay.background_palette,overlay.effect_hovered_handle==i+1,overlay.effect_handles_read_only);
  } else if (overlay.show_effect_handles && overlay.effect_is_projected) {
    const auto pixel = [&](core::Point p) {
      const auto v = projection.world_to_physical(p);
      return SkPoint::Make(static_cast<float>(v.x), static_cast<float>(v.y));
    };
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(1.5 * device_scale));
    paint.setColor(SkColorSetARGB(220, 212, 134, 67));
    for (std::size_t i = 0; i < 4; ++i)
      canvas.drawLine(pixel(overlay.effect_quad[i]), pixel(overlay.effect_quad[(i + 1) % 4]), paint);
    if (overlay.effect_projected_silhouette) {
      canvas.drawLine(pixel(overlay.effect_handles[0]), pixel(overlay.effect_anchor), paint);
    } else {
      canvas.drawLine(pixel(overlay.effect_handles[0]), pixel(overlay.effect_handles[1]), paint);
      canvas.drawLine(pixel(overlay.effect_handles[1]), pixel(overlay.effect_anchor), paint);
    }
    canvas.drawLine(pixel(overlay.effect_anchor), pixel(overlay.effect_handles[2]), paint);
    canvas.drawLine(pixel(overlay.effect_handles[2]), pixel(overlay.effect_handles[3]), paint);
    canvas.drawLine(pixel(overlay.effect_anchor), pixel(overlay.effect_handles[4]), paint);
    constexpr std::array symbols{ParameterHandleSymbol::light, ParameterHandleSymbol::anchor,
        ParameterHandleSymbol::height, ParameterHandleSymbol::rotation,
        ParameterHandleSymbol::rotation};
    const auto count = std::min<std::size_t>(overlay.effect_handle_count, symbols.size());
    for (std::size_t i = 0; i < count; ++i) {
      if (overlay.effect_projected_silhouette && i == 1) continue;
      detail::draw_parameter_handle(canvas, pixel(overlay.effect_handles[i]), symbols[i], device_scale,
          overlay.effect_hovered_handle == i + 1 ? SkColorSetRGB(212,134,67) : SK_ColorWHITE);
    }
  } else if (overlay.show_effect_handles && overlay.effect_has_radius) {
    const auto pixel = [&](core::Point p) {
      const auto v = projection.world_to_physical(p); return SkPoint::Make(float(v.x), float(v.y));
    };
    const auto color = [](const core::Color& c) {
      const auto byte = [](double v) { return static_cast<U8CPU>(std::lround(std::clamp(v,0.,1.)*255)); };
      return SkColorSetARGB(byte(c.alpha),byte(c.red),byte(c.green),byte(c.blue));
    };
    const auto& palette = overlay.background_palette;
    const auto center = overlay.effect_handles[0], radius = overlay.effect_handles[1], y = overlay.effect_radius_y;
    paint.setStyle(SkPaint::kStroke_Style); paint.setStrokeWidth(float(device_scale)); paint.setColor(color(palette.view_control_icon));
    auto previous = pixel(radius);
    for (unsigned i = 1; i <= 64; ++i) {
      const double angle = 2*std::numbers::pi*i/64;
      const auto next = pixel({center.x + std::cos(angle)*(radius.x-center.x) + std::sin(angle)*(y.x-center.x),
          center.y + std::cos(angle)*(radius.y-center.y) + std::sin(angle)*(y.y-center.y)});
      canvas.drawLine(previous, next, paint); previous = next;
    }
    canvas.drawLine(pixel(center), pixel(radius), paint);
    if (overlay.effect_handle_count > 2) canvas.drawLine(pixel(center), pixel(overlay.effect_handles[2]), paint);
    constexpr std::array symbols{ParameterHandleSymbol::axes_xy, ParameterHandleSymbol::radius, ParameterHandleSymbol::rotation};
    for (std::size_t i = 0; i < std::min<std::size_t>(overlay.effect_handle_count, symbols.size()); ++i)
      detail::draw_parameter_handle(canvas, pixel(overlay.effect_handles[i]), symbols[i], device_scale,
          color(overlay.effect_hovered_handle == i+1 ? palette.view_control_active : palette.view_control), color(palette.view_control_icon));
  } else if (overlay.show_effect_handles && overlay.effect_is_lens_flare && overlay.effect_handle_count >= 3) {
    const auto to_sk = [&](core::Point world) {
      const auto physical = projection.world_to_physical(world);
      return SkPoint::Make(static_cast<float>(physical.x), static_cast<float>(physical.y));
    };
    const auto light = to_sk(overlay.effect_handles[0]);
    const auto ring = to_sk(overlay.effect_handles[1]);
    const auto center = to_sk(overlay.effect_handles[2]);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(1.25 * device_scale));
    paint.setColor(SkColorSetARGB(200, 212, 134, 67));
    const float intervals[]{static_cast<float>(6.0 * device_scale), static_cast<float>(4.0 * device_scale)};
    paint.setPathEffect(SkDashPathEffect::Make(intervals, 0.0F));
    canvas.drawLine(to_sk(overlay.effect_axis[0]), to_sk(overlay.effect_axis[1]), paint);
    canvas.drawCircle(light, SkPoint::Distance(light, ring), paint);
    paint.setPathEffect(nullptr);
    for (const auto& marker : overlay.effect_markers)
      canvas.drawCircle(to_sk(marker), static_cast<float>(3.5 * device_scale), paint);
    // Bright Spots (LF-4b): a ring per detected spot over a dark halo, so it reads on
    // the bright spot itself; spots past Min Spacing or Max Lights are smaller and faint.
    for (const auto& spot : overlay.effect_spot_markers) {
      const auto at = to_sk(spot.position);
      const auto radius = static_cast<float>((spot.dimmed ? 4.5 : 6.0) * device_scale);
      paint.setColor(SkColorSetARGB(spot.dimmed ? 110 : 140, 0, 0, 0));
      paint.setStrokeWidth(static_cast<float>(3.0 * device_scale));
      canvas.drawCircle(at, radius, paint);
      paint.setColor(SkColorSetARGB(spot.dimmed ? 150 : 235, 212, 134, 67));
      paint.setStrokeWidth(static_cast<float>(1.25 * device_scale));
      canvas.drawCircle(at, radius, paint);
    }
    paint.setColor(SkColorSetARGB(200, 212, 134, 67));
    const std::array<ParameterHandleSymbol, 3> symbols{ParameterHandleSymbol::light, ParameterHandleSymbol::radius,
                                                       ParameterHandleSymbol::anchor};
    const std::array<SkPoint, 3> points{light, ring, center};
    for (std::size_t index = 0; index < points.size(); ++index)
      detail::draw_parameter_handle(canvas, points[index], symbols[index], device_scale,
          overlay.effect_hovered_handle == index + 1 ? SkColorSetRGB(212, 134, 67) : SK_ColorWHITE);
  } else if (overlay.show_effect_handles) {
    const std::size_t count = std::min<std::size_t>(
        overlay.effect_handle_count, overlay.effect_handles.size());
    const auto anchor_physical = projection.world_to_physical(overlay.effect_anchor);
    SkPoint previous = SkPoint::Make(static_cast<float>(anchor_physical.x),
                                     static_cast<float>(anchor_physical.y));
    std::array<SkPoint, 2> handles{};
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(1.5 * device_scale));
    paint.setColor(SkColorSetARGB(220, 212, 134, 67));
    for (std::size_t index = 0; index < count; ++index) {
      const auto physical = projection.world_to_physical(overlay.effect_handles[index]);
      handles[index] = SkPoint::Make(static_cast<float>(physical.x),
                                     static_cast<float>(physical.y));
      canvas.drawLine(previous, handles[index], paint);
      previous = handles[index];
    }
    for (std::size_t index = 0; index < count; ++index) {
      const bool offset = overlay.effect_is_center || (overlay.effect_is_shadow && index == 0);
      const std::int16_t ordinal = offset ? static_cast<std::int16_t>(15 + index) : 16;
      detail::draw_parameter_handle(canvas,handles[index],offset ? ParameterHandleSymbol::axes_xy
          : ParameterHandleSymbol::radius,device_scale,
          overlay.hovered_handle == ordinal ? SkColorSetRGB(212,134,67) : SK_ColorWHITE);
    }
  }
