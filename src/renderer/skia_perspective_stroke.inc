if (entry.perspective_stroke) {
  const auto& surface = *entry.perspective_stroke;
  const auto& h = surface.source_to_output.coefficients;
  const auto matrix = SkMatrix::MakeAll(h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7], h[8]);
  auto source_item = item;
  source_item.path = surface.path;
  source_item.world_matrix = surface.source_world;
  source_item.local_bounds = surface.path->bounds;
  SkAutoCanvasRestore restore(&canvas, true);
  canvas.concat(matrix);
  if (draw_path_length_stroke(canvas, source_item, *surface.source, metrics)) return true;
  const auto& stroke = *surface.source;
  SkPaint paint;
  paint.setAntiAlias(artwork_antialias());
  apply_material_paint(stroke, source_item, canvas, paint, core::EvaluationQuality::preview, metrics);
  if (stroke.material.mapping_space == core::MappingSpace::world) {
    SkPaint world_paint;
    apply_material_paint(entry, item, canvas, world_paint, core::EvaluationQuality::preview, metrics);
    SkMatrix inverse;
    if (world_paint.getShader() && matrix.invert(&inverse))
      paint.setShader(world_paint.refShader()->makeWithLocalMatrix(inverse));
  }
  apply_blend_mode(paint, stroke.blend_mode);
  paint.setAlphaf(paint.getAlphaf() * stroke.opacity * (item.stale ? 0.55 : 1.0));
  paint.setStyle(SkPaint::kStroke_Style);
  paint.setStrokeWidth(stroke.stroke_width * (stroke.stroke_alignment == core::StrokeAlignment::center ? 1 : 2));
  paint.setStrokeCap(sk_stroke_cap(stroke.stroke_cap));
  paint.setStrokeJoin(sk_stroke_join(stroke.stroke_join));
  paint.setStrokeMiter(stroke.miter_limit);
  if (!stroke.dash_pattern.empty()) {
    std::vector<SkScalar> intervals;
    intervals.reserve(stroke.dash_pattern.size());
    for (const double length : stroke.dash_pattern) intervals.push_back(static_cast<SkScalar>(length));
    if (intervals.size() & 1U) { const auto copy = intervals; intervals.insert(intervals.end(), copy.begin(), copy.end()); }
    paint.setPathEffect(SkDashPathEffect::Make(SkSpan<const SkScalar>(intervals.data(), intervals.size()), stroke.dash_offset));
  }
  const auto& path = cached_sk_path(surface.path, metrics);
  if (stroke.stroke_alignment != core::StrokeAlignment::center)
    canvas.clipPath(path, stroke.stroke_alignment == core::StrokeAlignment::inside ? SkClipOp::kIntersect : SkClipOp::kDifference, artwork_antialias());
  canvas.drawPath(path, paint);
  ++metrics.draw_calls;
  return true;
}
