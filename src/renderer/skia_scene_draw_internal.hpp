#pragma once
#include "skia_st_map.hpp"
#include "skia_procedural_texture.hpp"
#include "skia_focus_blur.hpp"
#include "skia_mosaic.hpp"
#include "skia_halftone_fx.hpp"

#include "skia_render_caches.hpp"
#include "skia_image_draw.hpp"
#include "skia_scene_draw.hpp"
#include "skia_recursive_repeat.hpp"
#include "skia_color_adjustments.hpp"
#include "skia_delta_keyer.hpp"
#include "skia_effect_opacity.hpp"
#include "skia_effect_input_snapshot.hpp"
#include "skia_lens_distortion.hpp"
#include "skia_swirl.hpp"
#include "skia_light_wrap.hpp"
#include "skia_tone.hpp"
#include "skia_refine_matte.hpp"
#include "skia_growth_solver.hpp"
#include "skia_rain_drops.hpp"
#include "skia_speed_lines.hpp"
#include "skia_lens_flare.hpp"
#include "skia_kuwahara.hpp"
#include "skia_sharpen.hpp"
#include "skia_round_corners.hpp"
#include "skia_stroke_fx.hpp"
#include "skia_distance_fx.hpp"
#include "skia_combine_channels.hpp"
#include "skia_ambient_occlusion_fx.hpp"
#include "skia_curvature_fx.hpp"
#include "skia_height_gradient.hpp"
#include "skia_compression_cleanup.hpp"
#include "skia_ink_lines.hpp"
#include "skia_deflicker.hpp"
#include "skia_nan_cleanup.hpp"
#include "skia_video_denoise.hpp"
#include "skia_flow_blur.hpp"
#include "skia_crosshatch.hpp"
#include "skia_display_effect.hpp"
#include "skia_seamless_blend.hpp"
#include "skia_sdf_blend.hpp"
#include "skia_vignette.hpp"
#include "skia_color_simplify.hpp"
#include "skia_remove_small_details.hpp"
#include "skia_flood_fill.hpp"
#include "skia_edge_smoothing.hpp"

#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>

class SkCanvas;
class SkImage;
class SkPaint;
class SkShader;
class SkSurface;

namespace vecto::core {
struct PatternLatticeBasis;
struct ScalarNoiseTiling;
}  // namespace vecto::core

