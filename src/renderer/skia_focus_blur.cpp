#include "skia_focus_blur.hpp"

#include "focus_blur_aperture.hpp"
#include "focus_blur_compute.hpp"
#include "skia_adapter_conversions.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_lens_aperture.hpp"
#include "skia_render_caches.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"

#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/focus_blur.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/playback_cache.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"

#include <algorithm>
#include <cmath>
#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

namespace vecto::renderer::detail {
namespace {

// ------------------------------------------------------------ persistent scene stores
// One P0 store per (effect, owner, raster size), least recently used first out.
// Stores are accounted in the shared playback ledger; when it is full the store
// serves this draw only and is released after its GPU work.
struct StoreEntry final {
  core::Uuid effect;
  core::Uuid owner;
  std::uint32_t width{};
  std::uint32_t height{};
  std::shared_ptr<BufferComputeStore> store;
  std::shared_ptr<void> lease;
  std::uint64_t used{};
};

struct FocusBlurStores final {
  std::vector<StoreEntry> entries;
  std::uint64_t clock{};
};

constexpr std::size_t kRetainedStores = 4;

std::shared_ptr<BufferComputeStore> scene_store(SkSurface& surface, const core::Uuid& effect, const core::Uuid& owner,
                                                std::uint32_t width, std::uint32_t height, std::uint64_t bytes) {
  auto& cache = render_caches().get<FocusBlurStores>();
  ++cache.clock;
  for (auto& entry : cache.entries) {
    if (entry.effect == effect && entry.owner == owner && entry.width == width && entry.height == height &&
        entry.store->bytes() >= bytes) {
      entry.used = cache.clock;
      return entry.store;
    }
  }
  std::erase_if(cache.entries, [&](const StoreEntry& entry) { return entry.effect == effect && entry.owner == owner; });
  auto store = make_buffer_compute_store(surface, bytes);
  if (!store) {
    return nullptr;
  }
  auto lease = core::PlaybackCache::instance().reserve(bytes, false, true);
  if (!lease) {
    return store;
  }
  while (cache.entries.size() >= kRetainedStores) {
    const auto oldest = std::min_element(cache.entries.begin(), cache.entries.end(),
        [](const StoreEntry& a, const StoreEntry& b) { return a.used < b.used; });
    cache.entries.erase(oldest);
  }
  cache.entries.push_back({effect, owner, width, height, store, std::move(lease), cache.clock});
  return store;
}

// ------------------------------------------------------------ surfaces
sk_sp<SkSurface> top_left_surface(SkSurface& target, const SkImageInfo& info) {
  return SkSurfaces::RenderTarget(target.recordingContext(), skgpu::Budgeted::kYes, info, 0, kTopLeft_GrSurfaceOrigin,
                                  nullptr);
}

void add_metrics(SceneDrawMetrics& metrics, const SceneDrawMetrics& result) {
  metrics.gpu_readbacks += result.gpu_readbacks;
  accumulate_quality_failures(metrics, result);
  metrics.effect_surface_allocations += result.effect_surface_allocations;
  metrics.effect_stages += result.effect_stages;
  metrics.draw_calls += result.draw_calls;
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes, result.largest_effect_surface_bytes);
}

// The depth Image drawn pixel-aligned into the FX raster, premultiplied by its coverage.
sk_sp<SkImage> draw_depth(SkSurface& target, const core::EvaluatedEffect& effect, core::AffineTransform world,
                          core::Rect bounds, double scale, int width, int height, SceneDrawMetrics& metrics) {
  const auto to_owner = core::inverse(world);
  if (!effect.focus_blur_depth_scene || !to_owner) {
    return nullptr;
  }
  auto surface = top_left_surface(target, working_info(width, height));
  if (!surface) {
    return nullptr;
  }
  ++metrics.effect_surface_allocations;
  auto& canvas = *surface->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  canvas.scale(static_cast<float>(scale), static_cast<float>(scale));
  canvas.translate(static_cast<float>(-bounds.x), static_cast<float>(-bounds.y));
  canvas.concat(sk_matrix(*to_owner));
  if (effect.focus_blur_depth_ai) {
    // One image and no appearance: drawn directly, smoothly scaled up to the picture.
    for (const auto& item : effect.focus_blur_depth_scene->items) {
      SkAutoCanvasRestore saved(&canvas, true);
      canvas.concat(sk_matrix(item.world_matrix));
      detail::draw_linked_image(canvas, item, metrics);
    }
    return surface->makeImageSnapshot();
  }
  core::CanvasProjection projection;
  projection.scale = 1;
  projection.device_scale = 1;
  const auto result = draw_evaluated_scene(canvas, *effect.focus_blur_depth_scene, width, height, {}, width, height, 1,
                                           nullptr, nullptr, nullptr, false, &projection);
  add_metrics(metrics, result);
  return surface->makeImageSnapshot();
}

// The runner's main input is RGBA F16; Full precision stages arrive as F32. Below
// the view's raster scale (`factor` < 1) the input is resampled to the work raster.
sk_sp<SkImage> half_input(SkSurface& target, const sk_sp<SkImage>& input, double factor, int width, int height,
                          SceneDrawMetrics& metrics) {
  if (input->colorType() == kRGBA_F16_SkColorType && factor >= 1.0) {
    return input;
  }
  auto surface = top_left_surface(target, working_info(width, height));
  if (!surface) {
    return nullptr;
  }
  ++metrics.effect_surface_allocations;
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  auto& canvas = *surface->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  canvas.scale(static_cast<float>(factor), static_cast<float>(factor));
  const SkSamplingOptions sampling = factor >= 1.0 ? SkSamplingOptions{} : SkSamplingOptions{SkFilterMode::kLinear};
  canvas.drawImage(input, 0, 0, sampling, &paint);
  ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}

// Pixels of the depth Image per owner unit, or 0 when it is not a decoded image.
// Zoomed in past them, the view raster holds no detail the image lacks, while the
// edge analysis and the hidden-surface fill depend on the raster's pixel size: the
// FX works at the image's own resolution there, so its result does not change
// with zoom.
double depth_pixel_scale(const core::EvaluatedEffect& effect) {
  // AI depth is far coarser than the picture, which must keep its own detail.
  if (effect.focus_blur_depth_ai) {
    return 0.0;
  }
  if (!effect.focus_blur_depth_scene || effect.focus_blur_depth_bounds.width <= 0.0) {
    return 0.0;
  }
  for (const auto& item : effect.focus_blur_depth_scene->items) {
    if (item.image_pixels && item.image_pixels->width > 0) {
      return static_cast<double>(item.image_pixels->width) / effect.focus_blur_depth_bounds.width;
    }
  }
  return 0.0;
}

// ------------------------------------------------------------ lens maps
// A lens parameter needs a per-pixel map only when a Field varies it over the raster.
bool varies(const core::EvaluatedEffect& effect, std::string_view property) {
  const bool mapped = std::any_of(effect.parameter_maps.begin(), effect.parameter_maps.end(),
                                  [&](const auto& map) { return map.property == property; });
  return mapped && !uniform_effect_parameter(effect, property);
}

double lens_value(const core::EvaluatedEffect& effect, const core::FocusBlurParameter& parameter) {
  if (const auto uniform = uniform_effect_parameter(effect, parameter.property)) {
    return *uniform;
  }
  return effect.focus_blur.*parameter.member;
}

// The frame's breathing scale this frame. A Field on Focus Distance or Focal Length counts
// when it is uniform over the raster, as it does for the lens.
double breathing_scale(const core::EvaluatedEffect& effect) {
  auto settings = effect.focus_blur;
  settings.focus_distance = lens_value(effect, core::kFocusBlurParameters[0]);
  settings.focal_length = lens_value(effect, core::kFocusBlurParameters[2]);
  return core::focus_blur_breathing_scale(settings);
}

// Lens breathing: the finished frame scaled about the depth image's centre, inside the frame of
// the FX's own content (`source_bounds`, the render) only, so the blur is computed where the
// depth pass lines up. Breathing Edges fills what a zoom out leaves at that frame's edges;
// outside it the result passes through.
bool draw_breathing(SkSurface& output, const sk_sp<SkImage>& result, const core::EvaluatedEffect& effect,
                    core::Rect bounds, core::Rect source_bounds, double scale, double factor, int view_width,
                    int view_height, double breathing) {
  static const auto program = SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader image;
    uniform float4 frame;  // left, top, right, bottom in view pixels
    uniform float2 centre;
    uniform float inverseScale;
    uniform int edge;  // FocusBlurBreathingEdge: mirror, clamp, transparent
    half4 main(float2 p) {
      float2 q = centre + (p - centre) * inverseScale;
      float2 low = frame.xy;
      float2 high = frame.zw;
      if (edge == 2 && (q.x < low.x || q.y < low.y || q.x > high.x || q.y > high.y)) {
        return half4(0);
      }
      if (edge == 0) {
        float2 size = high - low;
        q = low + size - abs(mod(q - low, 2 * size) - size);
      }
      q = clamp(q, low + 0.5, max(low + 0.5, high - 0.5));
      return image.eval(q);
    })")).effect;
  if (!program) {
    return false;
  }
  const auto to_raster = [&](core::Rect rect) {
    return SkRect::MakeXYWH(static_cast<float>((rect.x - bounds.x) * scale), static_cast<float>((rect.y - bounds.y) * scale),
                            static_cast<float>(rect.width * scale), static_cast<float>(rect.height * scale));
  };
  const auto view = SkRect::MakeWH(static_cast<float>(view_width), static_cast<float>(view_height));
  auto frame = source_bounds.width > 0.0 && source_bounds.height > 0.0 ? to_raster(source_bounds) : view;
  if (!frame.intersect(view)) {
    return true;
  }
  // The depth image's centre: its visual bounds may be padded, but evenly.
  const auto& depth = effect.focus_blur_depth_bounds;
  const auto centre = depth.width > 0.0 && depth.height > 0.0 ? to_raster(depth) : frame;
  // The work raster covers the view raster's extent at `factor`.
  const auto to_view = SkMatrix::Scale(static_cast<float>(1.0 / factor), static_cast<float>(1.0 / factor));
  SkRuntimeShaderBuilder builder(program);
  builder.child("image") = result->makeShader(SkTileMode::kClamp, SkTileMode::kClamp,
                                              SkSamplingOptions{SkCubicResampler::CatmullRom()}, &to_view);
  builder.uniform("frame") = SkV4{frame.left(), frame.top(), frame.right(), frame.bottom()};
  builder.uniform("centre") = SkV2{centre.centerX(), centre.centerY()};
  builder.uniform("inverseScale") = static_cast<float>(1.0 / breathing);
  builder.uniform("edge") = static_cast<int>(effect.focus_blur.breathing_edge);
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(builder.makeShader());
  output.getCanvas()->drawRect(frame, paint);
  return true;
}

