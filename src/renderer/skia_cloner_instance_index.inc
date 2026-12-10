    if (item.generated_instance && item.instance_show_index) {
      const std::string label = std::to_string(item.instance_index);
      SkFont font(nullptr, static_cast<float>(11.0 / std::max(1.0e-9, projection.scale)));
      paint.setStyle(SkPaint::kFill_Style);
      paint.setColor(SkColorSetARGB(255, 212, 134, 67));
      canvas.drawSimpleText(label.data(), label.size(), SkTextEncoding::kUTF8,
          static_cast<float>(item.local_bounds.x),
          static_cast<float>(item.local_bounds.y - 3.0 / std::max(1.0e-9, projection.scale)),
          font, paint);
      ++metrics.draw_calls;
    }