namespace vecto::renderer::detail {
void clear_image_cache() noexcept;
void prune_image_cache();
// A stage that draws many source frames in sequence calls this after each one, so
// its earlier frames count against the image budget instead of staying resident
// for the rest of the scene draw.
void end_image_working_set();
void clear_effect_cache() noexcept;
void prune_datamosh_checkpoints() noexcept;
void prune_effect_cache(SceneDrawMetrics&);
void clear_material_cache() noexcept;
void clear_blend_mesh_cache() noexcept;
void clear_brush_cache();
void clear_stroke_outline_cache() noexcept;
void clear_halftone_batch_cache() noexcept;
std::size_t draw_halftone_batch(SkCanvas&, std::span<const core::DrawItem>,
    core::AffineTransform board_inverse, SceneDrawMetrics&);
bool draw_brush(SkCanvas&, const core::DrawItem&,
                const core::EvaluatedAppearanceEntry&, SceneDrawMetrics&);
void warm_color_adjustments();
bool draw_linked_image(SkCanvas&, const core::DrawItem&, SceneDrawMetrics&);
// Paint Layer tiles in the item's local space; false when the item has no raster.
bool draw_paint_raster(SkCanvas&, const core::DrawItem&, SceneDrawMetrics&);
void clear_paint_tile_cache() noexcept;
// While alive on this thread, CPU canvases draw Paint Layers far below tile
// resolution from block-averaged levels instead of full-resolution images.
class ReducedPaintTileScope final {
 public:
  ReducedPaintTileScope() noexcept;
  ~ReducedPaintTileScope();
  ReducedPaintTileScope(const ReducedPaintTileScope&) = delete;
  ReducedPaintTileScope& operator=(const ReducedPaintTileScope&) = delete;
 private:
  bool previous_;
};
// One progressively reduced Gaussian level: blur by `sigma` input pixels, then
// shrink by `reduction`. Shared by projected shadows and camera depth of field.
sk_sp<SkImage> projected_blur_level(SkCanvas&, const sk_sp<SkImage>& input,
                                    float sigma, float reduction, SceneDrawMetrics&);

bool draw_point_selection_tag_nodes(SkCanvas& canvas,
    std::span<const PathNodeOverlay> nodes, const core::CanvasProjection& projection,
    double device_scale);


struct ReusableSkPath final {
  std::weak_ptr<const core::CanonicalPath> owner;
  SkPathBuilder builder;
  SkPath path;
  std::size_t element_count{};
  bool seeded{};
  const core::CanonicalPath* return_key{};
  std::weak_ptr<const core::CanonicalPath> return_owner;
};

// The one CanonicalPath to SkPath conversion (skia_path_conversion.inc).
void update_sk_path(SkPathBuilder& path, const core::CanonicalPath& source);
[[nodiscard]] SkPath sk_path(const core::CanonicalPath& source);

void begin_path_cache_frame();
[[nodiscard]] const SkPath& cached_sk_path(
    const std::shared_ptr<const core::CanonicalPath>& source,
    SceneDrawMetrics& metrics);
void visit_cached_sk_paths(std::span<const core::DrawItem>, SceneDrawMetrics&,
    const std::function<void(const SkPath&)>&);

[[nodiscard]] const SkPath& recycled_transient_sk_path(
    const std::shared_ptr<const core::CanonicalPath>& source,
    ReusableSkPath& reusable, SceneDrawMetrics& metrics);

void return_recycled_transient_sk_path(
    ReusableSkPath& reusable, SceneDrawMetrics& metrics);

void draw_background_grid(SkCanvas& canvas, const core::CanvasProjection& projection,
                          double logical_width, double logical_height,
                          const core::SnapPreferences& preferences, core::Color color);
void draw_pointer_grid(SkCanvas& canvas, const core::CanvasProjection& projection,
                       const CanvasOverlay& overlay, std::uint32_t pixel_width,
                       std::uint32_t pixel_height, double device_scale);
void draw_maze_handles(SkCanvas&, const core::CanvasProjection&, const CanvasOverlay&, double device_scale);
void draw_graph_node_handles(SkCanvas&, const core::CanvasProjection&, const CanvasOverlay&, double device_scale);
void draw_snapping_feedback(SkCanvas& canvas, const core::CanvasProjection& projection,
                            const CanvasOverlay& overlay, std::uint32_t pixel_width,
                            std::uint32_t pixel_height, double device_scale);

void draw_pen_preview(SkCanvas& canvas, const PenPreviewOverlay& preview,
                      const core::CanvasProjection& projection,
                      double device_scale);
void draw_pencil_preview(SkCanvas& canvas, const PencilPreviewOverlay& preview,
                         const core::CanvasProjection& projection,
                         double device_scale);
void warm_material_pipelines(SkCanvas& canvas);
void apply_material_paint(const core::EvaluatedAppearanceEntry& entry,
                          const core::DrawItem& item, SkCanvas& canvas,
                          SkPaint& paint, core::EvaluationQuality quality,
                          SceneDrawMetrics& metrics);
void apply_material_paint(const core::EvaluatedAppearanceLayer& layer,
                          const core::DrawItem& item, SkCanvas& canvas,
                          SkPaint& paint, core::EvaluationQuality quality,
                          SceneDrawMetrics& metrics);
[[nodiscard]] sk_sp<SkShader> evaluated_fill_shader(
    const core::EvaluatedAppearanceEntry& entry,
    core::EvaluationQuality quality, const SkCanvas& canvas);
[[nodiscard]] bool draw_material_parameter_mesh(
    SkCanvas& canvas, const core::MaterialParameterMesh* mesh,
    const std::shared_ptr<const core::CanonicalPath>& clip_path,
    const SkPaint& paint, SceneDrawMetrics& metrics);
void draw_material_mesh_or_path(
    SkCanvas& canvas, const core::MaterialParameterMesh* mesh,
    const std::shared_ptr<const core::CanonicalPath>& path,
    const SkPaint& paint, SceneDrawMetrics& metrics);
// The progress covered by one band of a Smooth Blend sweep and by its neighbours;
// a neighbour of 0 means the band ends the sweep on that side.
struct SmoothSweepSpacing final {
  double before{};
  double width{};
  double after{};
};

// A point of the band from p1 to p2, with p0 and p3 on the neighbouring steps.
[[nodiscard]] core::Point smooth_sweep_point(core::Point p0, core::Point p1, core::Point p2,
                                             core::Point p3, double amount,
                                             SmoothSweepSpacing spacing) noexcept;

[[nodiscard]] bool draw_smooth_blend_mesh(
    SkCanvas& canvas, std::span<const core::DrawItem> samples,
    core::AffineTransform board_inverse,
    const core::CanvasProjection& projection,
    double device_scale, core::EvaluationQuality quality,
    SceneDrawMetrics& metrics);

[[nodiscard]] bool draw_path_length_stroke(
    SkCanvas& canvas, const core::DrawItem& item,
    const core::EvaluatedAppearanceEntry& entry,
    SceneDrawMetrics& metrics);

[[nodiscard]] bool effect_is_active(
    const core::EvaluatedEffect& effect) noexcept;
[[nodiscard]] core::AffineTransform film_grain_canvas_mapping_transform(
    const core::DrawItem& item) noexcept;
[[nodiscard]] sk_sp<SkShader> film_grain_shader(
    const core::EvaluatedEffect& effect, core::Rect bounds,
    double raster_scale, core::EvaluationQuality quality,
    core::AffineTransform world_matrix, const sk_sp<SkImage>& input_image);
// Field-driven noise parameters: each shader's red channel holds the value at the pixel the
// noise is evaluated at (effect_parameter, a Field program). Null keeps the authored value.
struct NoiseShaderControls final {
  sk_sp<SkShader> offset_x, offset_y, scale_x, scale_y, rotation;
  [[nodiscard]] bool any() const noexcept { return offset_x || offset_y || scale_x || scale_y || rotation; }
};
// `tiling` makes the noise Seamless on its period lattice; `map` then leads into
// the tiled domain, and Rotation and `controls` do not apply.
[[nodiscard]] sk_sp<SkShader> scalar_noise_shader(
    const core::ScalarNoiseSettings& noise, core::AffineTransform map,
    core::EvaluationQuality quality, core::Point pixel_dx = {1,0}, core::Point pixel_dy = {0,1},
    const core::ScalarNoiseTiling* tiling = nullptr, const NoiseShaderControls* controls = nullptr);
// An FX's Seamless noise inside the active Pattern, sampled in the stage raster's
// pixels: `bounds` and `scale` describe the raster, `world` its owner (ignored when
// `world_to_owner` marks a world-space scope raster). Null when Seamless does not
// apply (outside a Pattern, Off, or a degenerate tile); callers then draw free noise.
[[nodiscard]] sk_sp<SkShader> seamless_effect_noise_shader(
    const core::ScalarNoiseSettings& noise, core::Rect bounds, double scale,
    core::AffineTransform world, const std::optional<core::AffineTransform>& world_to_owner,
    core::EvaluationQuality quality);
[[nodiscard]] sk_sp<SkShader> light_ramp_shader(const std::vector<core::GradientStop>& stops,
    core::BlendColorSpace space = core::BlendColorSpace::oklch, bool longest_hue_route = false);
[[nodiscard]] sk_sp<SkShader> light_rays_shader(SkSurface&,const core::EvaluatedEffect&,
    core::Rect bounds,core::Rect source,double scale,core::EvaluationQuality,
    const sk_sp<SkImage>& input,const sk_sp<SkImage>& occluders,SceneDrawMetrics&);
[[nodiscard]] sk_sp<SkShader> noise_texture_shader(const core::EvaluatedEffect&,
    core::Rect bounds, core::Rect source_bounds, double raster_scale,
    core::EvaluationQuality, const sk_sp<SkImage>& input, core::AffineTransform world = {});
// GPU-resident image for `pixels`. Inside a ProgressiveDrawScope a large still
// first returns its preview (a provisional stage) while the full image uploads
// in bounded bands over the following frames; other draws upload it at once.
[[nodiscard]] sk_sp<SkImage> resident_image(SkCanvas&, const std::shared_ptr<const core::ImagePixels>&, SceneDrawMetrics&);
// True inside a live presentation's ProgressiveDrawScope on this thread.
[[nodiscard]] bool progressive_draw_active() noexcept;
[[nodiscard]] std::optional<std::chrono::steady_clock::time_point> progressive_draw_deadline() noexcept;
// True when the enclosing ProgressiveDrawScope lets draws wait for their GPU work until its deadline.
[[nodiscard]] bool progressive_gpu_wait_allowed() noexcept;
[[nodiscard]] sk_sp<SkShader> transition_shader(SkCanvas&, const core::EvaluatedEffect&,
    core::Rect bounds, core::Rect source_bounds, double raster_scale, core::EvaluationQuality,
    const sk_sp<SkImage>& input, SceneDrawMetrics&, core::AffineTransform world = {},
    const GraphSideImage& wired_luma = {});
[[nodiscard]] sk_sp<SkShader> slice_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, core::Rect source_bounds, double raster_scale, core::EvaluationQuality,
    const sk_sp<SkImage>& input, SceneDrawMetrics&);
