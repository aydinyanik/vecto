  const auto draw_page_guides=[&](const auto& guides,SkColor color) {
    SkPaint paint; paint.setAntiAlias(true); paint.setStyle(SkPaint::kStroke_Style);
    paint.setColor(color); paint.setStrokeWidth(static_cast<float>(device_scale));
    const SkScalar dash[]{static_cast<SkScalar>(4*device_scale),static_cast<SkScalar>(3*device_scale)};
    paint.setPathEffect(SkDashPathEffect::Make(SkSpan<const SkScalar>(dash,2),0));
    for(const auto& quad:guides) {
      SkPathBuilder path;
      for(std::size_t i=0;i<4;++i) {
        const auto point=projection.world_to_physical(quad[i]);
        if(i==0) path.moveTo(static_cast<float>(point.x),static_cast<float>(point.y));
        else path.lineTo(static_cast<float>(point.x),static_cast<float>(point.y));
      }
      path.close(); canvas.drawPath(path.detach(),paint);
    }
  };
  draw_page_guides(overlay.artboard_bleed_guides,SkColorSetARGB(210,200,120,105));
  draw_page_guides(overlay.artboard_margin_guides,SkColorSetARGB(210,114,142,175));