// A lens map holds up to four values per pixel; a blend-free draw writes alpha as data.
const SkRuntimeEffect* lens_map_program() {
  static const auto program = [] {
    auto result = SkRuntimeEffect::MakeForShader(SkString(R"(
      uniform shader p0; uniform shader p1; uniform shader p2; uniform shader p3;
      float4 main(float2 p) {
        return float4(p0.eval(p).r, p1.eval(p).r, p2.eval(p).r, p3.eval(p).r);
      })"));
    return result.effect;
  }();
  return program.get();
}

struct LensMapValue final {
  std::string_view property;
  double authored;
};

// Lens parameters per F32 image, in raster pixels, with no colour conversion.
sk_sp<SkImage> draw_lens_map(SkSurface& target, const core::EvaluatedEffect& effect, std::array<LensMapValue, 4> values,
                             core::Rect bounds, double scale, int width, int height, SceneDrawMetrics& metrics) {
  const auto* program = lens_map_program();
  if (!program) {
    return nullptr;
  }
  auto surface = top_left_surface(target, SkImageInfo::Make(width, height, kRGBA_F32_SkColorType, kPremul_SkAlphaType));
  if (!surface) {
    return nullptr;
  }
  ++metrics.effect_surface_allocations;
  SkRuntimeShaderBuilder builder(sk_ref_sp(program));
  const std::array<const char*, 4> names{"p0", "p1", "p2", "p3"};
  for (std::size_t slot = 0; slot < values.size(); ++slot) {
    auto shader = effect_parameter(effect, values[slot].property, values[slot].authored, bounds, scale);
    if (!shader) {
      return nullptr;
    }
    builder.child(names[slot]) = std::move(shader);
  }
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(builder.makeShader());
  surface->getCanvas()->drawPaint(paint);
  ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}

LensMapValue lens_map_value(const core::EvaluatedEffect& effect, std::size_t parameter) {
  const auto& spec = core::kFocusBlurParameters[parameter];
  return {spec.property, effect.focus_blur.*spec.member};
}

// The Field-free constant that fills a lens map's unused alpha.
constexpr LensMapValue kLensMapOne{"", 1.0};

FocusBlurComputeView compute_view(core::FocusBlurView view) {
  switch (view) {
    case core::FocusBlurView::focus:
      return FocusBlurComputeView::focus;
    case core::FocusBlurView::layers:
      return FocusBlurComputeView::layers;
    case core::FocusBlurView::layer_0:
      return FocusBlurComputeView::layer_0;
    case core::FocusBlurView::layer_1:
      return FocusBlurComputeView::layer_1;
    case core::FocusBlurView::layer_2:
      return FocusBlurComputeView::layer_2;
    case core::FocusBlurView::result:
      break;
  }
  return FocusBlurComputeView::result;
}

// Cells of a source level across its radius: the gather's sampling density.
std::uint32_t minimum_cells(core::EvaluationQuality quality) {
  switch (quality) {
    case core::EvaluationQuality::interactive:
      return 3;
    case core::EvaluationQuality::preview:
      return 5;
    case core::EvaluationQuality::final:
      break;
  }
  return 8;
}

// The atlas of the effect's artwork aperture; empty keeps the iris. Every quality reads the
// same 256 x 256 level of the energy capture, so the kernel does not change with quality.
// `wired` is an aperture image wired in an FX Graph; it replaces the artwork.
sk_sp<SkImage> artwork_aperture(SkSurface& output, const core::EvaluatedEffect& effect, core::EvaluationQuality quality,
                                SceneDrawMetrics& metrics, const sk_sp<SkImage>& wired) {
  if (!effect.lens_scene && !wired) {
    return nullptr;
  }
  constexpr int kTaps = 64;  // lens_aperture needs a kernel size in its chain; the atlas reads the chain.
  const auto kernel = lens_aperture(output, effect, kTaps, quality, metrics, wired);
  if (!kernel) {
    return nullptr;
  }
  const auto level = std::ranges::find_if(kernel->levels, [](const auto& image) {
    return image->width() == kFocusBlurApertureEdge;
  });
  return level == kernel->levels.end() ? nullptr : focus_blur_aperture_atlas(output, *level, metrics);
}

}  // namespace

