// Uniform inner-padding capture. Included from SnappingService::snap with the
// active resize axis, edge, candidate list, and choice accumulator in scope.
struct PaddingReference final {
  double distance{};
  std::optional<SnapOverlayPrimitive> source_dimension;
  Uuid first;
  Uuid second;
};

std::vector<SpacingBounds> contained;
for (const auto& candidate : bounds_) {
  if (excluded(query.excluded_sources, candidate.owner)) continue;
  constexpr double epsilon = 1.0e-9;
  if (candidate.bounds.x >= moving.x - epsilon &&
      candidate.bounds.y >= moving.y - epsilon &&
      candidate.bounds.x + candidate.bounds.width <=
          moving.x + moving.width + epsilon &&
      candidate.bounds.y + candidate.bounds.height <=
          moving.y + moving.height + epsilon)
    contained.push_back({candidate.bounds, candidate.owner});
}
if (contained.empty()) continue;

Rect inner_bounds{};
bool has_inner_bounds{};
for (const auto& candidate : contained) {
  inner_bounds = has_inner_bounds
      ? united_nonempty(inner_bounds, candidate.bounds) : candidate.bounds;
  has_inner_bounds = true;
}

std::vector<PaddingReference> padding_references;
for (const bool gap_horizontal : {true, false}) {
  auto ordered = contained;
  std::ranges::sort(ordered, [gap_horizontal](const auto& left, const auto& right) {
    const double left_minimum = rect_minimum(left.bounds, gap_horizontal);
    const double right_minimum = rect_minimum(right.bounds, gap_horizontal);
    if (left_minimum != right_minimum) return left_minimum < right_minimum;
    return rect_far_edge(left.bounds, gap_horizontal) <
           rect_far_edge(right.bounds, gap_horizontal);
  });
  for (std::size_t before_index = 0;
       before_index + 1 < ordered.size(); ++before_index) {
    const auto& before = ordered[before_index];
    const double disjoint_minimum =
        rect_far_edge(before.bounds, gap_horizontal) + 1.0e-9;
    const auto after_iterator = std::lower_bound(
        ordered.begin() + static_cast<std::ptrdiff_t>(before_index + 1),
        ordered.end(), disjoint_minimum,
        [gap_horizontal](const SpacingBounds& value, double minimum) {
          return rect_minimum(value.bounds, gap_horizontal) < minimum;
        });
    if (after_iterator == ordered.end() ||
        !perpendicular_overlap(before.bounds, after_iterator->bounds,
                               gap_horizontal))
      continue;
    const double gap = rect_minimum(after_iterator->bounds, gap_horizontal) -
                       rect_far_edge(before.bounds, gap_horizontal);
    if (gap > 1.0e-9)
      padding_references.push_back(
          {gap, spacing_dimension(gap_horizontal, before.bounds,
                                  after_iterator->bounds),
           before.owner, after_iterator->owner});
  }
}

// More than one internal gap establishes a token only when that value repeats;
// unrelated unequal gaps must not create competing per-axis padding values.
if (padding_references.size() > 1) {
  std::vector<PaddingReference> repeated;
  for (const auto& candidate : padding_references) {
    if (std::ranges::count_if(padding_references, [&](const auto& other) {
          return std::abs(other.distance - candidate.distance) <= 1.0e-9;
        }) >= 2)
      repeated.push_back(candidate);
  }
  padding_references = std::move(repeated);
}

const std::array<double, 4> current_padding{
    inner_bounds.x - moving.x,
    moving.x + moving.width - inner_bounds.x - inner_bounds.width,
    inner_bounds.y - moving.y,
    moving.y + moving.height - inner_bounds.y - inner_bounds.height};
const std::size_t active_side = horizontal
    ? (edge == SnapResizeEdge::minimum ? 0U : 1U)
    : (edge == SnapResizeEdge::minimum ? 2U : 3U);
for (std::size_t side = 0; side < current_padding.size(); ++side) {
  if (side == active_side || current_padding[side] <= 1.0e-9) continue;
  padding_references.push_back(
      {current_padding[side], std::nullopt,
       contained.front().owner, contained.front().owner});
}

// Padding is one cross-axis token, never separate horizontal and vertical
// values. The smallest established internal/fixed-side spacing is the stable
// inset that every subsequently resized side captures.
if (!padding_references.empty()) {
  const auto canonical = *std::ranges::min_element(
      padding_references, {}, &PaddingReference::distance);
  padding_references = {canonical};
}

for (const auto& reference : padding_references) {
  const double target_edge = edge == SnapResizeEdge::minimum
      ? rect_minimum(inner_bounds, horizontal) - reference.distance
      : rect_far_edge(inner_bounds, horizontal) + reference.distance;
  const Rect resized = resized_on_axis(moving, horizontal, edge, target_edge);
  const double correction = target_edge - current_edge;
  const double pixels = capture_distance(base,
      horizontal ? Point{base.x + correction, base.y} : Point{base.x, base.y + correction});
  if (rect_size(resized, horizontal) <= 1.0e-9 ||
      pixels > kSnapToleranceLogicalPixels)
    continue;

  std::vector<SnapOverlayPrimitive> overlays;
  if (reference.source_dimension) overlays.push_back(*reference.source_dimension);
  const std::array<double, 4> resized_padding{
      inner_bounds.x - resized.x,
      resized.x + resized.width - inner_bounds.x - inner_bounds.width,
      inner_bounds.y - resized.y,
      resized.y + resized.height - inner_bounds.y - inner_bounds.height};
  for (std::size_t side = 0; side < resized_padding.size(); ++side) {
    if (std::abs(resized_padding[side] - reference.distance) > 1.0e-9) continue;
    const bool side_horizontal = side < 2;
    const SnapResizeEdge side_edge = side == 0 || side == 2
        ? SnapResizeEdge::minimum : SnapResizeEdge::maximum;
    overlays.push_back(spacing_inner_dimension(
        side_horizontal, resized, inner_bounds, side_edge));
  }
  Point point = base;
  if (horizontal) point.x += correction;
  else point.y += correction;
  consider({point, SnapClass::padding, reference.first, pixels, ordinal++,
            {reference.first, reference.second}, std::move(overlays)}, chosen);
}
