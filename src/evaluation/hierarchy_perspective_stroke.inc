// Capture disposable surface-space appearance before replacing the centerline.
// Skia replays this stroke under the same homography; authored widths, pressure,
// dashes, brushes and along-curve colors retain their source-space meaning.
if (context.projective && !stale_from_current_bend) {
  const auto mapping = compose(*context.projective, projective(relative));
  item.perspective_source_path = item.path;
  item.perspective_source_to_world = compose(projective(bend_matrix), mapping);
  const auto reject = [&] {
    if (const auto grid = perspective_ancestor(document, bend.id, PerspectiveRole::grid))
      invalid_perspective_grids.insert(*grid);
  };
  const auto capture = [&](EvaluatedAppearanceEntry& entry) {
    if (entry.kind != AppearanceEntryKind::stroke || !item.path) return;
    const auto source = std::make_shared<const EvaluatedAppearanceEntry>(entry);
    const auto bounds = entry.brush_coverage ? entry.brush_coverage->bounds
        : padded(item.path->bounds, entry.stroke_width * std::max(1.0, entry.miter_limit));
    std::optional<Rect> projected;
    for (Point point : {Point{bounds.x, bounds.y}, Point{bounds.x + bounds.width, bounds.y},
                       Point{bounds.x + bounds.width, bounds.y + bounds.height}, Point{bounds.x, bounds.y + bounds.height}}) {
      if (!mapping.in_front(point)) { reject(); return; }
      const auto result = mapping.map(point);
      if (!result) { reject(); return; }
      if (!projected) projected = Rect{result->x, result->y, 0, 0};
      else {
        const auto right = std::max(projected->x + projected->width, result->x);
        const auto bottom = std::max(projected->y + projected->height, result->y);
        projected->x = std::min(projected->x, result->x); projected->y = std::min(projected->y, result->y);
        projected->width = right - projected->x; projected->height = bottom - projected->y;
      }
    }
    entry.perspective_stroke = std::make_shared<const EvaluatedPerspectiveStroke>(
        EvaluatedPerspectiveStroke{item.path, source, mapping, item.world_matrix, *projected});
    entry.brush_coverage.reset(); // The retained coverage is in the source frame.
  };
  for (auto& entry : item.appearance_program) capture(entry);
  for (auto& style : item.style_program) for (auto& entry : style.entries) capture(entry);
}
