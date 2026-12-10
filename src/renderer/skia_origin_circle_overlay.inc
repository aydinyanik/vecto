  if (overlay.origin_circle && overlay.show_handles) {
    constexpr SkColor accent = SkColorSetARGB(255, 212, 134, 67);
    const auto position = projection.world_to_physical(overlay.world_pivot);
    const float x = static_cast<float>(position.x), y = static_cast<float>(position.y);
    const float unit = static_cast<float>(device_scale);
    const float radius = static_cast<float>(kOriginCircleRadius) * unit;
    paint.setColor(accent);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(1.25F * unit);
    canvas.drawCircle(x, y, radius, paint);
    canvas.drawLine(x, y-radius, x, y-radius-19*unit, paint);
    const auto handle = [&](float hx, float hy, int index, bool square) {
      const float half = (square ? 4.5F : 5.5F) * unit;
      const auto bounds = SkRect::MakeLTRB(hx-half, hy-half, hx+half, hy+half);
      paint.setStyle(SkPaint::kFill_Style);
      paint.setColor(overlay.hovered_handle == index ? accent : SK_ColorWHITE);
      if (square) canvas.drawRect(bounds, paint);
      else canvas.drawCircle(hx, hy, half, paint);
      paint.setStyle(SkPaint::kStroke_Style);
      paint.setColor(accent);
      if (square) canvas.drawRect(bounds, paint);
      else canvas.drawCircle(hx, hy, half, paint);
    };
    handle(x, y-radius-24*unit, 8, false);
    if (overlay.origin_circle_scale) handle(x+radius, y, 3, true);
    paint.setColor(overlay.hovered_handle == 9 ? SK_ColorWHITE : accent);
    canvas.drawLine(x-8*unit, y, x+8*unit, y, paint);
    canvas.drawLine(x, y-8*unit, x, y+8*unit, paint);
    canvas.restore();
    return;
  }
