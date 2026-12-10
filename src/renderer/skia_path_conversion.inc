void update_sk_path(SkPathBuilder& path, const core::CanonicalPath& source) {
  path.reset();
  path.setFillType(source.fill_rule == core::FillRule::even_odd
      ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding);
  std::array<SkPoint, 128> lines;
  std::size_t line_count{};
  const auto flush_lines = [&] {
    if (!line_count) return;
    path.polylineTo(SkSpan<const SkPoint>(lines.data(), line_count));
    line_count = 0;
  };
  for (const auto& element : source.elements) {
    if (element.verb != core::PathVerb::line) flush_lines();
    switch (element.verb) {
      case core::PathVerb::move:
        path.moveTo(static_cast<float>(element.points[0].x),
                    static_cast<float>(element.points[0].y));
        break;
      case core::PathVerb::line:
        lines[line_count++] = {static_cast<float>(element.points[0].x),
                               static_cast<float>(element.points[0].y)};
        if (line_count == lines.size()) flush_lines();
        break;
      case core::PathVerb::quadratic:
        path.quadTo(static_cast<float>(element.points[0].x),
                    static_cast<float>(element.points[0].y),
                    static_cast<float>(element.points[1].x),
                    static_cast<float>(element.points[1].y));
        break;
      case core::PathVerb::cubic:
        path.cubicTo(static_cast<float>(element.points[0].x),
                     static_cast<float>(element.points[0].y),
                     static_cast<float>(element.points[1].x),
                     static_cast<float>(element.points[1].y),
                     static_cast<float>(element.points[2].x),
                     static_cast<float>(element.points[2].y));
        break;
      case core::PathVerb::close: path.close(); break;
    }
  }
  flush_lines();
}

SkPath sk_path(const core::CanonicalPath& source) {
  SkPathBuilder path;
  update_sk_path(path, source);
  return path.detach();
}
