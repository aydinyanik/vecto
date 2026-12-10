#pragma once
// One FX stage: a single filter applied to the image the caller holds in `current`.
// The FX stack runs its filters through run_effect_stage one after another. Every
// input the stage reads is named here, so a caller other than the stack can supply
// its own input and keep the result.

#include "skia_graph_side_image.hpp"
#include "skia_light_caster.hpp"

#include "include/core/SkRefCnt.h"

#include <cstdint>
#include <functional>
#include <vector>

class SkCanvas;
class SkImage;
class SkShader;
class SkSurface;

namespace vecto::core {
struct DrawItem;
struct EvaluatedAppearanceEntry;
struct EvaluatedEffect;
struct EvaluatedStyleProgram;
struct Rect;
struct Uuid;
enum class EvaluationQuality : std::uint8_t;
enum class MaskPlacement;
enum class MaskTarget;
}  // namespace vecto::core

namespace vecto::renderer {
class HistogramProbe;
struct SceneDrawMetrics;
}  // namespace vecto::renderer

namespace vecto::renderer::detail {

class EffectWrap;
class StageSurfaces;
struct CornerPinRasters;
struct EffectScopeSources;

struct EffectStageContext final {
  SkCanvas& target;
  SceneDrawMetrics& metrics;
  const core::DrawItem& item;
  // The style whose stack is running, and the object's own (untagged) appearance.
  const core::EvaluatedStyleProgram& style;
  const std::vector<core::EvaluatedAppearanceEntry>& base;
  core::EvaluationQuality quality;
  const EffectScopeSources* scope_sources;
  const core::Rect& source_bounds;

  // The raster frame. A Corner Pin with its own input raster replaces it.
  core::Rect& bounds;
  double& raster_scale;
  int& width;
  int& height;

  // Holds the stage input on entry and the stage output on return.
  sk_sp<SkSurface>& current;
  StageSurfaces& stage_surfaces;
  HistogramProbe& histogram;
  CornerPinRasters& pin_rasters;
  const sk_sp<SkShader>& backdrop;
  const sk_sp<SkImage>& reached_artwork;
  const std::uint64_t& effect_pass;

  std::function<void(SkCanvas&, const std::vector<core::EvaluatedAppearanceEntry>&)> draw_entries;
  std::function<sk_sp<SkImage>(core::MaskTarget, const core::Uuid&, core::MaskPlacement)> mask_stack;
  // The image a Lens Flare's Dirt input stage produced earlier in this pass.
  std::function<sk_sp<SkImage>(const core::EvaluatedEffect&)> dirt_stage_output;
  // The stack's Pattern wrap, prepared for this stage; null when the stack does not wrap.
  const EffectWrap* wrap{};
  // The object's whole effect area before any view window, and its drawing in another
  // frame: what a light stage reads beyond a windowed raster (skia_light_caster.hpp).
  core::Rect caster_bounds{};
  LightCasterDraw draw_caster{};
};

// Runs one filter without its Masks. `analysis` is the Delta Keyer's denoised
// analysis image; it is empty for every other filter. `graph_sides` holds the images an FX
// Graph wires into the filter's side inputs (skia_graph_side_image.hpp).
void run_effect_stage(const EffectStageContext& context, const core::EvaluatedEffect& effect,
                      const sk_sp<SkImage>& analysis, GraphSideImages graph_sides = {});

}  // namespace vecto::renderer::detail
