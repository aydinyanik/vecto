  if (overlay.pencil_preview)
    detail::draw_pencil_preview(canvas, *overlay.pencil_preview, projection,
                                device_scale);
  for (const auto& cleanup : overlay.pencil_cleanup_preview)
    detail::draw_pencil_preview(canvas, cleanup, projection, device_scale);
  if (overlay.show_path_nodes) {
    if (overlay.pen_preview)
      detail::draw_pen_preview(canvas, *overlay.pen_preview, projection, device_scale);
    constexpr SkColor accent = SkColorSetARGB(255, 212, 134, 67);
    constexpr SkColor white = SK_ColorWHITE;
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(1.0 * device_scale));
    paint.setColor(SkColorSetARGB(210, 212, 134, 67));
    for (const auto& node : overlay.path_nodes) {
      const auto anchor_value = projection.world_to_physical(node.anchor);
      const SkPoint anchor = SkPoint::Make(static_cast<float>(anchor_value.x),
                                           static_cast<float>(anchor_value.y));
      const auto draw_handle_line = [&](const std::optional<core::Point>& world) {
        if (!world) return;
        const auto value = projection.world_to_physical(*world);
        canvas.drawLine(anchor, SkPoint::Make(static_cast<float>(value.x),
                                              static_cast<float>(value.y)), paint);
      };
      if (node.selected) {
        draw_handle_line(node.incoming);
        draw_handle_line(node.outgoing);
      }
    }
    const float handle_radius = static_cast<float>(3.5 * device_scale);
    for (const auto& node : overlay.path_nodes) {
      if (!node.selected) continue;
      for (const auto& world : {node.incoming, node.outgoing}) {
        if (!world) continue;
        const auto value = projection.world_to_physical(*world);
        paint.setStyle(SkPaint::kFill_Style); paint.setColor(white);
        canvas.drawCircle(static_cast<float>(value.x), static_cast<float>(value.y),
                          handle_radius, paint);
        paint.setStyle(SkPaint::kStroke_Style); paint.setColor(accent);
        paint.setStrokeWidth(static_cast<float>(1.25 * device_scale));
        canvas.drawCircle(static_cast<float>(value.x), static_cast<float>(value.y),
                          handle_radius, paint);
      }
    }
    // The anchor or handle under the Node/Pen pointer is drawn larger with a tinted fill.
    const auto draw_hovered = [&] {
      constexpr SkColor tint = SkColorSetARGB(255, 245, 212, 182);
      paint.setStrokeWidth(static_cast<float>(2.0 * device_scale));
      for (const auto& node : overlay.path_nodes) {
        if (node.hovered) {
          const auto value = projection.world_to_physical(node.anchor);
          const float x = static_cast<float>(value.x), y = static_cast<float>(value.y);
          const float half = static_cast<float>(6.5 * device_scale);
          for (const auto style : {SkPaint::kFill_Style, SkPaint::kStroke_Style}) {
            paint.setStyle(style);
            paint.setColor(style == SkPaint::kStroke_Style ? accent : node.selected ? accent : tint);
            if (node.live_corner) canvas.drawCircle(x, y, half, paint);
            else canvas.drawRect(SkRect::MakeLTRB(x - half, y - half, x + half, y + half), paint);
          }
        }
        for (const auto& [world, hovered] : {std::pair{node.incoming, node.incoming_hovered},
                                             std::pair{node.outgoing, node.outgoing_hovered}}) {
          if (!hovered || !world) continue;
          const auto value = projection.world_to_physical(*world);
          for (const auto style : {SkPaint::kFill_Style, SkPaint::kStroke_Style}) {
            paint.setStyle(style);
            paint.setColor(style == SkPaint::kStroke_Style ? accent : tint);
            canvas.drawCircle(static_cast<float>(value.x), static_cast<float>(value.y),
                              static_cast<float>(5.0 * device_scale), paint);
          }
        }
      }
    };
    if (overlay.show_point_selection_tag && detail::draw_point_selection_tag_nodes(
        canvas, overlay.path_nodes, projection, device_scale)) {
      draw_hovered(); canvas.restore(); return;
    }
    const float anchor_half = static_cast<float>(4.5 * device_scale);
    for (const auto& node : overlay.path_nodes) {
      const auto value = projection.world_to_physical(node.anchor);
      const SkRect box = SkRect::MakeLTRB(static_cast<float>(value.x) - anchor_half,
          static_cast<float>(value.y) - anchor_half, static_cast<float>(value.x) + anchor_half, static_cast<float>(value.y) + anchor_half);
      const auto draw_node = [&] { if (node.live_corner) canvas.drawCircle(
          static_cast<float>(value.x), static_cast<float>(value.y), anchor_half, paint); else canvas.drawRect(box, paint); };
      constexpr auto member = SkColorSetARGB(255, 93, 219, 236);
      paint.setStyle(SkPaint::kFill_Style);
      paint.setColor(node.selected ? accent : node.tag_member ? member : white);
      draw_node(); paint.setStyle(SkPaint::kStroke_Style);
      paint.setColor(node.tag_member && !node.selected ? member : accent);
      paint.setStrokeWidth(static_cast<float>(1.5 * device_scale)); draw_node();
    }
    draw_hovered();
    canvas.restore();
    return;
  }
