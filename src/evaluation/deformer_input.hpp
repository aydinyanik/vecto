#pragma once

#include "dimension_evaluation.hpp"
#include "modifier_input_evaluation.hpp"
#include "vecto/core/evaluator.hpp"

#include <algorithm>
#include <memory>
#include <vector>
#include <utility>

namespace vecto::core {

// A deformer's measured-annotation and Input restrictions around `deform`: it
// receives the selected items, and unselected points carry the Unaffected marker.
template <class Deform>
std::vector<DrawItem> restricted_deformer_input(const Document& document, const Uuid& deformer,
                                                std::vector<DrawItem> items, Deform&& deform) {
  return dimension_geometry_only(document, std::move(items), [&](std::vector<DrawItem> geometry) {
    return with_modifier_input(document, deformer, InputUnit::point, std::move(geometry),
                               [&](RestrictedInput input) { return deform(std::move(input.items)); });
  });
}

// Holds an item's unselected points in place: their deformation amount is zero,
// and segments between selected and unselected points blend along their length.
inline void restrict_deformer_fields(BendEvaluationContext& context, const Uuid& deformer, const DrawItem& item) {
  const bool partial = item.path && std::ranges::any_of(item.path->selections, [&](const auto& span) {
    return span.selection.owner == deformer && span.selection.key == kUnaffectedOutput;
  });
  context.component_influence = {};
  if (!partial) return;
  const auto member = [deformer](const CanonicalPath& path, std::size_t element) {
    return input_unaffected(path, deformer, element) ? 0.0 : 1.0;
  };
  if (context.field_value) {
    auto field = std::move(context.field_value);
    context.field_value = [field = std::move(field), member](Point point, const CanonicalPath* path,
                                                            std::size_t element, double base) {
      auto result = field(point, path, element, base);
      if (path && member(*path, element) == 0.0) {
        result.mask = 0.0;
        result.has_mask = true;
      }
      return result;
    };
    context.field_depends_on_components = true;
  }
  // Maps without the deformer's Field stack read the component influence.
  context.component_influence = [member, influence = context.influence](Point point, const CanonicalPath& path,
                                                                         std::size_t element) {
    return member(path, element) * (influence ? influence(point) : 1.0);
  };
}

// The anchors of a partly selected item's path, for marking copies of its geometry
// that carry no element identity: each copied anchor takes the Unaffected state of
// the nearest path anchor.
class UnaffectedAnchors final {
 public:
  UnaffectedAnchors(const CanonicalPath& path, const Uuid& deformer);
  [[nodiscard]] bool held(Point point) const noexcept;
  // `copy` with the Unaffected marker on its held anchors; `to_path` maps it into the path's space.
  [[nodiscard]] std::shared_ptr<const CanonicalPath> mark(const std::shared_ptr<const CanonicalPath>& copy,
                                                          AffineTransform to_path) const;

 private:
  struct Anchor final { Point point; bool held{}; };
  [[nodiscard]] std::size_t cell_of(Point point) const noexcept;
  Uuid deformer_;
  std::vector<Anchor> anchors_;
  std::vector<std::vector<std::size_t>> cells_;
  Point origin_{};
  double cell_{1.0};
  std::size_t columns_{1}, rows_{1};
};

// Marks an item's glyph batches, appearance layers and clip path where its path is
// Unaffected, so they hold with it; a fully selected item keeps them unchanged.
void mark_unaffected_copies(const Uuid& deformer, const std::shared_ptr<const CanonicalPath>& path,
                            std::shared_ptr<const TextPaintPlan>& paint_plan,
                            EvaluatedSharedVector<EvaluatedAppearanceLayer>& appearance_layers,
                            std::shared_ptr<const CanonicalPath>& clip_path);

}  // namespace vecto::core
