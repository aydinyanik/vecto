#include "skia_navigation_stand_in.hpp"
#include "skia_refinement_yield.hpp"

#include "skia_effect_render_budget.hpp"
#include "skia_reaction_diffusion.hpp"
#include "skia_render_caches.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/gpu_memory_pressure.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>

namespace vecto::renderer {
namespace {

core::CanvasProjection projection_of(const core::EvaluatedScene& scene, const NavigationStandIn::View& view) {
  return core::make_canvas_projection(scene.artboard_bounds, view.logical_width, view.logical_height,
                                      view.device_scale, view.camera);
}

// The pages only: their artwork is what the kept picture stands in for.
void draw_pages(SkCanvas& canvas, const core::EvaluatedScene& scene) {
  SkPaint page;
  page.setAntiAlias(true);
  if (scene.artboards.empty()) {
    const auto& bounds = scene.artboard_bounds;
    set_working_color(page, scene.artboard_color);
    canvas.drawRect(SkRect::MakeXYWH(static_cast<float>(bounds.x), static_cast<float>(bounds.y),
                                     static_cast<float>(bounds.width), static_cast<float>(bounds.height)), page);
    return;
  }
  for (const auto& board : scene.artboards) {
    SkPathBuilder outline;
    outline.moveTo(static_cast<float>(board.world_quad[0].x), static_cast<float>(board.world_quad[0].y));
    for (std::size_t corner = 1; corner < board.world_quad.size(); ++corner) {
      outline.lineTo(static_cast<float>(board.world_quad[corner].x), static_cast<float>(board.world_quad[corner].y));
    }
    outline.close();
    set_working_color(page, board.color);
    canvas.drawPath(outline.detach(), page);
  }
}

}  // namespace

struct NavigationBaseLevel::Impl final {
  // The largest side of the picture: the effect size limit.
  static constexpr double kMaximumSide = 4096.0;

  sk_sp<SkImage> picture;
  core::Rect world{};  // document rectangle the picture shows
  bool stale{true};
  sk_sp<SkSurface> surface;  // of the render in progress
  // The document's effect results at this scale live beside the view's, never instead of them.
  RenderCaches caches;
  EffectRenderBudget budget;
  std::uint64_t sequence_generation{~std::uint64_t{0}};
  std::shared_ptr<std::atomic<bool>> step_finished;  // the last step's GPU work

  [[nodiscard]] static bool renderable(const core::EvaluatedScene& scene) {
    if (scene.artboard_bounds.empty()) return false;
    if (scene.layers_3d && !scene.layers_3d->layers.empty()) return false;
    if (detail::reaction_diffusion_running_live(scene)) return false;
    return std::ranges::none_of(scene.items, [](const core::DrawItem& item) { return bool(item.particle_batch); });
  }

