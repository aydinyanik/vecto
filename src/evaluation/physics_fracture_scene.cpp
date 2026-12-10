#include "vecto/core/evaluator.hpp"
#include "vecto/core/physics_evaluation.hpp"

#include <algorithm>
#include <limits>

namespace vecto::core {

// Fragments were clipped once when the body broke; a frame only maps them into place.
std::shared_ptr<const CanonicalPath> fracture_leaf_path(const PhysicsFracture& broken, std::size_t leaf,
                                                        const AffineTransform& to_local) {
  auto path = std::make_shared<CanonicalPath>();
  std::size_t parts{};
  double left = std::numeric_limits<double>::infinity(), top = left, right = -left, bottom = -left;
  for (std::size_t fragment = 0; fragment < broken.shapes.size(); ++fragment) {
    const auto& piece = broken.shapes[fragment]->leaves[leaf];
    if (!piece) continue;
    if (++parts == 1) path->fill_rule = piece->fill_rule;
    const auto matrix = compose(to_local, broken.matrices[fragment]);
    const auto first = path->elements.size();
    path->elements.insert(path->elements.end(), piece->elements.begin(), piece->elements.end());
    for (auto element = path->elements.begin() + std::ptrdiff_t(first); element != path->elements.end(); ++element) {
      const int count = element->verb == PathVerb::cubic ? 3 : element->verb == PathVerb::quadratic ? 2 :
          element->verb == PathVerb::close ? 0 : 1;
      for (int k = 0; k < count; ++k) {
        auto& point = element->points[std::size_t(k)];
        point = transform_point(matrix, point);
        left = std::min(left, point.x); top = std::min(top, point.y);
        right = std::max(right, point.x); bottom = std::max(bottom, point.y);
      }
    }
  }
  if (!parts) return nullptr;
  // Clipped parts are normalized to non-zero winding; a leaf shared whole keeps its rule.
  if (parts > 1) path->fill_rule = FillRule::non_zero;
  path->bounds = {left, top, right - left, bottom - top};
  return path;
}

// Ordinary bodies replace each leaf node's geometry; clones hand their fragments to the
// clone pose stage, which owns the parts' rest frames.
void RectangleEvaluator::apply_physics_fractures(const Document& document,
    const std::vector<PhysicsFracture>& fractures, std::vector<Uuid>& changed) {
  for (const auto& broken : fractures) {
    const auto* board = broken.source ? document.find_artboard(broken.artboard) : nullptr;
    if (!board) continue;
    const auto board_matrix = affine_from(board->transform);
    if (broken.clone) {
      auto copy = std::make_shared<PhysicsFracture>(broken);
      for (auto& matrix : copy->matrices) matrix = compose(board_matrix, matrix);
      physics_clone_fractures_[broken.owner.text()] = std::move(copy);
      continue;
    }
    for (std::size_t leaf = 0; leaf < broken.source->leaves.size(); ++leaf) {
      const auto& key = broken.source->leaves[leaf].key;
      const Uuid node{key};
      const auto world = animation_document_->world_matrix(node);
      const auto to_node = world ? inverse(*world) : std::nullopt;
      if (!to_node) continue;
      auto path = fracture_leaf_path(broken, leaf, compose(*to_node, board_matrix));
      physics_deformed_paths_[key] = path ? std::move(path) : std::make_shared<const CanonicalPath>();
      if (std::ranges::find(changed, node) == changed.end()) changed.push_back(node);
    }
  }
}

}  // namespace vecto::core
