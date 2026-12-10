// Logical screen-space chrome is drawn directly into the existing Ganesh surface.
// No widget surface, second graphics context, offscreen image, or GPU readback.
if (overlay.spatial_move || overlay.view_orientation) {
  canvas.save();
  // Given in screen pixels (the canvas hit-tests them there): undo a turned view's
  // working-to-screen transform. A no-op for an upright view.
  canvas.resetMatrix();
  canvas.scale(static_cast<float>(device_scale),static_cast<float>(device_scale));
  SkPaint chrome; chrome.setAntiAlias(true);
  const auto polygon=[](const std::array<core::Point,4>& quad) {
    SkPathBuilder path;
    path.moveTo(static_cast<float>(quad[0].x),static_cast<float>(quad[0].y));
    for (unsigned i=1;i<4;++i) path.lineTo(static_cast<float>(quad[i].x),static_cast<float>(quad[i].y));
    path.close(); return path.detach();
  };
  const auto axis_label=[&](unsigned axis,double x,double y,float size=10) {
    // These three vector letters stay crisp on every platform without font lookup.
    static const std::array<SkPath,3> letters{
        SkParsePath::FromSVGString("M-3-4 3 4 M3-4-3 4").value_or(SkPath{}),
        SkParsePath::FromSVGString("M-3-4 0 0 3-4 M0 0v4").value_or(SkPath{}),
        SkParsePath::FromSVGString("M-3-4H3L-3 4H3").value_or(SkPath{})};
    auto ink=chrome; ink.setStyle(SkPaint::kStroke_Style); ink.setStrokeWidth(1.25F);
    ink.setStrokeCap(SkPaint::kRound_Cap); ink.setStrokeJoin(SkPaint::kRound_Join);
    canvas.save(); canvas.translate(static_cast<float>(x),static_cast<float>(y)); canvas.scale(size/10,size/10);
    canvas.drawPath(letters[axis],ink); canvas.restore();
  };
  if (overlay.spatial_move) {
    const auto& gizmo=*overlay.spatial_move;
    const std::array<SkColor,3> colors{SkColorSetRGB(235,83,83),SkColorSetRGB(104,202,103),SkColorSetRGB(86,151,244)};
    const SkColor active_color=SkColorSetRGB(255,206,89);
    const SkColor shadow_color=SkColorSetARGB(180,20,23,29);
    const auto origin_x=static_cast<float>(gizmo.origin.x),origin_y=static_cast<float>(gizmo.origin.y);
    const bool all=gizmo.mode==core::SpatialGizmoMode::all;
    const bool moves=all || gizmo.mode==core::SpatialGizmoMode::move;
    const bool rotates=all || gizmo.mode==core::SpatialGizmoMode::rotate;
    const bool scale_only=gizmo.mode==core::SpatialGizmoMode::scale;
    const bool scales=all || scale_only;
    const auto handle_color=[&](unsigned handle,SkColor color) {
      return overlay.spatial_move_handle==handle?active_color:color;
    };
    // Screen-space circles: view-axis rotation and, outside it, uniform scale.
    for (const auto& [radius,handle,width,shown]:std::array<std::tuple<double,unsigned,float,bool>,2>{{
             {gizmo.view_ring,core::kSpatialRotateView,1.75F,rotates},
             {gizmo.scale_ring,core::kSpatialScaleUniform,scale_only?1.75F:1.F,scales}}}) {
      if (!shown) continue;
      const bool active=overlay.spatial_move_handle==handle;
      chrome.setStyle(SkPaint::kStroke_Style);
      chrome.setStrokeWidth(width+2.5F); chrome.setColor(SkColorSetARGB(110,20,23,29));
      canvas.drawCircle(origin_x,origin_y,static_cast<float>(radius),chrome);
      chrome.setStrokeWidth(active?width+1:width);
      chrome.setColor(active?active_color:handle==core::kSpatialRotateView || scale_only?SkColorSetRGB(235,238,242):
          SkColorSetARGB(200,182,188,198));
      canvas.drawCircle(origin_x,origin_y,static_cast<float>(radius),chrome);
    }
    // Rotation rings: only their camera-facing halves.
    constexpr unsigned segments=core::SpatialMoveGizmo::kRingSegments;
    for (unsigned i=0;rotates && i<3;++i) {
      SkPathBuilder ring;
      bool open=false;
      for (unsigned k=0;k<=segments;++k) {
        const unsigned at=k%segments;
        if (!gizmo.ring_front[i][at]) { open=false; continue; }
        const auto point=gizmo.rings[i][at];
        if (open) ring.lineTo(static_cast<float>(point.x),static_cast<float>(point.y));
        else ring.moveTo(static_cast<float>(point.x),static_cast<float>(point.y));
        open=true;
      }
      const auto path=ring.detach();
      if (path.isEmpty()) continue;
      const bool active=overlay.spatial_move_handle==core::kSpatialRotateAxis+i;
      chrome.setStyle(SkPaint::kStroke_Style); chrome.setStrokeCap(SkPaint::kRound_Cap);
      chrome.setStrokeWidth(4.5F); chrome.setColor(shadow_color); canvas.drawPath(path,chrome);
      chrome.setStrokeWidth(active?3.F:2.F); chrome.setColor(active?active_color:colors[i]); canvas.drawPath(path,chrome);
      chrome.setStrokeCap(SkPaint::kButt_Cap);
    }
    // Plane handles: move in a plane, or scale in it on the Scale gizmo.
    for (unsigned i=0;(moves || scale_only) && i<3;++i) {
      const auto path=polygon(gizmo.planes[i]);
      const bool active=overlay.spatial_move_handle==(moves?i+4:core::kSpatialScalePlane+i);
      chrome.setStyle(SkPaint::kFill_Style); chrome.setColor(active?SkColorSetARGB(160,255,206,89):SkColorSetA(colors[2-i],55));
      canvas.drawPath(path,chrome);
      chrome.setStyle(SkPaint::kStroke_Style); chrome.setStrokeWidth(1);
      chrome.setColor(active?active_color:SkColorSetA(colors[2-i],175)); canvas.drawPath(path,chrome);
    }
    // Axes: arrows that move, or (Scale) lines ending in the scale boxes.
    for (unsigned i=0;(moves || scale_only) && i<3;++i) if (gizmo.visible[i]) {
      const auto a=gizmo.origin,b=gizmo.axes[i];
      const double length=std::hypot(b.x-a.x,b.y-a.y),x=(b.x-a.x)/length,y=(b.y-a.y)/length;
      const double inset=moves?8:5;
      chrome.setStyle(SkPaint::kStroke_Style); chrome.setStrokeWidth(5); chrome.setColor(shadow_color);
      canvas.drawLine(static_cast<float>(a.x),static_cast<float>(a.y),static_cast<float>(b.x-inset*x),static_cast<float>(b.y-inset*y),chrome);
      chrome.setStrokeWidth(2.5F);
      chrome.setColor(handle_color(moves?i+1:core::kSpatialScaleAxis+i,colors[i]));
      canvas.drawLine(static_cast<float>(a.x),static_cast<float>(a.y),static_cast<float>(b.x-inset*x),static_cast<float>(b.y-inset*y),chrome);
      if (moves) {
        SkPathBuilder head;
        head.moveTo(static_cast<float>(b.x),static_cast<float>(b.y));
        head.lineTo(static_cast<float>(b.x-12*x+5*y),static_cast<float>(b.y-12*y-5*x));
        head.lineTo(static_cast<float>(b.x-12*x-5*y),static_cast<float>(b.y-12*y+5*x)); head.close();
        chrome.setStyle(SkPaint::kFill_Style); canvas.drawPath(head.detach(),chrome);
      }
      chrome.setColor(colors[i]);
      axis_label(i,b.x+(moves?10:13)*x,b.y+(moves?10:13)*y);
    }
    // Axis scale handles: boxes on the arrows, or ending the Scale gizmo's axes.
    for (unsigned i=0;scales && i<3;++i) if (gizmo.visible[i]) {
      const float half=scale_only?5.5F:4.5F;
      const auto box=SkRect::MakeXYWH(static_cast<float>(gizmo.scales[i].x)-half,static_cast<float>(gizmo.scales[i].y)-half,
                                      2*half,2*half);
      chrome.setStyle(SkPaint::kFill_Style); chrome.setColor(handle_color(core::kSpatialScaleAxis+i,colors[i]));
      canvas.drawRect(box,chrome);
      chrome.setStyle(SkPaint::kStroke_Style); chrome.setStrokeWidth(1.25F); chrome.setColor(shadow_color); canvas.drawRect(box,chrome);
    }
    // The center: a free-move handle, or a plain pivot mark.
    const float dot=moves?5.F:3.F;
    chrome.setStyle(SkPaint::kFill_Style);
    chrome.setColor(moves?handle_color(core::kSpatialMoveFree,SkColorSetRGB(225,229,235)):SkColorSetRGB(225,229,235));
    canvas.drawCircle(origin_x,origin_y,dot,chrome);
    chrome.setStyle(SkPaint::kStroke_Style); chrome.setStrokeWidth(1.5F); chrome.setColor(SkColorSetRGB(32,35,42));
    canvas.drawCircle(origin_x,origin_y,dot,chrome);
  }
  if (overlay.view_orientation) {
    const auto& gizmo=*overlay.view_orientation;
    constexpr std::array<SkColor,3> colors{SkColorSetRGB(239,77,96),SkColorSetRGB(144,207,66),SkColorSetRGB(71,161,243)};
    // Depth-sorted axis ends, with no enclosing background or rectangular border.
    for (const auto& axis:gizmo.axes) {
      if (!gizmo.show_axes) break;
      const auto x=static_cast<float>(axis.center.x),y=static_cast<float>(axis.center.y);
      const auto color=axis.positive?colors[axis.axis]:SkColorSetA(colors[axis.axis],155);
      if (axis.positive) {
        chrome.setStyle(SkPaint::kStroke_Style); chrome.setStrokeWidth(2.5F); chrome.setColor(color);
        canvas.drawLine(static_cast<float>(gizmo.center.x),static_cast<float>(gizmo.center.y),x,y,chrome);
      }
      const float radius=axis.positive?11:8;
      chrome.setStyle(SkPaint::kFill_Style); chrome.setColor(color);
      canvas.drawCircle(x,y,radius,chrome);
      if (overlay.view_orientation_hover==axis.normal) {
        chrome.setStyle(SkPaint::kStroke_Style); chrome.setStrokeWidth(1.5F); chrome.setColor(SK_ColorWHITE);
        canvas.drawCircle(x,y,radius+1.5F,chrome);
      }
      if (axis.positive) {
        chrome.setStyle(SkPaint::kFill_Style); chrome.setColor(SkColorSetRGB(25,29,34));
        axis_label(axis.axis,axis.center.x,axis.center.y,10);
      }
    }
    // Puck chrome follows the UI theme through the display-only canvas palette.
    // Bytes pass straight through like the other chrome literals (no linearizing).
    const auto& palette=overlay.background_palette;
    const auto chrome_color=[](const core::Color& color) {
      const auto byte=[](double value) {
        return static_cast<U8CPU>(std::lround(std::clamp(value,0.0,1.0)*255.0));
      };
      return SkColorSetARGB(byte(color.alpha),byte(color.red),byte(color.green),byte(color.blue));
    };
    // Original Lucide SVG assets, embedded at build time and drawn by Ganesh.
    for (unsigned i=0;i<std::min<std::size_t>(gizmo.control_count,gizmo.controls.size());++i) {
      const auto p=gizmo.controls[i];
      const bool active=overlay.spatial_view_control==static_cast<core::SpatialViewControl>(i+1);
      chrome.setStyle(SkPaint::kFill_Style);
      // Engaged toggles (camera lock, path tracer, Local gizmo axes) share the lock's accent.
      const bool engaged=(i==3 && gizmo.camera_locked) || (i==4 && gizmo.path_tracer_on) || (i==5 && gizmo.gizmo_local);
      const bool unavailable=(i==3 && !gizmo.camera_available) || (i==4 && !gizmo.path_tracer_available);
      chrome.setColor(chrome_color(engaged?palette.view_control_engaged:
          active?palette.view_control_active:palette.view_control));
      canvas.drawCircle(static_cast<float>(p.x),static_cast<float>(p.y),15,chrome);
      canvas.save(); canvas.translate(static_cast<float>(p.x-10),static_cast<float>(p.y-10)); canvas.scale(20.F/24,20.F/24);
      chrome.setStyle(SkPaint::kStroke_Style); chrome.setStrokeWidth(2); chrome.setStrokeCap(SkPaint::kRound_Cap);
      chrome.setStrokeJoin(SkPaint::kRound_Join); const auto icon=chrome_color(engaged?palette.view_control_engaged_icon:palette.view_control_icon);
      chrome.setColor(unavailable?SkColorSetA(icon,90):icon);
      // Gizmo space: a globe for World axes, a box for the object's own (Local) axes.
      // View settings: a cogwheel.
      const unsigned symbol=i==3 && gizmo.camera_locked?4:i==4?5:i==5?(gizmo.gizmo_local?7:6):i==6?8:i;
      canvas.drawPath(detail::spatial_view_icon(symbol),chrome); canvas.restore();
    }
  }
  canvas.restore();
}
