#include "vecto/geometry/knife.hpp"
#include "vecto/core/shape_builder.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "point_math.hpp"

#include <algorithm>
#include <limits>

namespace vecto::geometry {
namespace {
using namespace core;
using Path = std::shared_ptr<const CanonicalPath>;

using point_math::update_bounds;

bool encloses(const CanonicalPath& outside, const CanonicalPath& inside) {
  const auto a = outside.bounds, b = inside.bounds;
  constexpr double epsilon = 1e-7;
  if (b.x < a.x - epsilon || b.y < a.y - epsilon ||
      b.x + b.width > a.x + a.width + epsilon || b.y + b.height > a.y + a.height + epsilon)
    return false;
  // A contour vertex is a strict interior point of its containing contour;
  // unlike a centroid it also works for strongly concave islands and holes.
  return !inside.elements.empty() && point_in_path(outside, inside.elements.front().points[0]);
}

std::vector<Path> islands(const Path& path) {
  if (!path || path->elements.empty()) return {};
  std::vector<CanonicalPath> contours;
  for (const auto& e : path->elements) {
    if (e.verb == PathVerb::move) contours.push_back({});
    if (!contours.empty()) contours.back().elements.push_back(e);
  }
  for (auto& contour : contours) { contour.fill_rule = FillRule::even_odd; update_bounds(contour); }
  std::vector<std::size_t> depth(contours.size()), parent(contours.size(), contours.size());
  for (std::size_t i = 0; i < contours.size(); ++i) {
    double size = std::numeric_limits<double>::infinity();
    for (std::size_t j = 0; j < contours.size(); ++j) if (i != j && encloses(contours[j], contours[i])) {
      ++depth[i];
      const double area = contours[j].bounds.width * contours[j].bounds.height;
      if (area < size) { parent[i] = j; size = area; }
    }
  }
  std::vector<Path> result;
  for (std::size_t i = 0; i < contours.size(); ++i) if ((depth[i] & 1U) == 0U) {
    auto piece = contours[i];
    for (std::size_t j = 0; j < contours.size(); ++j) if (parent[j] == i && (depth[j] & 1U))
      piece.elements.insert(piece.elements.end(), contours[j].elements.begin(), contours[j].elements.end());
    result.push_back(std::make_shared<const CanonicalPath>(std::move(piece)));
  }
  return result;
}
}  // namespace

KnifeFillResult cut_fill(const CanonicalPath& source,
    const std::vector<CanonicalPath>& gaps, const std::vector<CanonicalPath>& seams,
    EvaluationQuality quality) {
  const BooleanEvaluationOptions options{quality,
      quality == EvaluationQuality::final ? .01 : quality == EvaluationQuality::interactive ? .5 : .1};
  auto normalized = normalize_canonical_fill(source);
  if (normalized.warning || !normalized.path) return {{}, normalized.warning.value_or("Knife fill normalization failed")};
  auto remaining = normalized.path;
  if (!gaps.empty()) {
    std::vector<Path> operands{remaining};
    for (const auto& gap : gaps) operands.push_back(std::make_shared<const CanonicalPath>(gap));
    const auto cut = evaluate_boolean_paths(operands, BooleanMode::difference, options);
    if (cut.warning || !cut.path) return {{}, cut.warning.value_or("Knife subtraction failed")};
    remaining = cut.path;
  }
  if (remaining->elements.empty()) return {};
  if (seams.empty()) return {islands(remaining), {}};
  std::vector<Path> boundaries{remaining};
  for (const auto& seam : seams) boundaries.push_back(std::make_shared<const CanonicalPath>(seam));
  const auto arrangement = arrange_path_boundaries(boundaries, options.tolerance);
  if (!arrangement) return {{}, "Knife: " + arrangement.message};
  KnifeFillResult result;
  const auto& faces = arrangement.plan->regions;
  for (std::size_t i = 0; i < faces.size(); ++i) {
    // Disconnected nested loops are separate walks in the half-edge graph.
    // Subtract nested walks before classifying paint, retaining holes with their
    // surrounding island while a closed cutter can produce an interior piece.
    std::vector<Path> operands{faces[i].geometry};
    for (std::size_t j = 0; j < faces.size(); ++j)
      if (i != j && encloses(*faces[i].geometry, *faces[j].geometry)) operands.push_back(faces[j].geometry);
    auto face = operands.front();
    if (operands.size() > 1) {
      const auto cut = evaluate_boolean_paths(operands, BooleanMode::difference, options);
      if (!cut.path || cut.warning) return {{}, cut.warning.value_or("Knife nested face classification failed")};
      face = cut.path;
    }
    const auto clipped = evaluate_boolean_paths({remaining, face}, BooleanMode::intersection, options);
    if (!clipped.path || clipped.warning) return {{}, clipped.warning.value_or("Knife face classification failed")};
    auto pieces = islands(clipped.path);
    result.pieces.insert(result.pieces.end(), pieces.begin(), pieces.end());
  }
  return result;
}

}  // namespace vecto::geometry
