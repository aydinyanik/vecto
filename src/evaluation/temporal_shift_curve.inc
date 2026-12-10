// Reuse canonical primitive geometry and the shared sampled transform chain.
// Closed constant-topology paths share one time/geometry program across all
// fills and centered strokes. Materials are retained separately from coverage.
struct TemporalCurveSource {
  std::optional<PrimitiveIntent> primitive;
  std::array<const AnimationTrack*,2> dimensions{};
  std::shared_ptr<const DrawItem> input;
  std::shared_ptr<const TemporalCubics> fixed_curves;
  bool round_joins{true};
  double radius{};
};

std::optional<TemporalCurveSource> temporal_curve_source(const Document& document,
    const EchoRequest& request,std::vector<TemporalTransformNode>& nodes) {
  TemporalCurveSource source;
  if (!temporal_transform_source(document,request,nodes,&source.dimensions)) return {};
  if (source.dimensions[0] || source.dimensions[1]) {
    const auto* primitive=document.find_primitive(request.owner->owner);
    if (!primitive) return {};
    source.primitive=*primitive;
  }
  auto input=std::make_shared<DrawItem>(*request.owner);
  if (!truncate_echo_input(*input,*request.effect)) return {};
  // Specialized native-stroke domains need their evaluated mapping bounds;
  // canonical path bounds alone cannot reconstruct those changing domains.
  if (source.primitive && input->local_bounds!=input->path->bounds) return {};
  bool found{};
  const auto take=[&](const auto& entry) {
    found=true;
    if (entry.kind==AppearanceEntryKind::fill) return true;
    if (entry.stroke_alignment!=StrokeAlignment::center || !entry.dash_pattern.empty() ||
        !entry.stroke_width_profile.empty() || !entry.source_pressure_profile.empty() || entry.stroke_width<=0) return false;
    source.round_joins&=entry.stroke_join==StrokeJoin::round;
    source.radius=std::max(source.radius,entry.stroke_width*.5);return true;
  };
  for (const auto& entry:input->appearance_program) if (!entry.tag && !take(entry)) return {};
  for (const auto& style:input->style_program) for (const auto& entry:style.entries) if (!take(entry)) return {};
  if (!found) return {};
  source.input=std::move(input);return source;
}

std::shared_ptr<const TemporalCubics> temporal_cubics(const CanonicalPath& path,bool round_joins) {
  auto result=std::make_shared<TemporalCubics>();result->reserve(path.elements.size());
  Point current{},start{};std::size_t contour{};bool open{};
  const auto smooth=[](const auto& a,const auto& b) {
    const Point x{a[3].x-a[2].x,a[3].y-a[2].y},y{b[1].x-b[0].x,b[1].y-b[0].y};
    const double lengths=std::hypot(x.x,x.y)*std::hypot(y.x,y.y);
    return lengths<1.e-20 || (x.x*y.x+x.y*y.y>=0 && std::abs(x.x*y.y-x.y*y.x)<=lengths*1.e-5);
  };
  const auto append=[&](std::array<Point,4> cubic) {
    if (!round_joins && result->size()>contour && !smooth(result->back(),cubic)) return false;
    result->push_back(cubic);current=cubic[3];return result->size()<=2048;
  };
  const auto line=[&](Point end) {
    return append({current,{std::lerp(current.x,end.x,1./3),std::lerp(current.y,end.y,1./3)},
        {std::lerp(current.x,end.x,2./3),std::lerp(current.y,end.y,2./3)},end});
  };
  for (const auto& element:path.elements) {
    switch (element.verb) {
      case PathVerb::move:
        if (open) return {};
        current=start=element.points[0];contour=result->size();open=true;break;
      case PathVerb::line:
        if (!open || !line(element.points[0])) return {};
        break;
      case PathVerb::quadratic: {
        const auto control=element.points[0],end=element.points[1];
        if (!open || !append({current,{std::lerp(current.x,control.x,2./3),std::lerp(current.y,control.y,2./3)},
            {std::lerp(end.x,control.x,2./3),std::lerp(end.y,control.y,2./3)},end})) return {};
        break;
      }
      case PathVerb::cubic:
        if (!open || !append({current,element.points[0],element.points[1],element.points[2]})) return {};
        break;
      case PathVerb::close:
        if (!open) return {};
        if (current!=start && !line(start)) return {};
        if (result->size()==contour || (!round_joins && !smooth(result->back(),(*result)[contour]))) return {};
        open=false;break;
    }
  }
  return open || result->empty()?nullptr:result;
}

