  if (overlay.show_point_cloud && overlay.point_cloud_points) {
    struct MarkerBatch {std::vector<SkPoint> points;SkColor4f color{};float size{};};
    std::map<std::array<float,5>,MarkerBatch> batches;
    SkIRect clip=SkIRect::MakeWH(pixel_width,pixel_height);if(!clip.intersect(canvas.getLocalClipBounds().roundOut()))clip.setEmpty();
    for(const auto& point:*overlay.point_cloud_points) {
      const auto physical=projection.world_to_physical(point.world);
      const float x=static_cast<float>(physical.x),y=static_cast<float>(physical.y);
      const float size=static_cast<float>((point.size>0?point.size:overlay.point_cloud_size)*device_scale);
      const float sx=std::clamp(static_cast<float>(point.scale.x),0.0f,64.0f),sy=std::clamp(static_cast<float>(point.scale.y),0.0f,64.0f);
      const float radius=size*std::max(sx,sy)*.5f;
      if(x<clip.left()-radius-32||x>clip.right()+radius+32||y<clip.top()-radius-32||y>clip.bottom()+radius+32)continue;
      auto color=point.color.value_or(overlay.point_cloud_color);
      // Overlays are drawn after display conversion, so use encoded display
      // RGB rather than linear working RGB. Value shading is viewport-only.
      color=core::color_in_space(color,core::ColorSpace::srgb);
      const float value_shade=static_cast<float>(.2+.8*std::clamp(point.value,0.,1.));
      const SkColor4f rendered{static_cast<float>(color.red)*value_shade,
          static_cast<float>(color.green)*value_shade,static_cast<float>(color.blue)*value_shade,
          static_cast<float>(color.alpha)};
      if(color.alpha<=0)continue;
      const auto direction=projection.world_to_physical(point.direction_world);
      const float angle=std::atan2(static_cast<float>(direction.y-physical.y),static_cast<float>(direction.x-physical.x));
      if(std::abs(sx-sy)<.001f) {
        const auto width=std::clamp(std::lround(size*sx*16),0L,65535L);
        const std::array key{rendered.fR,rendered.fG,rendered.fB,rendered.fA,float(width)};
        auto& batch=batches[key];batch.color=rendered;batch.size=float(width)/16;batch.points.push_back({x,y});
      } else {
        canvas.save();canvas.translate(x,y);canvas.rotate(angle*180.0f/3.14159265f);
        paint.setStyle(SkPaint::kFill_Style);paint.setColor(rendered);
        canvas.drawOval(SkRect::MakeLTRB(-size*sx*.5f,-size*sy*.5f,size*sx*.5f,size*sy*.5f),paint);canvas.restore();
      }
      if(point.show_orientation||overlay.point_cloud_show_orientation) {
        const float length=std::max(8.0f,float((point.size>0?point.size:overlay.point_cloud_size)*3))*float(device_scale)*sx;
        const float dx=std::cos(angle),dy=std::sin(angle),tx=x+dx*length,ty=y+dy*length;
        paint.setColor(rendered);paint.setStyle(SkPaint::kStroke_Style);paint.setStrokeWidth(float(device_scale));
        canvas.drawLine(x,y,tx,ty,paint);
        const float head=4*float(device_scale);canvas.drawLine(tx,ty,tx-(dx*.85f+dy*.52f)*head,ty-(dy*.85f-dx*.52f)*head,paint);
        canvas.drawLine(tx,ty,tx-(dx*.85f-dy*.52f)*head,ty-(dy*.85f+dx*.52f)*head,paint);
      }
    }
    paint.setStyle(SkPaint::kStroke_Style);paint.setStrokeCap(SkPaint::kRound_Cap);
    for(const auto& [key,batch]:batches) {
      if(batch.size<=0)continue;paint.setColor(batch.color);paint.setStrokeWidth(batch.size);
      canvas.drawPoints(SkCanvas::kPoints_PointMode,SkSpan<const SkPoint>{batch.points.data(),batch.points.size()},paint);
    }
  }
  if (overlay.show_point_cloud_brush) {
    const auto center_value = projection.world_to_physical(
        overlay.point_cloud_brush_center);
    const SkPoint brush_center = SkPoint::Make(
        static_cast<float>(center_value.x), static_cast<float>(center_value.y));
    const auto mode = overlay.point_cloud_brush_mode;
    const SkColor brush_color = mode == core::PointCloudBrushMode::erase
        ? SkColorSetARGB(230, 232, 104, 116)
        : mode == core::PointCloudBrushMode::grab
            ? SkColorSetARGB(235, 243, 166, 90)
        : mode == core::PointCloudBrushMode::relax
            ? SkColorSetARGB(235, 140, 125, 224)
        : mode == core::PointCloudBrushMode::orient
            ? SkColorSetARGB(235, 237, 190, 85)
        : mode == core::PointCloudBrushMode::value
            ? SkColorSetARGB(235, 94, 154, 230)
            : SkColorSetARGB(235, 103, 181, 166);
    paint.setColor(brush_color);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(1.25 * device_scale));
    if (mode == core::PointCloudBrushMode::place ||
        mode == core::PointCloudBrushMode::draw) {
      const float half = static_cast<float>(8.0 * device_scale);
      canvas.drawLine(brush_center.x() - half, brush_center.y(),
                      brush_center.x() + half, brush_center.y(), paint);
      canvas.drawLine(brush_center.x(), brush_center.y() - half,
                      brush_center.x(), brush_center.y() + half, paint);
    } else if (!overlay.point_cloud_brush_outline.empty()) {
      SkPathBuilder outline;
      for (std::size_t index = 0; index < overlay.point_cloud_brush_outline.size(); ++index) {
        const auto physical = projection.world_to_physical(
            overlay.point_cloud_brush_outline[index]);
        if (index == 0) outline.moveTo(static_cast<float>(physical.x),
                                      static_cast<float>(physical.y));
        else outline.lineTo(static_cast<float>(physical.x),
                            static_cast<float>(physical.y));
      }
      outline.close();
      const auto outline_path = outline.detach();
      paint.setStyle(SkPaint::kFill_Style);
      if (const auto fill = overlay.point_cloud_brush_fill; fill && mode != core::PointCloudBrushMode::erase)
        paint.setColor(SkColorSetARGB(static_cast<U8CPU>(std::lround(fill->alpha * .5)), fill->red, fill->green, fill->blue));
      else paint.setColor(mode == core::PointCloudBrushMode::erase
          ? SkColorSetARGB(20, 232, 104, 116)
          : SkColorSetARGB(18, 103, 181, 166));
      canvas.drawPath(outline_path, paint);
      paint.setStyle(SkPaint::kStroke_Style); paint.setColor(brush_color);
      canvas.drawPath(outline_path, paint);
    }
    if (overlay.paint_line_preview.size() > 1) {
      SkPathBuilder line;
      for (std::size_t index = 0; index < overlay.paint_line_preview.size(); ++index) {
        const auto physical = projection.world_to_physical(overlay.paint_line_preview[index]);
        if (index == 0) line.moveTo(static_cast<float>(physical.x), static_cast<float>(physical.y));
        else line.lineTo(static_cast<float>(physical.x), static_cast<float>(physical.y));
      }
      line.close();
      paint.setStyle(SkPaint::kStroke_Style);
      paint.setColor(brush_color);
      canvas.drawPath(line.detach(), paint);
    }
  }