double focus_blur_scene_scale(const core::DrawItem& item) {
  for (const auto& style : item.style_program) {
    for (const auto& effect : style.effects) {
      if (effect.type == core::EffectType::focus_blur && effect_is_active(effect)) {
        return depth_pixel_scale(effect);
      }
    }
  }
  return 0.0;
}

bool draw_focus_blur(SkSurface& output, const core::EvaluatedEffect& effect, const core::Uuid& owner,
                     core::AffineTransform world, core::Rect bounds, core::Rect source_bounds, double scale,
                     core::EvaluationQuality quality,
                     const sk_sp<SkImage>& input, SceneDrawMetrics& metrics, const sk_sp<SkImage>& wired_aperture) {
  if (!input) {
    return false;
  }
  const auto& settings = effect.focus_blur;
  const int view_width = input->width(), view_height = input->height();
  const double native = depth_pixel_scale(effect);
  const double work_scale = native > 0.0 ? std::min(scale, native) : scale;
  const double factor = work_scale / scale;
  const int width = std::max(1, static_cast<int>(std::ceil(view_width * factor)));
  const int height = std::max(1, static_cast<int>(std::ceil(view_height * factor)));
  const auto beauty = half_input(output, input, factor, width, height, metrics);
  const auto depth = draw_depth(output, effect, world, bounds, work_scale, width, height, metrics);
  if (!beauty || !depth) {
    return false;
  }
  bool varying = false;
  for (std::size_t parameter = 0; parameter < core::kFocusBlurIrisParameter; ++parameter) {
    varying = varying || varies(effect, core::kFocusBlurParameters[parameter].property);
  }
  bool iris_varying = varies(effect, core::kFocusBlurBladesProperty);
  for (std::size_t parameter = core::kFocusBlurIrisParameter; parameter < core::kFocusBlurBreathingParameter; ++parameter) {
    iris_varying = iris_varying || varies(effect, core::kFocusBlurParameters[parameter].property);
  }
  const bool scene = settings.view != core::FocusBlurView::focus;
  // The scene (P0) does not depend on the lens: a new atlas never rebuilds it.
  const auto aperture = settings.view == core::FocusBlurView::result ? artwork_aperture(output, effect, quality, metrics,
                                                                                        wired_aperture)
                                                                     : nullptr;
  auto layout = focus_blur_layout(static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), scene, varying,
                                  iris_varying, bool(aperture));
  if (layout.job_bytes > std::numeric_limits<std::uint32_t>::max() ||
      layout.store_bytes > std::numeric_limits<std::uint32_t>::max()) {
    return false;
  }
  auto& d = layout.dispatch;
  d.view = static_cast<std::uint32_t>(compute_view(settings.view));
  d.minimum_cells = minimum_cells(quality);
  d.focus_distance = static_cast<float>(lens_value(effect, core::kFocusBlurParameters[0]));
  d.f_stop = static_cast<float>(lens_value(effect, core::kFocusBlurParameters[1]));
  d.focal_length = static_cast<float>(lens_value(effect, core::kFocusBlurParameters[2]));
  d.sensor_width = static_cast<float>(lens_value(effect, core::kFocusBlurParameters[3]));
  d.blur_scale = static_cast<float>(lens_value(effect, core::kFocusBlurParameters[4]));
  d.maximum_blur = static_cast<float>(lens_value(effect, core::kFocusBlurParameters[5]));
  d.blade_curvature = static_cast<float>(lens_value(effect, core::kFocusBlurParameters[core::kFocusBlurIrisParameter]));
  d.iris_rotation = static_cast<float>(lens_value(effect, core::kFocusBlurParameters[core::kFocusBlurIrisParameter + 1]));
  d.iris_aspect = static_cast<float>(lens_value(effect, core::kFocusBlurParameters[core::kFocusBlurIrisParameter + 2]));
  const auto uniform_blades = uniform_effect_parameter(effect, core::kFocusBlurBladesProperty);
  const double blades = uniform_blades ? *uniform_blades : static_cast<double>(settings.blades);
  d.lens_maps |= static_cast<std::uint32_t>(std::clamp<long>(std::lround(blades), 0, core::kFocusBlurMaximumBlades))
                 << kFocusBlurBladesShift;
  d.unit_millimeters = static_cast<float>(core::focus_blur_unit_millimeters(settings.depth_unit));
  const double image_width = effect.focus_blur_depth_bounds.width > 0 ? effect.focus_blur_depth_bounds.width * work_scale
                                                                       : static_cast<double>(width);
  d.image_width_pixels = static_cast<float>(image_width);
  FocusBlurInputs inputs{beauty, depth, nullptr, nullptr, nullptr, aperture};
  if (varying) {
    const auto value = [&](std::size_t parameter) { return lens_map_value(effect, parameter); };
    inputs.lens_a = draw_lens_map(output, effect, {value(0), value(1), value(2), kLensMapOne}, bounds, work_scale, width,
                                  height, metrics);
    inputs.lens_b = draw_lens_map(output, effect, {value(3), value(4), value(5), kLensMapOne}, bounds, work_scale, width,
                                  height, metrics);
    if (!inputs.lens_a || !inputs.lens_b) {
      return false;
    }
  }
  if (iris_varying) {
    const LensMapValue blades_map{core::kFocusBlurBladesProperty, static_cast<double>(settings.blades)};
    const auto iris = core::kFocusBlurIrisParameter;
    inputs.iris = draw_lens_map(output, effect,
                                {blades_map, lens_map_value(effect, iris), lens_map_value(effect, iris + 1),
                                 lens_map_value(effect, iris + 2)},
                                bounds, work_scale, width, height, metrics);
    if (!inputs.iris) {
      return false;
    }
  }
  std::shared_ptr<BufferComputeStore> store;
  if (scene) {
    store = scene_store(output, effect.effect, owner, d.width, d.height, layout.store_bytes);
    if (!store) {
      return false;
    }
  }
  auto surface = top_left_surface(output, working_info(width, height));
  if (!surface) {
    return false;
  }
  ++metrics.effect_surface_allocations;
  const auto passes = focus_blur_passes(d, scene).size();
  if (!focus_blur_compute(*surface, inputs, layout, std::move(store))) {
    return false;
  }
  metrics.draw_calls += passes;
  const auto result = surface->makeImageSnapshot();
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  if (factor >= 1.0) {
    output.getCanvas()->drawImage(result, 0, 0, SkSamplingOptions{}, &paint);
  } else {
    // The work raster covers the view raster's extent at `factor`.
    const auto source = SkRect::MakeWH(static_cast<float>(view_width * factor), static_cast<float>(view_height * factor));
    output.getCanvas()->drawImageRect(result, source,
                                      SkRect::MakeWH(static_cast<float>(view_width), static_cast<float>(view_height)),
                                      SkSamplingOptions{SkFilterMode::kLinear}, &paint, SkCanvas::kFast_SrcRectConstraint);
  }
  ++metrics.draw_calls;
  const double breathing = breathing_scale(effect);
  if (breathing != 1.0) {
    if (!draw_breathing(output, result, effect, bounds, source_bounds, scale, factor, view_width, view_height,
                        breathing)) {
      return false;
    }
    ++metrics.draw_calls;
  }
  return true;
}

}  // namespace vecto::renderer::detail
