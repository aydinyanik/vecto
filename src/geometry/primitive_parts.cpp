#include "primitive_parts.hpp"

#include <algorithm>
#include <optional>
#include <utility>

namespace vecto::core {
namespace {

using Range = std::pair<std::size_t, std::size_t>;

bool verbs_are(const CanonicalPath& path, std::initializer_list<PathVerb> verbs) {
  if (path.elements.size() != verbs.size()) return false;
  std::size_t index = 0;
  for (const auto verb : verbs)
    if (path.elements[index++].verb != verb) return false;
  return true;
}

// Element ranges of each vertex of a closed make_rounded_polyline path with
// `count` vertices: a sharp vertex is its line (or the opening move), a rounded one
// its line and arc; the last rounded vertex's arc ends at the opening move.
std::optional<std::vector<std::vector<Range>>> polyline_vertices(const CanonicalPath& path, std::size_t count) {
  const auto& elements = path.elements;
  if (elements.size() < count + 1 || elements.front().verb != PathVerb::move || elements.back().verb != PathVerb::close)
    return std::nullopt;
  std::vector<std::vector<Range>> result;
  if (elements.size() == count + 1) {
    for (std::size_t index = 0; index < count; ++index) {
      if (index && elements[index].verb != PathVerb::line) return std::nullopt;
      result.push_back({{index, index + 1}});
    }
    return result;
  }
  for (std::size_t index = 1; index + 1 < elements.size();) {
    if (elements[index].verb != PathVerb::line) return std::nullopt;
    const bool rounded = elements[index + 1].verb == PathVerb::cubic;
    result.push_back({{index, index + (rounded ? 2 : 1)}});
    index += rounded ? 2 : 1;
  }
  if (result.size() != count) return std::nullopt;
  if (result.back().front().second - result.back().front().first == 2) result.back().push_back({0, 1});
  return result;
}

}  // namespace

std::vector<PrimitivePart> primitive_parts(const PrimitiveIntent& primitive, const CanonicalPath& path) {
  std::vector<PrimitivePart> result;
  const auto add = [&](std::string_view key, Range range) { result.push_back({key, range.first, range.second}); };
  using V = PathVerb;
  switch (primitive.kind) {
    case PrimitiveKind::star: {
      const auto vertices = polyline_vertices(path, std::min<std::size_t>(primitive.point_count, 1024) * 2);
      if (!vertices) break;
      for (std::size_t index = 0; index < vertices->size(); ++index)
        for (const auto& range : (*vertices)[index]) add(index % 2 == 0 ? "generated/tips" : "generated/valleys", range);
      break;
    }
    case PrimitiveKind::polygon: {
      const auto vertices = polyline_vertices(path, std::min<std::size_t>(primitive.point_count, 1024));
      if (!vertices) break;
      for (const auto& vertex : *vertices)
        for (const auto& range : vertex) add("generated/corners", range);
      break;
    }
    case PrimitiveKind::gear: {
      // The toothed contour (a hole follows it): four vertices per tooth, the middle two on top.
      const auto close = std::ranges::find(path.elements, V::close, &PathElement::verb);
      if (close == path.elements.end()) break;
      CanonicalPath outer;
      outer.elements.assign(path.elements.begin(), close + 1);
      const auto vertices = polyline_vertices(outer, std::min<std::size_t>(primitive.point_count, 1024) * 4);
      if (!vertices) break;
      for (std::size_t index = 0; index < vertices->size(); ++index)
        for (const auto& range : (*vertices)[index])
          add(index % 4 == 1 || index % 4 == 2 ? "generated/teeth" : "generated/roots", range);
      break;
    }
    case PrimitiveKind::arrow: {
      // primitive_outline_vertices: one point and tail (7) or two points (10).
      const std::size_t count = primitive.double_sided ? 10 : 7;
      const auto vertices = polyline_vertices(path, count);
      if (!vertices) break;
      for (std::size_t index = 0; index < count; ++index) {
        const char* key = primitive.double_sided
            ? (index == 0 || index == 5 ? "generated/tips" : index == 1 || index == 4 || index == 6 || index == 9
                   ? "generated/barbs" : nullptr)
            : (index == 3 ? "generated/tips" : index == 2 || index == 4 ? "generated/barbs"
                   : index == 0 || index == 6 ? "generated/tail" : nullptr);
        if (key)
          for (const auto& range : (*vertices)[index]) add(key, range);
      }
      break;
    }
    case PrimitiveKind::capsule:
      // Starts after the top-left corner and runs clockwise: top edge, then each corner and side.
      if (verbs_are(path, {V::move, V::line, V::cubic, V::line, V::cubic, V::line, V::cubic, V::line, V::cubic,
                           V::close})) {
        for (const auto& corner : {Range{1, 3}, Range{3, 5}, Range{5, 7}, Range{7, 9}}) add("generated/corners", corner);
        add("generated/corners", {0, 1});
        add("generated/top_edge", {0, 2});
        add("generated/right_edge", {2, 4});
        add("generated/bottom_edge", {4, 6});
        add("generated/left_edge", {6, 8});
      }
      break;
    case PrimitiveKind::rectangle:
      // make_rounded_rectangle_path starts at the top of the right edge and runs clockwise.
      if (verbs_are(path, {V::move, V::line, V::line, V::line, V::close})) {
        add("generated/corners", {0, 4});
        add("generated/right_edge", {0, 2});
        add("generated/bottom_edge", {1, 3});
        add("generated/left_edge", {2, 4});
        add("generated/top_edge", {3, 4});
        add("generated/top_edge", {0, 1});
      } else if (verbs_are(path, {V::move, V::line, V::cubic, V::line, V::cubic, V::line, V::cubic, V::line, V::cubic,
                                  V::close})) {
        for (const auto& corner : {Range{1, 3}, Range{3, 5}, Range{5, 7}, Range{7, 9}}) add("generated/corners", corner);
        add("generated/corners", {0, 1});
        add("generated/right_edge", {0, 2});
        add("generated/bottom_edge", {2, 4});
        add("generated/left_edge", {4, 6});
        add("generated/top_edge", {6, 8});
      }
      break;
    default:
      break;
  }
  return result;
}

}  // namespace vecto::core