[[nodiscard]] sk_sp<SkShader> kaleidoscope_shader(const core::EvaluatedEffect&,
    core::Rect bounds, core::Rect source_bounds, double raster_scale, core::EvaluationQuality,
    const sk_sp<SkImage>& input);
[[nodiscard]] sk_sp<SkShader> coordinate_space_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, double raster_scale, core::EvaluationQuality,
    const sk_sp<SkImage>& input, SceneDrawMetrics&);
[[nodiscard]] sk_sp<SkShader> fragment_shift_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, core::Rect source_bounds, double raster_scale,
    const sk_sp<SkImage>& input, SceneDrawMetrics&);
[[nodiscard]] sk_sp<SkShader> databend_shader(const core::EvaluatedEffect&,
    core::Rect bounds, core::Rect source_bounds, double raster_scale, const sk_sp<SkImage>& input);
[[nodiscard]] bool draw_morphology_effect(SkSurface&, const core::EvaluatedEffect&, core::Rect,
    double, const sk_sp<SkImage>&, SceneDrawMetrics&);
[[nodiscard]] sk_sp<SkShader> pixel_sort_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, core::Rect source_bounds, double raster_scale, core::EvaluationQuality,
    const sk_sp<SkImage>& input, SceneDrawMetrics&);
[[nodiscard]] sk_sp<SkShader> transform_effect_shader(const core::EvaluatedEffect&,
    core::Rect bounds, core::Rect source_bounds, double raster_scale, const sk_sp<SkImage>& input);