bool sample_temporal_curve(const TemporalCurveSource& source,TemporalMotionPoint& point) {
  if (!source.primitive) {
    point.sample.geometry_bounds=source.input->local_bounds;
    point.curves=source.fixed_curves;
    return bool(point.curves);
  }
  auto primitive=*source.primitive;
  const std::array dimensions{&primitive.width,&primitive.height};
  for (std::size_t i=0;i<dimensions.size();++i) if (source.dimensions[i]) {
    const auto sampled=sample_track(*source.dimensions[i],point.sample.frame);
    const auto* number=sampled?std::get_if<double>(&*sampled):nullptr;
    if (!number || !std::isfinite(*number)) return false;
    *dimensions[i]=std::clamp(*number,0.,1.e6);
  }
  point.sample.geometry_size={primitive.width,primitive.height};
  auto path=make_primitive_path(primitive);
  const bool empty=path.elements.empty();
  // Keep correspondence to the limiting geometry. The original zero size is
  // retained above and contributes no coverage, matching the source generator.
  if (empty) {
    if (primitive.width>0 && primitive.height>0) return false;
    primitive.width=std::max(primitive.width,1.e-6);primitive.height=std::max(primitive.height,1.e-6);
    path=make_primitive_path(primitive);
  } else {
    // Some primitive families do not consume both dimensions. A dormant zero
    // must not hide a source which the canonical generator actually produced.
    if (point.sample.geometry_size.x<=0) point.sample.geometry_size.x=1;
    if (point.sample.geometry_size.y<=0) point.sample.geometry_size.y=1;
  }
  point.sample.geometry_bounds=path.bounds;
  point.curves=temporal_cubics(path,empty || source.round_joins);
  return bool(point.curves);
}

void bind_temporal_curve(const TemporalCurveSource& source,const std::vector<TemporalMotionPoint>& points,
                         EvaluatedEffect& effect,double tolerance) {
  auto geometry=std::make_shared<EvaluatedTemporalGeometry>();geometry->input=source.input;
  const auto count=points.front().curves->size();geometry->segment_bounds.resize(count);
  for (const auto& point:points) {
    geometry->frames.push_back(point.curves);const auto m=point.sample.to_owner;
    const double x=source.radius*(std::abs(m.a)+std::abs(m.c))+tolerance;
    const double y=source.radius*(std::abs(m.b)+std::abs(m.d))+tolerance;
    for (std::size_t i=0;i<count;++i) {
      const auto& curve=(*point.curves)[i];auto first=transform_point(m,curve[0]);
      double left=first.x,right=first.x,top=first.y,bottom=first.y;
      for (const auto p:curve) {const auto q=transform_point(m,p);left=std::min(left,q.x);right=std::max(right,q.x);top=std::min(top,q.y);bottom=std::max(bottom,q.y);}
      const Rect bounds{left-x,top-y,right-left+2*x,bottom-top+2*y};
      geometry->segment_bounds[i]=geometry->frames.size()==1?bounds:united(geometry->segment_bounds[i],bounds);
    }
  }
  effect.temporal_motion_bounds=geometry->segment_bounds.front();
  for (const auto bounds:geometry->segment_bounds) effect.temporal_motion_bounds=united(effect.temporal_motion_bounds,bounds);
  effect.temporal_geometry=std::move(geometry);
}
