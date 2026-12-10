  if (overlay.recording_path && overlay.recording_path->path) {
    const auto& recording=*overlay.recording_path;
    const auto physical=[&](const core::RecordingMotionPoint& p,bool clean) {
      const auto view=projection.world_to_physical(recording.position(p,clean));
      return SkPoint::Make(static_cast<float>(view.x),static_cast<float>(view.y));
    };
    paint.setStyle(SkPaint::kStroke_Style);
    for (bool clean:{false,true}) {
      paint.setColor(clean ? SkColorSetRGB(69,210,235) : SkColorSetARGB(190,170,170,170));
      paint.setStrokeWidth(static_cast<float>((clean ? 1.7 : 1.)*device_scale));
      SkPathBuilder line; bool open=false;
      for (const auto& point:recording.path->points) {
        if (point.input.status!=core::RecordingInputStatus::captured) { open=false; continue; }
        const auto p=physical(point,clean);
        if (!open || point.break_before) line.moveTo(p); else line.lineTo(p);
        open=true;
      }
      canvas.drawPath(line.detach(),paint);
    }
    // Down: filled orange; up: outlined orange. White diamonds are pins/corners.
    for (const auto& point:recording.path->points) {
      if (!point.anchor || point.input.status!=core::RecordingInputStatus::captured) continue;
      const auto p=physical(point,true); const float r=static_cast<float>(3.5*device_scale);
      const bool press=point.input.kind==core::RecordingInputKind::press;
      const bool release=point.input.kind==core::RecordingInputKind::release;
      paint.setColor(press || release ? SkColorSetRGB(255,175,64) : SkColorSetRGB(225,225,225));
      paint.setStyle(press ? SkPaint::kFill_Style : SkPaint::kStroke_Style);
      paint.setStrokeWidth(static_cast<float>(1.3*device_scale));
      if (press || release) canvas.drawCircle(p.x(),p.y(),r,paint);
      else {
        SkPathBuilder diamond; diamond.moveTo(p.x(),p.y()-r); diamond.lineTo(p.x()+r,p.y());
        diamond.lineTo(p.x(),p.y()+r); diamond.lineTo(p.x()-r,p.y()); diamond.close();
        canvas.drawPath(diamond.detach(),paint);
      }
    }
    const bool in_path=!recording.path->points.empty() &&
        recording.seconds>=recording.path->points.front().input.microseconds/1000000. &&
        recording.seconds<=recording.path->points.back().input.microseconds/1000000.;
    if (const auto current=in_path ? recording.path->at(recording.seconds) : std::nullopt) {
      const auto p=physical(*current,recording.cleaned);
      paint.setColor(SkColorSetRGB(255,255,255)); paint.setStyle(SkPaint::kStroke_Style);
      paint.setStrokeWidth(static_cast<float>(2*device_scale));
      canvas.drawCircle(p.x(),p.y(),static_cast<float>(6*device_scale),paint);
    }
  }
