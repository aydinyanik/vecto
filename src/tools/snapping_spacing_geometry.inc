// Equal-spacing geometry helpers. Included in snapping.cpp's anonymous namespace.
double rect_minimum(Rect value, bool horizontal) noexcept {
  return horizontal ? value.x : value.y;
}

double rect_size(Rect value, bool horizontal) noexcept {
  return horizontal ? value.width : value.height;
}

double rect_far_edge(Rect value, bool horizontal) noexcept {
  return rect_minimum(value, horizontal) + rect_size(value, horizontal);
}

bool perpendicular_overlap(Rect left, Rect right, bool horizontal) noexcept {
  return std::min(rect_far_edge(left, !horizontal),
                  rect_far_edge(right, !horizontal)) >=
      std::max(rect_minimum(left, !horizontal),
               rect_minimum(right, !horizontal));
}

Rect moved_on_axis(Rect value, bool horizontal, double minimum) noexcept {
  if (horizontal) value.x = minimum;
  else value.y = minimum;
  return value;
}

Rect resized_on_axis(Rect value, bool horizontal, SnapResizeEdge edge,
                     double coordinate) noexcept {
  const double minimum = rect_minimum(value, horizontal);
  const double far = rect_far_edge(value, horizontal);
  if (horizontal) {
    if (edge == SnapResizeEdge::minimum) {
      value.x = coordinate;
      value.width = far - coordinate;
    } else {
      value.width = coordinate - minimum;
    }
  } else if (edge == SnapResizeEdge::minimum) {
    value.y = coordinate;
    value.height = far - coordinate;
  } else {
    value.height = coordinate - minimum;
  }
  return value;
}

SnapOverlayPrimitive spacing_inner_dimension(bool horizontal, Rect outer, Rect inner,
                                                 SnapResizeEdge edge) {
  const double coordinate = rect_minimum(inner, !horizontal) +
                            rect_size(inner, !horizontal) * 0.5;
  const double start = edge == SnapResizeEdge::minimum
      ? rect_minimum(outer, horizontal) : rect_far_edge(inner, horizontal);
  const double end = edge == SnapResizeEdge::minimum
      ? rect_minimum(inner, horizontal) : rect_far_edge(outer, horizontal);
  return {SnapOverlayPrimitive::Kind::spacing_dimension,
          horizontal ? Point{start, coordinate} : Point{coordinate, start},
          horizontal ? Point{end, coordinate} : Point{coordinate, end},
          "SPC", end - start};
}

SnapOverlayPrimitive spacing_dimension(bool horizontal, Rect before, Rect after) {
  const double overlap_start = std::max(rect_minimum(before, !horizontal),
                                        rect_minimum(after, !horizontal));
  const double overlap_end = std::min(rect_far_edge(before, !horizontal),
                                      rect_far_edge(after, !horizontal));
  const double coordinate = overlap_start <= overlap_end
      ? (overlap_start + overlap_end) * 0.5
      : (rect_minimum(before, !horizontal) + rect_far_edge(before, !horizontal) +
         rect_minimum(after, !horizontal) + rect_far_edge(after, !horizontal)) * 0.25;
  const double start = rect_far_edge(before, horizontal);
  const double end = rect_minimum(after, horizontal);
  return {SnapOverlayPrimitive::Kind::spacing_dimension,
          horizontal ? Point{start, coordinate} : Point{coordinate, start},
          horizontal ? Point{end, coordinate} : Point{coordinate, end},
          "SPC", end - start};
}
