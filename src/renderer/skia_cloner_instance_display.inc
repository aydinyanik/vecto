    if (item.generated_instance &&
        (item.instance_viewport_display == core::ClonerViewportDisplay::bounds ||
         item.instance_viewport_display == core::ClonerViewportDisplay::points)) {
      paint.setAntiAlias(true);
      paint.setColor(SkColorSetARGB(230, 212, 134, 67));
      if (item.instance_viewport_display == core::ClonerViewportDisplay::bounds) {
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(static_cast<float>(1.5 / std::max(1.0e-9, projection.scale)));
        canvas.drawRect(SkRect::MakeXYWH(static_cast<float>(item.local_bounds.x),
                                        static_cast<float>(item.local_bounds.y),
                                        static_cast<float>(item.local_bounds.width),
                                        static_cast<float>(item.local_bounds.height)), paint);
      } else {
        paint.setStyle(SkPaint::kFill_Style);
        canvas.drawCircle(static_cast<float>(item.local_bounds.x + item.local_bounds.width * 0.5),
                          static_cast<float>(item.local_bounds.y + item.local_bounds.height * 0.5),
                          static_cast<float>(3.0 / std::max(1.0e-9, projection.scale)), paint);
      }
      ++metrics.draw_calls;
      canvas.restore();
      return;
    }
