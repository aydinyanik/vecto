#include "image_trace_output.hpp"

namespace vecto::ui::windows {

ImageTraceStatistics image_trace_statistics(const core::Document& document,
    const core::EvaluatedScene& scene, std::span<const core::Uuid> selection) {
  ImageTraceStatistics result;
  std::set<std::array<double, 3>> colors;
  visit_image_trace_output(document, scene, selection, [&](const core::DrawItem& item) {
    if (item.path->elements.empty()) return;
    ++result.islands;
    colors.insert({item.color.red, item.color.green, item.color.blue});
    core::Point start{}, end{};
    std::size_t points{};
    for (const auto& element : item.path->elements) {
      switch (element.verb) {
        case core::PathVerb::move:
          result.points += points;
          points = 1;
          start = end = element.points[0];
          break;
        case core::PathVerb::line:
        case core::PathVerb::quadratic:
        case core::PathVerb::cubic:
          ++points;
          ++result.segments;
          end = element.points[element.verb == core::PathVerb::cubic ? 2 :
              element.verb == core::PathVerb::quadratic ? 1 : 0];
          break;
        case core::PathVerb::close:
          if (points > 1) {
            // Match Convert to Curves: the repeated closing endpoint is not a
            // second anchor. An implicit closing edge is still a curve segment.
            if (std::abs(start.x-end.x) <= 1.0e-10 && std::abs(start.y-end.y) <= 1.0e-10) --points;
            else ++result.segments;
          }
          result.points += points;
          points = 0;
          break;
      }
    }
    result.points += points;
  });
  result.colors = colors.size();
  return result;
}

}  // namespace vecto::ui::windows
