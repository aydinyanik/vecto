#include "pixel_selection_field.hpp"

#include "vecto/core/editor_services.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vecto::application {
namespace {
constexpr std::uint32_t kFieldSelectionEdge = 2048;
}  // namespace

FieldSelectionRequest capture_field_selection(const core::EditorServices& editor, const core::Uuid& field, const core::Uuid& layer) {
  const auto& document = editor.session.displayed_document();
  const auto* intent = document.find_field(field);
  if (!intent) throw std::runtime_error("Selection from Field: choose a Field");
  if (intent->kind == core::FieldKind::growth)
    throw std::runtime_error("Selection from Field: a Growth Field solves only on the GPU and cannot become a selection");
  if (intent->kind == core::FieldKind::data_source)
    throw std::runtime_error("Selection from Field: a Data Source Field varies per clone, not across the canvas");
  const auto to_world = editor.paint_layers.paint_pixels_to_world(layer);
  if (!to_world) throw std::runtime_error("Selection from Field: the Paint Layer is unavailable");
  FieldSelectionRequest request;
  request.domain = editor.paint_layers.pixel_selection_domain(layer);
  request.pixels_to_world = *to_world;
  const auto& r = request.domain;
  double left = 0, top = 0, right = 0, bottom = 0;
  bool first = true;
  for (const auto& corner : {core::Point{double(r.x), double(r.y)}, core::Point{double(r.x + r.width), double(r.y)},
                             core::Point{double(r.x), double(r.y + r.height)},
                             core::Point{double(r.x + r.width), double(r.y + r.height)}}) {
    const auto p = core::transform_point(*to_world, corner);
    left = first ? p.x : std::min(left, p.x);
    right = first ? p.x : std::max(right, p.x);
    top = first ? p.y : std::min(top, p.y);
    bottom = first ? p.y : std::max(bottom, p.y);
    first = false;
  }
  const std::array selection{field};
  const auto edge = std::min<std::uint32_t>(kFieldSelectionEdge, std::uint32_t(std::max({1, r.width, r.height})));
  request.heat_map = core::capture_field_heat_map(document, selection, {left, top, right - left, bottom - top},
      editor.frame.image_resolver(), edge,
      [&editor](const auto& source_document, const auto& source, double frame, core::Rect& bounds) {
        return editor.frame.drawing_field_pixels(source_document, source, frame, bounds);
      },
      double(editor.timeline.current_frame()), {}, kFieldSelectionEdge);
  if (request.heat_map.sources.empty())
    throw std::runtime_error("Selection from Field: the Field has nothing to sample here");
  return request;
}

core::PixelMask field_selection_mask(const FieldSelectionRequest& request, std::stop_token stop) {
  core::check_pixel_selection_work(request.domain, stop);
  const auto map = core::sample_field_heat_map(request.heat_map, stop, kFieldSelectionEdge, true);
  if (stop.stop_requested()) throw std::runtime_error("Selection from Field was canceled");
  if (!map || map->alpha.empty()) return {};
  const auto& r = request.domain;
  const auto& bounds = map->world_bounds;
  const double sx = map->width / std::max(bounds.width, 1e-12), sy = map->height / std::max(bounds.height, 1e-12);
  const auto at = [&](std::int64_t i, std::int64_t j) {
    i = std::clamp<std::int64_t>(i, 0, map->width - 1);
    j = std::clamp<std::int64_t>(j, 0, map->height - 1);
    return float(map->alpha[std::size_t(j) * map->width + std::size_t(i)]);
  };
  std::vector<std::uint8_t> coverage(std::size_t(r.width) * std::size_t(r.height));
  for (int y = 0; y < r.height; ++y) {
    if ((y & 63) == 0) core::check_pixel_selection_work(r, stop);
    for (int x = 0; x < r.width; ++x) {
      const auto world = core::transform_point(request.pixels_to_world, {r.x + x + .5, r.y + y + .5});
      const double u = (world.x - bounds.x) * sx - .5, v = (world.y - bounds.y) * sy - .5;
      const auto i = std::int64_t(std::floor(u)), j = std::int64_t(std::floor(v));
      const auto fu = float(u - double(i)), fv = float(v - double(j));
      const float value = (at(i, j) * (1 - fu) + at(i + 1, j) * fu) * (1 - fv) + (at(i, j + 1) * (1 - fu) + at(i + 1, j + 1) * fu) * fv;
      coverage[std::size_t(y) * std::size_t(r.width) + std::size_t(x)] = std::uint8_t(std::lround(std::clamp(value, 0.F, 255.F)));
    }
  }
  return {r, std::move(coverage), stop};
}

}  // namespace vecto::application