  void finish_render() {
    surface.reset();
    caches.clear();
    stale = false;
  }
};

NavigationBaseLevel::NavigationBaseLevel() : impl_(std::make_unique<Impl>()) {}

NavigationBaseLevel::~NavigationBaseLevel() = default;

void NavigationBaseLevel::content_changed() noexcept { impl_->stale = true; }

void NavigationBaseLevel::reset() noexcept {
  impl_->picture.reset();
  impl_->surface.reset();
  impl_->caches.clear();
  impl_->stale = true;
}

bool NavigationBaseLevel::service(GrDirectContext& context, SkSurface& working, const core::EvaluatedScene& scene,
                                  const CanvasOverlay* overlay) {
  auto& state = *impl_;
  if (state.step_finished) {
    context.checkAsyncWorkCompletion();
    if (!state.step_finished->load()) return true;
    state.step_finished.reset();
  }
  if (!state.stale) return false;
  if (core::GpuMemoryPressure::instance().status().waiting) return false;
  if (!Impl::renderable(scene)) {
    state.picture.reset();
    state.finish_render();
    return false;
  }

  const auto world = scene.artboard_bounds;
  const double scale = std::min(1.0, Impl::kMaximumSide / std::max(world.width, world.height));
  const int width = std::max(1, static_cast<int>(std::ceil(world.width * scale)));
  const int height = std::max(1, static_cast<int>(std::ceil(world.height * scale)));
  if (!state.surface || state.surface->width() != width || state.surface->height() != height) {
    state.surface = working.makeSurface(working.imageInfo().makeWH(width, height));
    state.sequence_generation = ~std::uint64_t{0};
  }
  if (!state.surface) {
    state.finish_render();  // no room for it now; the next content change tries again
    return false;
  }
  if (state.sequence_generation != scene.generation) {
    state.budget.begin_sequence();
    state.sequence_generation = scene.generation;
  }
  state.budget.begin_pass();
  const bool budgeted = !state.budget.stuck();

  core::CanvasProjection projection;
  projection.scale = scale;
  projection.offset = {-world.x * scale, -world.y * scale};
  projection.device_scale = 1.0;
  SceneDrawMetrics drawn;
  bool abandoned = false;
  {
    const RenderCacheScope caches(state.caches);
    const EffectRenderBudgetScope render_budget(budgeted ? &state.budget : nullptr);
    // Background work like a Final refinement: input abandons the step (skia_refinement_yield.hpp),
    // whose rasters then stay unfinished, and a later service call draws it again.
    const RefinementYieldScope yield_to_input(&context);
    const SceneDrawOverrides overrides{.full_redraw = true};
    drawn = draw_evaluated_scene(*state.surface->getCanvas(), scene, static_cast<std::uint32_t>(width),
                                 static_cast<std::uint32_t>(height), {}, width, height, 1.0, nullptr, nullptr,
                                 overlay, false, &projection, &overrides);
    abandoned = yield_to_input.abandoned();
  }
  // Its unfinished rasters render again next time: a new sequence, so the budget does not read that
  // as no progress (EffectRenderBudget::stuck) and render everything at once.
  if (abandoned) state.sequence_generation = ~std::uint64_t{0};
  const bool rasters_left = abandoned || (budgeted && state.budget.deferred() != 0);
  if (!rasters_left) {
    if (!drawn.effect_surface_failures) {
      state.picture = state.surface->makeImageSnapshot();
      state.world = world;
    }
    state.finish_render();
  }

  // One step at a time on the GPU: the canvas frame that follows waits for one step at most.
  auto finished = std::make_shared<std::atomic<bool>>(false);
  GrFlushInfo flush;
  flush.fFinishedContext = new std::shared_ptr<std::atomic<bool>>(finished);
  flush.fFinishedProc = [](GrGpuFinishedContext finished_context) {
    auto* flag = static_cast<std::shared_ptr<std::atomic<bool>>*>(finished_context);
    (*flag)->store(true);
    delete flag;
  };
  context.flush(flush);
  context.submit();
  state.step_finished = std::move(finished);
  return true;
}

void NavigationBaseLevel::draw(SkCanvas& canvas) const {
  const auto& state = *impl_;
  if (!state.picture) return;
  const auto destination = SkRect::MakeXYWH(static_cast<float>(state.world.x), static_cast<float>(state.world.y),
                                            static_cast<float>(state.world.width),
                                            static_cast<float>(state.world.height));
  canvas.drawImageRect(state.picture, destination, SkSamplingOptions(SkFilterMode::kLinear));
}

void NavigationStandIn::keep(sk_sp<SkImage> picture, const View& view) {
  picture_ = std::move(picture);
  view_ = view;
}

void NavigationStandIn::clear() noexcept { picture_.reset(); }

void NavigationStandIn::reset() noexcept {
  clear();
  base_.reset();
}

void NavigationStandIn::draw(SkCanvas& working, const core::EvaluatedScene& scene, const CanvasOverlay* overlay,
                             const View& view) const {
  SkAutoCanvasRestore restore(&working, true);
  working.resetMatrix();
  const auto workspace = overlay
      ? overlay->background_palette.workspace[overlay->light_workspace_background ? 1 : 0]
      : kCanvasBackground;
  working.clear(sk_color(workspace));
  if (scene.artboard_bounds.empty()) return;

  const auto target = projection_of(scene, view);
  const double target_scale = target.scale * target.device_scale;
  {
    SkAutoCanvasRestore pages(&working, true);
    working.translate(static_cast<float>(target.offset.x * target.device_scale),
                      static_cast<float>(target.offset.y * target.device_scale));
    working.scale(static_cast<float>(target_scale), static_cast<float>(target_scale));
    draw_pages(working, scene);
    base_.draw(working);
  }
  if (!picture_) return;

  // Kept pixels -> document -> pixels of the new view.
  const auto source = projection_of(scene, view_);
  const double source_scale = source.scale * source.device_scale;
  if (!(source_scale > 0.0) || !(target_scale > 0.0)) return;
  const double scale = target_scale / source_scale;
  const double x = target.offset.x * target.device_scale - source.offset.x * source.device_scale * scale;
  const double y = target.offset.y * target.device_scale - source.offset.y * source.device_scale * scale;
  const bool exact = scale == 1.0 && x == std::round(x) && y == std::round(y);
  working.translate(static_cast<float>(x), static_cast<float>(y));
  working.scale(static_cast<float>(scale), static_cast<float>(scale));
  // The working image can be larger than the view it showed; only that part is a picture.
  const auto shown = SkRect::MakeWH(static_cast<float>(view_.pixel_width), static_cast<float>(view_.pixel_height));
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  working.drawImageRect(picture_, shown, shown,
                        SkSamplingOptions(exact ? SkFilterMode::kNearest : SkFilterMode::kLinear), &paint,
                        SkCanvas::kStrict_SrcRectConstraint);
}

}  // namespace vecto::renderer
