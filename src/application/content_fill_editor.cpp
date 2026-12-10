#include "vecto/core/editor_core.hpp"
#include "vecto/core/content_aware_fill.hpp"
#include "vecto/core/paint_alpha_protect.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, "Content-Aware Fill: " + std::move(message)}; }

AffineTransform layer_pixels_to_world(AffineTransform world, double density) {
  return compose(world, {1 / density, 0, 0, 1 / density, 0, 0});
}
}  // namespace

ActionResult PaintLayerCommands::sample_visible_pixels(const Uuid& id, PixelRect rect, const BranchRasterizer& rasterizer,
                                                       ContentFillImage& out) {
  if (!rasterizer) return failure("the output renderer is unavailable");
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("finish the active edit first");
  const auto* layer = editor_.session_.document.raster.find_paint_layer(id);
  const auto world = editor_.session.evaluated_document().world_matrix(id);
  const auto* owner = editor_.session_.document.owning_artboard(id);
  if (!layer || !world || !owner || rect.empty()) return failure("the Paint Layer is unavailable");
  const auto to_world = layer_pixels_to_world(*world, layer->density);
  const double area = std::abs(to_world.a * to_world.d - to_world.b * to_world.c);
  if (!(area > 0)) return failure("the Paint Layer's transform is singular");

  editor_.motion.end_motion_audition();
  // Final quality waits for exact video frames and full-quality effects.
  const auto evaluated = editor_.evaluation.evaluate_final_for_export(editor_.session_.document.mutation_revision());
  const auto restore_preview = [&] { editor_.evaluation_.set_quality(EvaluationQuality::preview); editor_.evaluate(); };
  if (!evaluated.scene || evaluated.scene->quality != EvaluationQuality::final) {
    restore_preview();
    return failure("final evaluation of the current frame failed");
  }
  const EvaluatedScene& frame = *evaluated.scene;
  if (std::ranges::any_of(frame.items, [](const auto& item) { return item.stale || item.image_pending; })) {
    restore_preview();
    return failure("media is still loading; try again when it is ready");
  }

  // A world-aligned render at the layer's resolution, covering the work area. An
  // unrotated layer lands exactly on its own pixel centres.
  const double scale = 1 / std::sqrt(area);
  double x0 = std::numeric_limits<double>::infinity(), y0 = x0, x1 = -x0, y1 = -x0;
  const std::array<std::array<int, 2>, 4> corners{{{rect.x, rect.y}, {rect.x + rect.width, rect.y},
                                                   {rect.x, rect.y + rect.height}, {rect.x + rect.width, rect.y + rect.height}}};
  for (const auto [px, py] : corners) {
    const auto p = transform_point(to_world, {double(px), double(py)});
    x0 = std::min(x0, p.x); y0 = std::min(y0, p.y); x1 = std::max(x1, p.x); y1 = std::max(y1, p.y);
  }
  const double columns = std::ceil((x1 - x0) * scale - 1e-6) + 1;
  const double rows = std::ceil((y1 - y0) * scale - 1e-6) + 1;
  constexpr double pixel_limit = 4.0 * double(kMaximumContentFillPixels);
  if (!std::isfinite(columns) || !std::isfinite(rows) || columns < 1 || rows < 1 ||
      columns > pixel_limit || rows > pixel_limit || columns * rows > pixel_limit) {
    restore_preview();
    return failure("the selection is too large to sample");
  }
  const auto width = std::uint32_t(columns);
  const auto height = std::uint32_t(rows);
  std::vector<PaintPixel> rendered(std::size_t(width) * height);
  const Point origin{x0, y0};
  const auto rendered_ok = rasterizer(frame, origin, scale, width, height, [&](std::uint32_t row, std::span<const PaintPixel> pixels) {
    if (row < height) std::copy_n(pixels.begin(), std::min<std::size_t>(pixels.size(), width), rendered.begin() + std::ptrdiff_t(row) * width);
  });
  restore_preview();
  if (!rendered_ok.ok) return failure(rendered_ok.message);

  // The artboard color shows wherever artwork does not cover it.
  const auto board = std::ranges::find(frame.artboards, owner->id, &EvaluatedArtboard::id);
  PaintPixel paper{};
  Rect page{};
  if (board != frame.artboards.end()) {
    const auto linear = color_in_space(board->color, ColorSpace::linear_srgb);
    const auto a = float(std::clamp(linear.alpha, 0.0, 1.0));
    paper = {float(linear.red) * a, float(linear.green) * a, float(linear.blue) * a, a};
    page = board->world_bounds;
  }
  out = {rect, std::vector<PaintPixel>(std::size_t(rect.width) * std::size_t(rect.height))};
  for (int y = 0; y < rect.height; ++y)
    for (int x = 0; x < rect.width; ++x) {
      const auto p = transform_point(to_world, {rect.x + x + .5, rect.y + y + .5});
      const double u = std::clamp((p.x - x0) * scale - .5, 0.0, double(width - 1));
      const double v = std::clamp((p.y - y0) * scale - .5, 0.0, double(height - 1));
      const auto iu = std::min(std::uint32_t(u), width - 1), iv = std::min(std::uint32_t(v), height - 1);
      const auto ju = std::min(iu + 1, width - 1), jv = std::min(iv + 1, height - 1);
      const auto fu = float(u - iu), fv = float(v - iv);
      const auto at = [&](std::uint32_t i, std::uint32_t j) { return rendered[std::size_t(j) * width + i]; };
      PaintPixel value;
      for (std::size_t c = 0; c < 4; ++c)
        value[c] = (at(iu, iv)[c] * (1 - fu) + at(ju, iv)[c] * fu) * (1 - fv) + (at(iu, jv)[c] * (1 - fu) + at(ju, jv)[c] * fu) * fv;
      if (p.x >= page.x && p.y >= page.y && p.x < page.x + page.width && p.y < page.y + page.height)
        for (std::size_t c = 0; c < 4; ++c) value[c] += paper[c] * (1 - value[3]);
      out.pixels[std::size_t(y) * std::size_t(rect.width) + std::size_t(x)] = value;
    }
  return {true, {}};
}

