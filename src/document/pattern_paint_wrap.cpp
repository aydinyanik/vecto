#include "vecto/core/pattern_paint_wrap.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/paint_layer.hpp"
#include <cmath>

namespace vecto::core {

std::optional<PaintWrap> paint_layer_pattern_wrap(const Document& document, const Uuid& layer_id) {
  const auto* layer = document.raster.find_paint_layer(layer_id);
  if (!layer) return std::nullopt;
  const GroupIntent* pattern{};
  for (auto cursor = document.parent_of(layer_id); cursor && !pattern; cursor = document.parent_of(*cursor))
    if (const auto* group = document.find_group(*cursor); group && group->pattern) pattern = group;
  if (!pattern || !pattern->enabled) return std::nullopt;
  const auto pattern_world = document.world_matrix(pattern->id), layer_world = document.world_matrix(layer_id);
  const auto pattern_inverse = pattern_world ? inverse(*pattern_world) : std::nullopt;
  if (!pattern_inverse || !layer_world) return std::nullopt;
  // Layer-local to Pattern-local must be a pure translation.
  const auto relative = compose(*pattern_inverse, *layer_world);
  constexpr double tolerance = 1e-9;
  if (std::abs(relative.a - 1) > tolerance || std::abs(relative.d - 1) > tolerance ||
      std::abs(relative.b) > tolerance || std::abs(relative.c) > tolerance) return std::nullopt;
  const auto& settings = *pattern->pattern;
  const double density = layer->density;
  const auto whole = [](double value, std::int64_t& out) {
    const double rounded = std::round(value);
    if (std::abs(value - rounded) > 1e-6 || rounded < 1) return false;
    out = static_cast<std::int64_t>(rounded);
    return true;
  };
  PaintWrap wrap;
  if (!whole(settings.width * density, wrap.width) || !whole(settings.height * density, wrap.height)) return std::nullopt;
  const auto basis = pattern_lattice_basis(settings);
  wrap.shift_x = static_cast<std::int64_t>(std::llround(basis.b.x * density));
  wrap.shift_y = static_cast<std::int64_t>(std::llround(basis.a.y * density));
  // The cell's top-left corner in layer pixels; any whole-pixel origin is a valid domain.
  wrap.x0 = static_cast<std::int64_t>(std::llround((-settings.width * .5 - relative.tx) * density));
  wrap.y0 = static_cast<std::int64_t>(std::llround((-settings.height * .5 - relative.ty) * density));
  return wrap;
}

}  // namespace vecto::core
