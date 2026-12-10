#include "skia_effect_wrap.hpp"

#include "skia_adapter_conversions.hpp"
#include "skia_effect_bounds.hpp"
#include "skia_effect_demand.hpp"
#include "skia_scene_draw_internal.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/evaluated_pattern.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/noise_tiling.hpp"
#include "vecto/core/rect_geometry.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace vecto::renderer::detail {
namespace {

thread_local const WrapArea* active_area = nullptr;

// Raster texels of margin kept around the tile, so filtered reads across a wrapped
// edge find real neighbouring pixels.
constexpr double kMarginTexels = 3.0;
// A content far larger than its tile folds at most this many copies.
constexpr int kMaximumFoldCopies = 1024;

core::AffineTransform owner_world(const core::DrawItem& item) noexcept {
  // Same fallback as the scene draw: items without a world matrix use their transforms.
  if (item.world_matrix == core::AffineTransform{} && item.source.text().empty() &&
      item.transform != core::TransformIntent{}) {
    return core::compose(core::affine_from(item.artboard_transform), core::affine_from(item.transform));
  }
  return item.world_matrix;
}

// FX whose own noise or grain repeats with the tile.
bool seamless_effect(const core::EvaluatedEffect& effect) noexcept {
  switch (effect.type) {
    case core::EffectType::noise: return effect.noise_texture.noise.seamless;
    case core::EffectType::noise_deform: return effect.noise_deform_noise.seamless;
    case core::EffectType::film_grain: return effect.film_grain_seamless;
    default: return false;
  }
}

core::Rect bounds_union(core::Rect first, core::Rect second) noexcept {
  const double left = std::min(first.x, second.x);
  const double top = std::min(first.y, second.y);
  const double right = std::max(first.x + first.width, second.x + second.width);
  const double bottom = std::max(first.y + first.height, second.y + second.height);
  return {left, top, right - left, bottom - top};
}

bool container_effect(core::EffectType type) noexcept {
  using core::EffectType;
  return type == EffectType::group || type == EffectType::fx_graph || type == EffectType::step ||
         type == EffectType::fx_repeat || type == EffectType::merge || type == EffectType::fx_switch ||
         type == EffectType::mask || type == EffectType::fx_reference || type == EffectType::fx_baker ||
         type == EffectType::display;
}

// Axis modes of the wrap shader.
constexpr float kHardEdge = 0.0F;  // the input is empty beyond the edge
constexpr float kWrapEdge = 1.0F;  // the input repeats across the edge
constexpr float kFreeEdge = 2.0F;  // the input is read as it is (an axis the area does not repeat)

// Lattice translations (area-local) whose copy of `content` overlaps `cell`, along the
// axes the area repeats. Both axes follow the Pattern lattice order.
template <class Visit>
void for_each_area_translation(core::PatternLatticeBasis basis, bool horizontal, bool vertical,
                               core::Rect content, core::Rect cell, Visit&& visit) {
  if (horizontal && vertical) {
    core::for_each_pattern_translation(basis, content, cell, std::forward<Visit>(visit));
    return;
  }
  if (content.width <= 0 || content.height <= 0 || cell.width <= 0 || cell.height <= 0) return;
  // One axis: a seamless artboard's rectangular lattice.
  const core::Point step = horizontal ? basis.a : basis.b;
  const double length = horizontal ? step.x : step.y;
  if (!(length > 0.0)) return;
  const double low = horizontal ? cell.x - (content.x + content.width) : cell.y - (content.y + content.height);
  const double high = horizontal ? cell.x + cell.width - content.x : cell.y + cell.height - content.y;
  const auto first = static_cast<long>(std::floor(low / length));
  const auto last = static_cast<long>(std::ceil(high / length));
  for (long index = first; index <= last; ++index) {
    const core::Point t{double(index) * step.x, double(index) * step.y};
    const bool meets = content.x + t.x < cell.x + cell.width && cell.x < content.x + content.width + t.x &&
                       content.y + t.y < cell.y + cell.height && cell.y < content.y + content.height + t.y;
    if (meets) visit(t);
  }
}

// Raster texels to Pattern-local units, with the tile's corner at the origin.
SkMatrix raster_to_tile(const core::AffineTransform& owner_to_pattern, core::Rect bounds, double scale,
                        double width, double height) {
  auto matrix = SkMatrix::Translate(float(width * .5), float(height * .5));
  matrix.preConcat(sk_matrix(owner_to_pattern));
  matrix.preTranslate(float(bounds.x), float(bounds.y));
  matrix.preScale(float(1.0 / scale), float(1.0 / scale));
  return matrix;
}

const sk_sp<SkRuntimeEffect>& wrap_shader() {
  // Maps each texel into the tile through the lattice (Brick shifts rows, Half-drop
  // shifts columns), across the edges that wrap. Beyond an edge that does not wrap
  // the input is empty: the filter sees a hard edge there.
  static const auto runtime = [] {
    const auto result = SkRuntimeEffect::MakeForShader(SkString(R"(
      uniform shader source;
      uniform float4 toTile;    // linear part (a, b, c, d)
      uniform float2 toTileOffset;
      uniform float4 toRaster;
      uniform float2 toRasterOffset;
      uniform float2 size;      // tile size, Pattern-local units
      uniform float2 shift;     // Brick row shift (x) or Half-drop column shift (y)
      uniform float2 wraps;     // per axis: 0 hard edge, 1 wraps, 2 read as it is
      half4 main(float2 p) {
        float2 q = float2(toTile.x * p.x + toTile.z * p.y, toTile.y * p.x + toTile.w * p.y) + toTileOffset;
        bool freeX = wraps.x > 1.5;
        bool freeY = wraps.y > 1.5;
        bool wrapX = wraps.x > 0.5 && !freeX;
        bool wrapY = wraps.y > 0.5 && !freeY;
        if (wrapX && wrapY) {
          if (shift.y == 0) {
            float row = floor(q.y / size.y);
            q.x -= row * shift.x;
            q -= float2(floor(q.x / size.x), row) * size;
          } else {
            float column = floor(q.x / size.x);
            q.y -= column * shift.y;
            q -= float2(column, floor(q.y / size.y)) * size;
          }
        } else if (wrapX) {
          float column = floor(q.x / size.x);
          q -= column * float2(size.x, shift.y);
          if (!freeY && (q.y < 0 || q.y >= size.y)) return half4(0);
        } else if (wrapY) {
          float row = floor(q.y / size.y);
          q -= row * float2(shift.x, size.y);
          if (!freeX && (q.x < 0 || q.x >= size.x)) return half4(0);
        } else if ((!freeX && (q.x < 0 || q.x >= size.x)) || (!freeY && (q.y < 0 || q.y >= size.y))) {
          return half4(0);
        }
        float2 r = float2(toRaster.x * q.x + toRaster.z * q.y, toRaster.y * q.x + toRaster.w * q.y) + toRasterOffset;
        return source.eval(r);
      }
    )"));
    if (!result.effect) std::fprintf(stderr, "FX wrap shader: %s\n", result.errorText.c_str());
    return result.effect;
  }();
  return runtime;
}

// How far past their unchanged bounds the stack's filters read their input: Ambient
// Occlusion keeps the input's bounds but samples up to Distance away (at the largest
// value its Field reaches), so a tile edge within that reach still wraps.
double read_reach(const core::DrawItem& item) noexcept {
  double reach = 0;
  for (const auto& style : item.style_program)
    for (const auto& effect : style.effects) {
      if (!effect_is_active(effect) || effect.type != core::EffectType::ambient_occlusion) continue;
      double distance = effect.ambient_occlusion.distance;
      for (const auto& map : effect.parameter_maps)
        if (map.property == "ambient_occlusion.distance") distance = std::max(distance, map.support);
      reach += std::clamp(distance, 0.0, 1.0e6);
    }
  return reach;
}

}  // namespace

std::optional<WrapArea> artboard_wrap_area(const core::EvaluatedArtboard& board) noexcept {
  if (board.seamless == core::ArtboardSeamless::off) return std::nullopt;
  const auto page = board.seamless_page.empty() ? core::Rect{0.0, 0.0, board.width, board.height}
                                                : board.seamless_page;
  if (!(page.width > 0.0) || !(page.height > 0.0)) return std::nullopt;
  WrapArea area;
  const core::AffineTransform centre{1.0, 0.0, 0.0, 1.0, page.x + page.width * .5, page.y + page.height * .5};
  area.area_to_world = core::compose(core::affine_from(board.transform), centre);
  area.width = page.width;
  area.height = page.height;
  area.basis = {{page.width, 0.0}, {0.0, page.height}};
  area.horizontal = core::artboard_repeats_horizontally(board.seamless);
  area.vertical = core::artboard_repeats_vertically(board.seamless);
  area.artboard = true;
  return area;
}

WrapAreaScope::WrapAreaScope(const core::EvaluatedPatternTile& tile) noexcept
    : area_(WrapArea{.area_to_world = tile.pattern_to_world,
                     .width = tile.settings.width,
                     .height = tile.settings.height,
                     .basis = tile.basis}),
      previous_(active_area) {
  active_area = &*area_;
}

WrapAreaScope::WrapAreaScope(std::optional<WrapArea> area) noexcept
    : area_(std::move(area)), previous_(active_area) {
  active_area = area_ ? &*area_ : nullptr;
}

WrapAreaScope::~WrapAreaScope() { active_area = previous_; }

const WrapArea* active_wrap_area() noexcept { return active_area; }

core::NoiseTileAxes noise_tile_axes(const WrapArea& area) noexcept {
  return {.horizontal = area.horizontal, .vertical = area.vertical};
}

WrapIdentity seamless_paint_identity(const core::DrawItem& item) noexcept {
  const auto* area = active_area;
  if (!area) return {};
  const auto seamless = [](const core::FillMaterialIntent& material) {
    return material.type == core::FillMaterialType::noise && material.noise.seamless;
  };
  bool repeats = std::ranges::any_of(item.appearance_program, [&](const auto& entry) {
    return seamless(entry.material);
  });
  repeats = repeats || std::ranges::any_of(item.appearance_layers, [&](const auto& layer) {
    return seamless(layer.material);
  });
  repeats = repeats || std::ranges::any_of(item.style_program, [&](const auto& style) {
    return std::ranges::any_of(style.entries, [&](const auto& entry) { return seamless(entry.material); }) ||
           std::ranges::any_of(style.effects, seamless_effect);
  });
  const auto world_to_pattern = core::inverse(area->area_to_world);
  if (!repeats || !world_to_pattern) return {};
  // The noise slides with its owner, so the owner's translation does not change it.
  const auto m = core::compose(*world_to_pattern, owner_world(item));
  return {m.a, m.b, m.c, m.d, 0.0, 0.0, area->basis.a.x, area->basis.b.y, area->basis.b.x, area->basis.a.y,
          area->horizontal ? 1.0 : 0.0, area->vertical ? 1.0 : 0.0};
}

std::optional<SeamlessEffectFrame> seamless_effect_frame(
    core::Rect bounds, double scale, core::AffineTransform world,
    const std::optional<core::AffineTransform>& world_to_owner) noexcept {
  const auto* area = active_area;
  if (!area || !(scale > 0.0)) return std::nullopt;
  const auto world_to_pattern = core::inverse(area->area_to_world);
  if (!world_to_pattern) return std::nullopt;
  const core::AffineTransform pixels{1.0 / scale, 0.0, 0.0, 1.0 / scale, bounds.x, bounds.y};
  // A scope raster is already in world units; its owner comes from the mapping.
  auto owner = world;
  auto raster_to_world = core::compose(world, pixels);
  if (world_to_owner) {
    const auto owner_to_world = core::inverse(*world_to_owner);
    if (!owner_to_world) return std::nullopt;
    owner = *owner_to_world;
    raster_to_world = pixels;
  }
  // Same anchoring as a Seamless Fill: the owner's origin, not the tile's.
  const auto owner_to_pattern = core::compose(*world_to_pattern, owner);
  auto pixels_to_pattern = core::compose(*world_to_pattern, raster_to_world);
  pixels_to_pattern.tx -= owner_to_pattern.tx;
  pixels_to_pattern.ty -= owner_to_pattern.ty;
  return SeamlessEffectFrame{area, pixels_to_pattern};
}

sk_sp<SkShader> seamless_effect_noise_shader(
    const core::ScalarNoiseSettings& noise, core::Rect bounds, double scale,
    core::AffineTransform world, const std::optional<core::AffineTransform>& world_to_owner,
    core::EvaluationQuality quality) {
  if (!noise.seamless) return {};
  const auto frame = seamless_effect_frame(bounds, scale, world, world_to_owner);
  const auto tiling = frame ? core::scalar_noise_tiling(noise, frame->area->basis, noise_tile_axes(*frame->area))
                            : std::nullopt;
  if (!tiling) return {};
  // The stage samples in raster pixels, so one pixel steps the identity.
  return scalar_noise_shader(noise, core::compose(tiling->pattern_to_domain, frame->pixels_to_pattern),
                             quality, {1, 0}, {0, 1}, &*tiling);
}

EffectWrap EffectWrap::plan(const core::DrawItem& item) noexcept {
  EffectWrap wrap;
  const auto* area = active_area;
  if (!area || area->width <= 0 || area->height <= 0) return wrap;
  // Any filter with a Wrap Edges setting, Off included: Off confines the filter to
  // the tile, so what it spreads past an edge must not come back through the copies.
  // Also a graph with a Data result (a Material's Height, Normal, AO...): it is opaque across its
  // whole raster, 0 where nothing is drawn, so past the tile's edges its wrapped copies would
  // paint those zeros over the opposite side. Confined to the tile, the copies tile it.
  const bool wraps = std::ranges::any_of(item.style_program, [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const core::EvaluatedEffect& effect) {
      return effect_is_active(effect) && (core::effect_wraps_tile_edges(effect.type) ||
                                          (effect.fx_graph && effect.fx_graph->output_shows_data));
    });
  });
  // Stacks that re-raster their input elsewhere (Corner Pin inputs, the viewport of
  // Spectral Refraction, the depth Image's own raster of Depth of Field) keep their
  // own bounds and do not wrap.
  const bool own_raster = std::ranges::any_of(item.style_program, [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const core::EvaluatedEffect& effect) {
      return effect_is_active(effect) && (effect.type == core::EffectType::corner_pin ||
                                          effect.type == core::EffectType::spectral_refraction ||
                                          effect.type == core::EffectType::focus_blur);
    });
  });
  if (!wraps || own_raster) return wrap;
  const auto world_to_pattern = core::inverse(area->area_to_world);
  if (!world_to_pattern) return wrap;
  const auto owner_to_pattern = core::compose(*world_to_pattern, owner_world(item));
  const auto pattern_to_owner = core::inverse(owner_to_pattern);
  if (!pattern_to_owner) return wrap;
  auto effect_bounds = local_effect_bounds(item);
  const auto content_bounds = local_effect_bounds(item, false);
  if (effect_bounds.empty()) return wrap;
  effect_bounds = core::padded(effect_bounds, read_reach(item));
  const double width = area->width, height = area->height;
  // Everything the stack reads and writes stays inside the tile on the axes that
  // repeat: nothing to wrap.
  const auto in_tile = core::transformed_bounds(effect_bounds, owner_to_pattern);
  const bool inside_x = in_tile.x >= -width * .5 && in_tile.x + in_tile.width <= width * .5;
  const bool inside_y = in_tile.y >= -height * .5 && in_tile.y + in_tile.height <= height * .5;
  if ((inside_x || !area->horizontal) && (inside_y || !area->vertical)) return wrap;
  wrap.active_ = true;
  wrap.owner_to_pattern_ = owner_to_pattern;
  wrap.pattern_to_owner_ = *pattern_to_owner;
  wrap.width_ = width;
  wrap.height_ = height;
  wrap.a_ = area->basis.a;
  wrap.b_ = area->basis.b;
  wrap.horizontal_ = area->horizontal;
  wrap.vertical_ = area->vertical;
  wrap.reach_ = content_bounds.empty() ? 0.0 : std::max({
      content_bounds.x - effect_bounds.x, content_bounds.y - effect_bounds.y,
      (effect_bounds.x + effect_bounds.width) - (content_bounds.x + content_bounds.width),
      (effect_bounds.y + effect_bounds.height) - (content_bounds.y + content_bounds.height), 0.0});
  return wrap;
}