ActionResult PaintLayerCommands::apply_content_fill(const Uuid& id, PaintTileMap tiles, bool new_layer) {
  const bool protect = editor_.session_.document.paint_alpha_protected(id);
  if (!new_layer)
    return edit_paint_layers({id}, "Content-Aware Fill", [&](PaintLayerIntent& layer) {
      if (layer.indexed) return std::string("Content-Aware Fill: convert the Indexed Color layer back to colors first");
      layer.tiles = protect ? protect_paint_alpha(layer.tiles, tiles) : std::move(tiles);
      layer.floating.reset();
      return std::string{};
    });
  if (tiles.empty()) return failure("the fill has no visible pixels");
  return add_layer_above(id, std::move(tiles), "Content-Aware Fill", "Content-Aware Fill");
}

ActionResult PaintLayerCommands::add_layer_above(const Uuid& id, PaintTileMap tiles, std::string name, std::string label) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("finish the active edit first");
  const auto* source = editor_.session_.document.raster.find_paint_layer(id);
  if (!source) return failure("the Paint Layer is unavailable");
  PaintLayerIntent layer;
  layer.name = std::move(name);
  layer.density = source->density;
  layer.format = source->format;
  layer.resampling = source->resampling;
  layer.tiles = std::move(tiles);
  // The new layer sits beside the selected object on the target's pixel grid.
  const auto anchor = editor_.session_.selection.primary.value_or(id);
  std::optional<AffineTransform> world;
  if (anchor == id) layer.transform = source->transform;
  else {
    world = editor_.session.evaluated_document().world_matrix(id);
    if (!world) return failure("the Paint Layer's placement is singular");
  }
  const auto placed = place_layer_above(anchor, std::move(layer), world, std::move(label));
  return placed.ok || placed.message.empty() ? placed : failure(placed.message);
}

ActionResult PaintLayerCommands::place_layer_above(const Uuid& anchor, PaintLayerIntent layer,
                                                   const std::optional<AffineTransform>& world, std::string label,
                                                   bool select) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return {false, "finish the active edit first"};
  const auto& document = editor_.session_.document;
  const auto* board = document.owning_artboard(anchor);
  if (!board) return {false, "the selected object is unavailable"};
  const auto parent = document.parent_of(anchor);
  if (world) {
    // Keep the layer where it is in the world, under the anchor's parent.
    const auto& evaluated = editor_.session.evaluated_document();
    const auto parent_world = parent ? evaluated.world_matrix(*parent) : std::optional{affine_from(board->transform)};
    const auto parent_inverse = parent_world ? inverse(*parent_world) : std::nullopt;
    const auto transform = parent_inverse ? decompose(compose(*parent_inverse, *world)) : std::nullopt;
    if (!transform) return {false, "the Paint Layer's placement is singular"};
    layer.transform = *transform;
  }
  Document candidate = document;
  const auto* siblings = parent ? candidate.children_of(*parent) : &candidate.owning_artboard(anchor)->children;
  if (!siblings) return {false, "the hierarchy changed"};
  const auto found = std::ranges::find(*siblings, anchor);
  if (found == siblings->end()) return {false, "the hierarchy changed"};
  // Later siblings paint on top.
  const auto index = std::size_t(found - siblings->begin()) + 1;
  const auto id = candidate.raster.create_paint_layer(HierarchyTarget{board->id, parent, index}, std::move(layer));
  if (id.empty()) return {false, "a Paint Layer cannot be added to a locked parent"};
  if (!candidate.finite()) return {false, "the result was rejected without mutation"};
  return editor_.structural_action(std::move(label), [&] {
    editor_.session_.document = std::move(candidate);
    if (select) {
      editor_.session_.selection.ordered = {id};
      editor_.session_.selection.primary = id;
    }
    return true;
  });
}

}  // namespace vecto::core