[[nodiscard]] sk_sp<SkShader> channel_shuffle_shader(const core::EvaluatedEffect&,
    core::Rect bounds, core::Rect source_bounds, double raster_scale, const sk_sp<SkImage>& input);
[[nodiscard]] sk_sp<SkShader> unmultiply_shader(const core::EvaluatedEffect&, const sk_sp<SkImage>& input);
[[nodiscard]] sk_sp<SkShader> posterize_shader(const core::EvaluatedEffect&, const sk_sp<SkImage>& input,
    sk_sp<SkShader> red, sk_sp<SkShader> green, sk_sp<SkShader> blue);
[[nodiscard]] sk_sp<SkShader> gradient_map_shader(const core::EvaluatedEffect&,
    core::Rect bounds, double raster_scale, const sk_sp<SkImage>& input);
[[nodiscard]] sk_sp<SkShader> normal_map_shader(SkSurface&, const core::EvaluatedEffect&,
    double raster_scale, const sk_sp<SkImage>& input, SceneDrawMetrics&);
[[nodiscard]] sk_sp<SkImage> surface_source_image(SkSurface&, const std::shared_ptr<const core::EvaluatedScene>&,
    core::Point origin, core::Point frame, core::EvaluationQuality, SceneDrawMetrics&);
[[nodiscard]] sk_sp<SkShader> surface_map_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, core::Rect source_bounds, double raster_scale, core::EvaluationQuality,
    const sk_sp<SkImage>& input, const sk_sp<SkShader>& backdrop, SceneDrawMetrics&,
    GraphSideImages graph_sides = {});
