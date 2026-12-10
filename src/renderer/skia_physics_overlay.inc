  if (!overlay.collision_shapes.empty() || !overlay.force_arrows.empty()) {
    SkPaint collision_paint;
    collision_paint.setAntiAlias(true);
    collision_paint.setColor(SkColorSetARGB(240, 70, 225, 175));
    collision_paint.setStyle(SkPaint::kStroke_Style);
    collision_paint.setStrokeWidth(static_cast<float>(1.5 * device_scale));
    const auto draw_line = [&](core::Point start, core::Point end) {
      const auto a = projection.world_to_physical(start);
      const auto b = projection.world_to_physical(end);
      canvas.drawLine(static_cast<float>(a.x), static_cast<float>(a.y),
                      static_cast<float>(b.x), static_cast<float>(b.y), collision_paint);
    };
    for (const auto& shape : overlay.collision_shapes) {
      for (std::size_t i = 0; i < shape.size(); ++i) {
        draw_line(shape[i], shape[(i + 1) % shape.size()]);
      }
    }
    collision_paint.setStrokeWidth(static_cast<float>(2.25 * device_scale));
    for (const auto& arrow : overlay.force_arrows) {
      draw_line(arrow[0], arrow[1]);
      draw_line(arrow[1], arrow[2]);
      draw_line(arrow[1], arrow[3]);
    }
  }

#include "skia_hinge_overlay.inc"