core::Rect EffectWrap::raster_bounds(core::Rect bounds) const noexcept {
  if (!active_) return bounds;
  // Along an axis that does not repeat the stack keeps its own extent.
  const auto content = core::transformed_bounds(bounds, owner_to_pattern_);
  core::Rect cell{-width_ * .5, -height_ * .5, width_, height_};
  if (!horizontal_) {
    cell.x = content.x;
    cell.width = content.width;
  }
  if (!vertical_) {
    cell.y = content.y;
    cell.height = content.height;
  }
  const auto owner_cell = core::transformed_bounds(cell, pattern_to_owner_);
  return bounds_union(bounds, core::padded(owner_cell, reach_));
}

WrapIdentity EffectWrap::identity() const noexcept {
  if (!active_) return {};
  const auto& m = owner_to_pattern_;
  return {m.a, m.b, m.c, m.d, m.tx, m.ty, width_, height_, b_.x, a_.y,
          horizontal_ ? 1.0 : 0.0, vertical_ ? 1.0 : 0.0};
}

void EffectWrap::fold(SkSurface& current, core::Rect bounds, double scale) const {
  const auto to_tile = raster_to_tile(owner_to_pattern_, bounds, scale, 0.0, 0.0);
  SkMatrix to_raster;
  if (!to_tile.invert(&to_raster)) return;
  const double texel = std::max(std::hypot(to_tile.getScaleX(), to_tile.getSkewY()),
                                std::hypot(to_tile.getSkewX(), to_tile.getScaleY()));
  const double margin = kMarginTexels * texel;
  const auto content = core::transformed_bounds(bounds, owner_to_pattern_);
  // Along an axis that does not repeat, the fold keeps the content's own extent.
  core::Rect cell{-width_ * .5 - margin, -height_ * .5 - margin, width_ + 2 * margin, height_ + 2 * margin};
  if (!horizontal_) {
    cell.x = content.x;
    cell.width = content.width;
  }
  if (!vertical_) {
    cell.y = content.y;
    cell.height = content.height;
  }
  const auto snapshot = current.makeImageSnapshot();
  if (!snapshot) return;
  auto& canvas = *current.getCanvas();
  canvas.save();
  canvas.resetMatrix();
  canvas.clear(SK_ColorTRANSPARENT);
  canvas.setMatrix(to_raster);
  canvas.clipRect(SkRect::MakeXYWH(float(cell.x), float(cell.y), float(cell.width), float(cell.height)));
  // Every copy whose content reaches the tile, in lattice order: the order is the
  // same from every cell, so the folded tile is periodic.
  int copies{};
  for_each_area_translation({a_, b_}, horizontal_, vertical_, content, cell, [&](core::Point t) {
    if (++copies > kMaximumFoldCopies) return;
    canvas.save();
    canvas.translate(float(t.x), float(t.y));
    canvas.concat(to_tile);
    canvas.drawImage(snapshot, 0, 0, SkSamplingOptions(SkFilterMode::kLinear));
    canvas.restore();
  });
  canvas.restore();
}