[[nodiscard]] sk_sp<SkShader> contour_lines_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, double raster_scale, const sk_sp<SkImage>& input, SceneDrawMetrics&);
[[nodiscard]] sk_sp<SkShader> exponential_glow_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, double raster_scale, const sk_sp<SkImage>& input, SceneDrawMetrics&);
[[nodiscard]] sk_sp<SkShader> bloom_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, double raster_scale, core::EvaluationQuality, const sk_sp<SkImage>& input, SceneDrawMetrics&);
[[nodiscard]] sk_sp<SkShader> halation_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, double raster_scale, core::EvaluationQuality, const sk_sp<SkImage>& input, SceneDrawMetrics&);
[[nodiscard]] bool draw_streaks(SkSurface&, const core::EvaluatedEffect&, core::Rect bounds,
    double raster_scale, core::EvaluationQuality, const sk_sp<SkImage>& input, SceneDrawMetrics&);
[[nodiscard]] sk_sp<SkShader> bevel_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, core::Rect source_bounds, double raster_scale, core::EvaluationQuality,
    const sk_sp<SkImage>& input, const sk_sp<SkImage>& stroke_mask, SceneDrawMetrics&,
    core::AffineTransform world = {});
[[nodiscard]] sk_sp<SkShader> noise_deform_shader(
    const core::EvaluatedEffect& effect, core::Rect effect_bounds,
    core::Rect source_bounds, double raster_scale,
    core::EvaluationQuality quality, const sk_sp<SkImage>& input_image, core::AffineTransform world = {});
[[nodiscard]] sk_sp<SkShader> pixelate_shader(
    const core::EvaluatedEffect& effect, core::Rect effect_bounds,
    core::Rect source_bounds, double raster_scale,
    const sk_sp<SkImage>& input_image);
[[nodiscard]] sk_sp<SkShader> neighborhood_shader(
    const core::EvaluatedEffect& effect, double raster_scale,
    const sk_sp<SkImage>& input_image);
[[nodiscard]] sk_sp<SkShader> dither_shader(SkSurface& target,
    const core::EvaluatedEffect& effect, core::Rect bounds, double raster_scale,
    core::AffineTransform world_matrix, const sk_sp<SkImage>& input_image,
    SceneDrawMetrics& metrics,
    core::EvaluationQuality quality = core::EvaluationQuality::preview);
[[nodiscard]] sk_sp<SkShader> chromatic_aberration_shader(
    const core::EvaluatedEffect& effect, double raster_scale,
    const sk_sp<SkImage>& input_image, const sk_sp<SkShader>& backdrop);

[[nodiscard]] bool has_live_effects(const core::DrawItem& item) noexcept;
void draw_lens_aperture_preview(SkCanvas& canvas, const core::EvaluatedEffect& effect,
                               int width, int height);
[[nodiscard]] bool draw_live_effect_item(
    SkCanvas& canvas, const core::DrawItem& item,
    core::EvaluationQuality quality, SceneDrawMetrics& metrics,
    bool force_raster = false,
    const std::function<void(SkCanvas&)>& draw_input = {},
    std::shared_ptr<const std::uint8_t> input_identity = {}, std::size_t input_index = 0,
    bool source_grid = false, // Edge history must keep the current grid, without quality resampling.
    const EffectScopeSources* scope_sources = nullptr); // Objects of an FX Layer, for SDF Blend.

}  // namespace vecto::renderer::detail
