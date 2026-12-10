#include "halftone_glyph_marks.hpp"

#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/selection_object.hpp"
#include "vecto/geometry/halftone_glyphs.hpp"

#include <algorithm>
#include <numeric>

namespace vecto::core {
namespace {
CanonicalPath transformed_path(const CanonicalPath& source, AffineTransform matrix) {
  CanonicalPath path;
  path.fill_rule = source.fill_rule;
  path.elements = source.elements;
  for (auto& element : path.elements)
    for (auto& point : element.points) point = transform_point(matrix, point);
  return path;
}

HalftoneMarkSet character_marks(const Document& document, const GenerateModifierIntent& generator,
                                std::optional<EvaluationWarning>& appearance_warning) {
  const auto& h = generator.halftone;
  HalftoneMarkSet result;
  auto outlined = geometry::halftone_character_glyphs(h.characters, h.font_family, h.font_style);
  if (!outlined.warning.empty()) result.notice = std::move(outlined.warning);
  const auto set = geometry::make_halftone_glyph_set(std::move(outlined.glyphs), h.order);
  const bool appearance = document.appearance.appearance_of(generator.id) != nullptr;
  for (const auto& glyph : set.glyphs) {
    HalftoneMark mark;
    if (glyph.path && !glyph.path->elements.empty()) {
      DrawItem item;
      item.owner = item.source = generator.id;
      item.path = glyph.path;
      item.halftone_mark = true;
      item.local_bounds = item.path->bounds;
      item.color = Color{0, 0, 0, 255};
      if (appearance) apply_appearance_program(document, generator.id, item, &appearance_warning);
      mark.items.push_back(std::move(item));
    }
    result.marks.push_back(std::move(mark));
  }
  return result;
}

HalftoneMarkSet shape_set_marks(const Document& document, const GenerateModifierIntent& generator,
                                const GeometryReferenceResolver& geometry) {
  const auto& h = generator.halftone;
  HalftoneMarkSet result;
  if (h.shapes.empty()) {
    result.error = "Halftone Shape Set needs vector objects";
    return result;
  }
  if (!geometry) {
    result.error = "Halftone Shape Set geometry is unavailable";
    return result;
  }
  std::vector<double> coverage;
  // A Selection Object in the list stands for its member objects.
  for (const auto& shape : expand_selection_references(document, h.shapes)) {
    if (result.marks.size() >= kHalftoneMaxGlyphs) break;
    HalftoneMark mark;
    mark.items = geometry(shape);
    std::erase_if(mark.items, [](const auto& item) {
      return !item.path || !item.image_key.empty() || item.path->elements.empty();
    });
    if (mark.items.empty()) {
      result.notice = "A Halftone Shape Set object has no vector geometry";
      continue;
    }
    Rect bounds = mark.items.front().transformed_bounds;
    for (const auto& item : mark.items) bounds = united(bounds, item.transformed_bounds);
    const auto extent = std::max(bounds.width, bounds.height);
    if (extent <= 1e-12) {
      result.notice = "A Halftone Shape Set object has empty bounds";
      continue;
    }
    mark.normalize.a = mark.normalize.d = 1 / extent;
    mark.normalize.tx = -(bounds.x + bounds.width / 2) / extent;
    mark.normalize.ty = -(bounds.y + bounds.height / 2) / extent;
    double ink = 0;
    for (const auto& item : mark.items)
      ink += geometry::halftone_glyph_coverage(
          transformed_path(*item.path, compose(mark.normalize, item.world_matrix)));
    coverage.push_back(std::min(ink, 1.0));
    result.marks.push_back(std::move(mark));
  }
  if (result.marks.empty()) {
    result.error = "Halftone Shape Set objects have no vector geometry";
    return result;
  }
  if (h.order == HalftoneGlyphOrder::density) {
    std::vector<std::size_t> order(result.marks.size());
    std::iota(order.begin(), order.end(), std::size_t{});
    std::ranges::stable_sort(order, {}, [&](std::size_t index) { return coverage[index]; });
    std::vector<HalftoneMark> sorted;
    sorted.reserve(order.size());
    for (const auto index : order) sorted.push_back(std::move(result.marks[index]));
    result.marks = std::move(sorted);
  }
  return result;
}
} // namespace

HalftoneMarkSet halftone_glyph_marks(const Document& document, const GenerateModifierIntent& generator,
    const GeometryReferenceResolver& geometry, std::optional<EvaluationWarning>& appearance_warning) {
  if (generator.halftone.shape == HalftoneShape::characters)
    return character_marks(document, generator, appearance_warning);
  return shape_set_marks(document, generator, geometry);
}

double halftone_cell_random(std::uint32_t seed, std::uint32_t cell, std::uint64_t salt) noexcept {
  // SplitMix64 finalizer over the combined key.
  auto value = (std::uint64_t{seed} << 32 | cell) ^ (salt * 0x9e3779b97f4a7c15ULL);
  value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
  value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
  value ^= value >> 31;
  return static_cast<double>(value >> 11) * 0x1p-53;
}
} // namespace vecto::core