void EffectWrap::fold_input(SkSurface& current, core::Rect bounds, double scale) {
  if (!active_ || folded_) return;
  fold(current, bounds, scale);
  folded_ = true;
}

void EffectWrap::prepare_stage(SkSurface& current, core::Rect bounds, double scale, core::EffectType type,
                               core::EffectWrapEdges edges) {
  if (!active_ || container_effect(type) || pointwise_color_effect(type)) return;
  fold_input(current, bounds, scale);
  const auto& runtime = wrap_shader();
  const auto snapshot = current.makeImageSnapshot();
  if (!runtime || !snapshot) return;
  const auto to_tile = raster_to_tile(owner_to_pattern_, bounds, scale, width_, height_);
  SkMatrix to_raster;
  if (!to_tile.invert(&to_raster)) return;
  const auto applied = core::effective_wrap_edges(type, edges);
  const bool horizontal = applied == core::EffectWrapEdges::both || applied == core::EffectWrapEdges::horizontal;
  const bool vertical = applied == core::EffectWrapEdges::both || applied == core::EffectWrapEdges::vertical;
  // A seamless artboard's other axis reads the input as any artboard does.
  const float mode_x = !horizontal_ ? kFreeEdge : horizontal ? kWrapEdge : kHardEdge;
  const float mode_y = !vertical_ ? kFreeEdge : vertical ? kWrapEdge : kHardEdge;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("source") = snapshot->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
                                                 SkSamplingOptions(SkFilterMode::kLinear));
  builder.uniform("toTile") = SkV4{to_tile.getScaleX(), to_tile.getSkewY(), to_tile.getSkewX(), to_tile.getScaleY()};
  builder.uniform("toTileOffset") = SkV2{to_tile.getTranslateX(), to_tile.getTranslateY()};
  builder.uniform("toRaster") = SkV4{to_raster.getScaleX(), to_raster.getSkewY(), to_raster.getSkewX(),
                                     to_raster.getScaleY()};
  builder.uniform("toRasterOffset") = SkV2{to_raster.getTranslateX(), to_raster.getTranslateY()};
  builder.uniform("size") = SkV2{float(width_), float(height_)};
  builder.uniform("shift") = SkV2{float(b_.x), float(a_.y)};
  builder.uniform("wraps") = SkV2{mode_x, mode_y};
  auto shader = builder.makeShader();
  if (!shader) return;
  auto& canvas = *current.getCanvas();
  canvas.save();
  canvas.resetMatrix();
  SkPaint paint;
  paint.setShader(std::move(shader));
  paint.setBlendMode(SkBlendMode::kSrc);
  canvas.drawPaint(paint);
  canvas.restore();
}

