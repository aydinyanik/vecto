  for(const auto& hinge:overlay.hinges) {
    SkPaint paint;paint.setAntiAlias(true);paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>((hinge.selected?2:1.3)*device_scale));
    paint.setColor(SkColorSetARGB(245,hinge.selected?255:70,hinge.selected?195:225,hinge.selected?90:175));
    if(hinge.broken)paint.setColor(SkColorSetARGB(245,245,90,75));
    const auto a=projection.world_to_physical(hinge.a),b=projection.world_to_physical(hinge.b);
    const float radius=static_cast<float>((hinge.selected?7:5)*device_scale);
    if(!hinge.broken)canvas.drawLine(float(a.x),float(a.y),float(b.x),float(b.y),paint);
    else {
      const float x=float((a.x+b.x)/2),y=float((a.y+b.y)/2),r=5*float(device_scale);
      canvas.drawLine(x-r,y-r,x+r,y+r,paint);canvas.drawLine(x-r,y+r,x+r,y-r,paint);
    }
    canvas.drawCircle(float(a.x),float(a.y),radius,paint);
    canvas.drawRect(SkRect::MakeLTRB(float(b.x)-radius,float(b.y)-radius,float(b.x)+radius,float(b.y)+radius),paint);
    if(!hinge.broken&&(hinge.kind==core::ConstraintKind::spring||hinge.kind==core::ConstraintKind::target_spring)) {
      const double dx=b.x-a.x,dy=b.y-a.y,length=std::hypot(dx,dy);
      if(length>1) {
        SkPathBuilder spring;spring.moveTo(float(a.x),float(a.y));
        for(int i=1;i<16;++i) {
          const double amplitude=(i%2?4:-4)*device_scale;
          spring.lineTo(float(a.x+dx*i/16-dy/length*amplitude),float(a.y+dy*i/16+dx/length*amplitude));
        }
        spring.lineTo(float(b.x),float(b.y));canvas.drawPath(spring.detach(),paint);
      }
    }
    if(hinge.kind==core::ConstraintKind::tether||hinge.kind==core::ConstraintKind::distance||hinge.kind==core::ConstraintKind::spring) {
      const auto rest=projection.world_to_physical(hinge.rest);
      canvas.drawCircle(float(rest.x),float(rest.y),3*float(device_scale),paint);
    }
    if(hinge.kind==core::ConstraintKind::slider||hinge.kind==core::ConstraintKind::suspension) {
      const auto lower=projection.world_to_physical(hinge.rail_lower),upper=projection.world_to_physical(hinge.rail_upper);
      canvas.drawLine(float(lower.x),float(lower.y),float(upper.x),float(upper.y),paint);
      if(hinge.limited)for(const auto p:{lower,upper}) {
        const auto dx=-std::sin(hinge.axis)*8*device_scale,dy=std::cos(hinge.axis)*8*device_scale;
        canvas.drawLine(float(p.x-dx),float(p.y-dy),float(p.x+dx),float(p.y+dy),paint);
      }
    }
    if(hinge.kind==core::ConstraintKind::suspension)
      canvas.drawCircle(float(b.x),float(b.y),radius*1.8f,paint);
    if(hinge.motor_active) {
      const double direction=hinge.motor_command>=0?1:-1;
      const double angle=hinge.kind==core::ConstraintKind::slider?hinge.axis:0;
      const float dx=float(std::cos(angle)*direction*22*device_scale),dy=float(std::sin(angle)*direction*22*device_scale);
      const float x=float(b.x),y=float(b.y)-radius*2;
      canvas.drawLine(x,y,x+dx,y+dy,paint);
      canvas.drawLine(x+dx,y+dy,x+dx*.7f-dy*.2f,y+dy*.7f+dx*.2f,paint);
      canvas.drawLine(x+dx,y+dy,x+dx*.7f+dy*.2f,y+dy*.7f-dx*.2f,paint);
      if(hinge.motor_saturated)canvas.drawRect(SkRect::MakeLTRB(x-3,y-3,x+3,y+3),paint);
    }
    if(hinge.kind==core::ConstraintKind::weld) {
      canvas.drawLine(float(a.x-radius),float(a.y-radius),float(a.x+radius),float(a.y+radius),paint);
      canvas.drawLine(float(a.x-radius),float(a.y+radius),float(a.x+radius),float(a.y-radius),paint);
    }
    if(hinge.kind==core::ConstraintKind::hinge&&hinge.limited)for(double stop:{hinge.lower,hinge.upper}) {
      const double angle=hinge.axis+stop*std::numbers::pi/180;
      canvas.drawLine(float(a.x),float(a.y),float(a.x+std::cos(angle)*25*device_scale),
          float(a.y+std::sin(angle)*25*device_scale),paint);
    }
  }