std::optional<WrapCell> EffectWrap::cell(core::Rect bounds, double scale, core::EffectType type,
                                         core::EffectWrapEdges edges, double max_pixels) const noexcept {
  if (!active_ || !horizontal_ || !vertical_ || !(scale > 0.0) || !(max_pixels >= 1.0)) return std::nullopt;
  const auto applied = core::effective_wrap_edges(type, edges);
  const bool wrap_x = applied == core::EffectWrapEdges::both || applied == core::EffectWrapEdges::horizontal;
  const bool wrap_y = applied == core::EffectWrapEdges::both || applied == core::EffectWrapEdges::vertical;
  if (!wrap_x && !wrap_y) return std::nullopt;
  const auto& m = pattern_to_owner_;
  const double area_scale = std::abs(m.a * m.d - m.b * m.c);
  if (!(area_scale > 0.0)) return std::nullopt;
  // Raster pixels per area-local unit, bounded by the pixel budget.
  double density = scale * std::sqrt(area_scale);
  density = std::min(density, std::sqrt(max_pixels / (width_ * height_)));
  WrapCell cell;
  cell.width = std::max(1, int(std::lround(width_ * density)));
  cell.height = std::max(1, int(std::lround(height_ * density)));
  const auto wrapped = [](double shift, double size, int pixels) {
    const auto value = long(std::lround(shift / size * pixels)) % pixels;
    return int(value < 0 ? value + pixels : value);
  };
  cell.shift_x = wrapped(b_.x, width_, cell.width);
  cell.shift_y = wrapped(a_.y, height_, cell.height);
  cell.wrap_x = wrap_x;
  cell.wrap_y = wrap_y;
  cell.tile_width = width_;
  cell.tile_height = height_;
  cell.owner_area_scale = area_scale;
  // Cell pixels -> area-local (tile corner at -W/2, -H/2) -> owner-local -> raster pixels.
  const core::AffineTransform cell_to_area{width_ / cell.width, 0.0, 0.0, height_ / cell.height,
                                           -width_ * .5, -height_ * .5};
  const core::AffineTransform owner_to_raster{scale, 0.0, 0.0, scale, -bounds.x * scale, -bounds.y * scale};
  cell.cell_to_raster = core::compose(owner_to_raster, core::compose(pattern_to_owner_, cell_to_area));
  return cell;
}

void EffectWrap::clip(SkCanvas& target) const {
  if (!active_) return;
  // In the Pattern's cell image the tile's edges fall on whole pixels, so the
  // antialiased clip gives neighbouring copies complementary coverage.
  std::array<SkPoint, 4> corners{SkPoint::Make(float(-width_ * .5), float(-height_ * .5)),
                                 SkPoint::Make(float(width_ * .5), float(-height_ * .5)),
                                 SkPoint::Make(float(width_ * .5), float(height_ * .5)),
                                 SkPoint::Make(float(-width_ * .5), float(height_ * .5))};
  sk_matrix(pattern_to_owner_).mapPoints(corners);
  SkPathBuilder tile;
  tile.moveTo(corners[0]);
  for (std::size_t index = 1; index < corners.size(); ++index) tile.lineTo(corners[index]);
  tile.close();
  target.clipPath(tile.detach(), true);
}

}  // namespace vecto::renderer::detail
