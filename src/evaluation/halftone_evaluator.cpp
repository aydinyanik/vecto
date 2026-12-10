#include "halftone_evaluator.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "effector_field_evaluator.hpp"
#include "scalar_noise_evaluator.hpp"
#include "generated_selection_evaluation.hpp"
#include "halftone_cache.hpp"
#include "halftone_glyph_marks.hpp"
#include "vecto/geometry/halftone_glyphs.hpp"
#include "vecto/geometry/marker_shapes.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <array>

namespace vecto::core {
namespace {
double channel_value(Color color, HalftoneChannel channel) {
  const auto linear = color_in_space(color, ColorSpace::linear_srgb);
  color = color_in_space(color, ColorSpace::srgb);
  const auto r = std::clamp(color.red, 0.0, 1.0), g = std::clamp(color.green, 0.0, 1.0),
      b = std::clamp(color.blue, 0.0, 1.0);
  const auto high = std::max({r,g,b}), low = std::min({r,g,b}), delta = high-low;
  switch (channel) {
    case HalftoneChannel::luminosity: return std::clamp(.2126*linear.red+.7152*linear.green+.0722*linear.blue, 0.0, 1.0);
    case HalftoneChannel::red: return r;
    case HalftoneChannel::green: return g;
    case HalftoneChannel::blue: return b;
    case HalftoneChannel::alpha: return std::clamp(color.alpha, 0.0, 1.0);
    case HalftoneChannel::saturation: return high > 0 ? delta/high : 0;
    case HalftoneChannel::hue:
      if (delta <= 1e-12) return 0;
      return std::fmod((high == r ? (g-b)/delta : high == g ? (b-r)/delta+2 : (r-g)/delta+4)/6+1, 1.0);
  }
  return 0;
}
// Halftone marks are the shared unit point markers (geometry/marker_shapes.hpp).
std::shared_ptr<const CanonicalPath> shared_mark_path(HalftoneShape shape) {
  switch (shape) {
    case HalftoneShape::triangle: return geometry::shared_unit_marker_path(MarkerShape::triangle);
    case HalftoneShape::square: return geometry::shared_unit_marker_path(MarkerShape::square);
    case HalftoneShape::diamond: return geometry::shared_unit_marker_path(MarkerShape::diamond);
    case HalftoneShape::hexagon: return geometry::shared_unit_marker_path(MarkerShape::hexagon);
    case HalftoneShape::circle:
    case HalftoneShape::custom:
    case HalftoneShape::characters:
    case HalftoneShape::shape_set: break;
  }
  return geometry::shared_unit_marker_path(MarkerShape::circle);
}
void sampled_color(DrawItem& item, Color color) {
  item.color = color;
  for (auto& layer : item.appearance_layers) { layer.color = color; layer.material = {}; }
  const auto tint = [&](EvaluatedAppearanceEntry& entry) {
    entry.color = color; entry.material = {}; entry.path_length_material.reset();
    entry.blend_paint.reset(); entry.material_mesh.reset(); entry.sdf_sources.clear();
  };
  for (auto& entry : item.appearance_program) tint(entry);
  for (auto& style : item.style_program) for (auto& entry : style.entries) tint(entry);
}
}
std::vector<DrawItem> evaluate_halftone(const EvalContext& eval, const Document& document, const GenerateModifierIntent& generator,
    const Uuid& owner, AffineTransform world, const GeometryReferenceResolver& geometry,
    const AppearanceProbeResolver& source_probe, const AppearanceProbeResolver& effector_probe, double time_seconds, const SoundAudioResolver& audio,
    std::optional<EvaluationWarning>& warning, std::shared_ptr<HalftoneEvaluationCache>& storage) {
  const auto fail = [&](std::string text) { warning = EvaluationWarning{generator.id, std::move(text), false}; return std::vector<DrawItem>{}; };
  const auto& h = generator.halftone;
  auto source = h.source;
  if (!source && !generator.children.empty()) source = generator.children.front();
  if (!source) return fail("Halftone needs a source child or an explicit appearance reference");
  const auto inv = inverse(world);
  if (!inv || !source_probe) return fail("Halftone appearance sampling is unavailable");
  if (!storage) storage = std::make_shared<HalftoneEvaluationCache>();
  const auto retained = storage->get(document.id(), generator.id);
  auto& cache = *retained; // Stable even if a custom reference recursively evaluates another generator.
  // One generator-local pitch in both axes. Extents crop a fixed lattice;
  // resizing the region never stretches the pitch, marks, or grid phase.
  const auto first_row = static_cast<int>(std::ceil(-h.height/(2*h.spacing)-.5));
  const auto end_row = static_cast<int>(std::ceil(h.height/(2*h.spacing)-.5));
  const auto columns = [&](int row) {
    const auto offset = row % 2 != 0 ? h.row_offset/100 : 0;
    return std::pair{static_cast<int>(std::ceil(-h.width/(2*h.spacing)-.5-offset)),
        static_cast<int>(std::ceil(h.width/(2*h.spacing)-.5-offset))};
  };
  if (end_row-first_row > 65536) return fail("Halftone grid exceeds its 65536-mark budget; increase Spacing");
  std::size_t count{};
  for (auto row = first_row; row < end_row; ++row) {
    const auto [first, end] = columns(row);
    count += end-first;
    if (count > 65536) return fail("Halftone grid exceeds its 65536-mark budget; increase Spacing");
  }
  if (!count) return {};
  if (cache.width != h.width || cache.height != h.height || cache.spacing != h.spacing ||
      cache.offset != h.row_offset || cache.world != world) {
    cache.anchors.clear(); cache.positions.clear();
    cache.anchors.reserve(count); cache.positions.reserve(count);
    for (auto row = first_row; row < end_row; ++row) {
      const auto [first, end] = columns(row);
      const auto offset = row % 2 != 0 ? h.row_offset/100 : 0;
      for (auto column = first; column < end; ++column) {
        const Point anchor{(column+.5+offset)*h.spacing, (row+.5)*h.spacing};
        cache.anchors.push_back(anchor); cache.positions.push_back(transform_point(world, anchor));
      }
    }
    cache.width = h.width; cache.height = h.height; cache.spacing = h.spacing;
    cache.offset = h.row_offset; cache.world = world;
  }
  auto sampled = source_probe(*source, cache.positions);
  if (sampled.warning || sampled.colors.size() != count)
    return fail(sampled.warning.value_or("Halftone source publication is incomplete"));
  if (cache.colors != sampled.colors || cache.channel != h.channel || cache.invert != h.invert) {
    cache.colors = std::move(sampled.colors); cache.channel = h.channel; cache.invert = h.invert;
    std::vector<double> values; values.reserve(count);
    for (const auto color : cache.colors) {
      const auto value = channel_value(color, h.channel);
      values.push_back(h.invert ? 1-value : value);
    }
    // Resolve each distinct sampled value once per curve edit, without a LUT
    // approximation. Flat areas and repeated image samples share the exact solve.
    cache.inputs = values;
    std::ranges::sort(cache.inputs);
    cache.inputs.erase(std::unique(cache.inputs.begin(), cache.inputs.end()), cache.inputs.end());
    cache.input_indices.resize(count);
    for (std::size_t i = 0; i < count; ++i)
      cache.input_indices[i] = std::lower_bound(cache.inputs.begin(), cache.inputs.end(), values[i])-cache.inputs.begin();
    cache.profile.clear();
  }
  if (cache.profile != h.remap) {
    cache.responses.clear(); cache.responses.reserve(cache.inputs.size());
    for (const auto input : cache.inputs)
      cache.responses.push_back(std::sqrt(std::clamp(evaluate_spline_profile(h.remap, input).value_or(0), 0.0, 1.0)));
    cache.profile = h.remap;
  }
  // Built-in and Custom shapes have one mark; glyph shapes choose one per cell.
  const bool glyphs = halftone_uses_glyphs(h.shape);
  std::vector<HalftoneMark> marks(1);
  if (glyphs) {
    auto set = halftone_glyph_marks(document, generator, geometry, warning);
    if (set.error) return fail(std::move(*set.error));
    if (set.notice) warning = EvaluationWarning{generator.id, std::move(*set.notice), false};
    marks = std::move(set.marks);
  } else if (h.shape == HalftoneShape::custom) {
    if (!h.custom_shape || !geometry) return fail("Halftone needs a custom vector shape reference");
    auto& items = marks.front().items;
    items = geometry(*h.custom_shape);
    std::erase_if(items, [](const auto& item) { return !item.path || !item.image_key.empty() || item.path->elements.empty(); });
    if (items.empty()) return fail("Halftone custom reference has no vector geometry");
    Rect bounds = items.front().transformed_bounds;
    for (const auto& item : items) bounds = united(bounds, item.transformed_bounds);
    const auto extent = std::max(bounds.width, bounds.height);
    if (extent <= 1e-12) return fail("Halftone custom shape has empty bounds");
    auto& normalize = marks.front().normalize;
    normalize.a = normalize.d = 1/extent;
    normalize.tx = -(bounds.x+bounds.width/2)/extent;
    normalize.ty = -(bounds.y+bounds.height/2)/extent;
  } else {
    DrawItem mark;
    mark.owner = mark.source = generator.id;
    mark.path = shared_mark_path(h.shape);
    mark.halftone_mark = true;
    mark.local_bounds = mark.path->bounds;
    mark.color = Color{0,0,0,255};
    if (document.appearance.appearance_of(generator.id)) apply_appearance_program(document, generator.id, mark, &warning);
    marks.front().items.push_back(std::move(mark));
  }
  std::size_t largest_mark{};
  for (const auto& mark : marks) largest_mark = std::max(largest_mark, mark.items.size());
  if (!largest_mark) return {};
  if (largest_mark*std::size_t(count) > 262144) return fail("Halftone custom output exceeds its 262144-item budget");
  std::vector<AffineTransform> placements;
  std::vector<std::uint32_t> indices, chosen;
  placements.reserve(count); indices.reserve(count);
  if (glyphs) chosen.reserve(count);
  const auto angle = h.rotation*std::numbers::pi/180;
  const auto cosine = std::cos(angle), sine = std::sin(angle);
  // Cycling cells switch glyphs Cycle Rate times per second of document time.
  const auto cycle_step = h.cycle_rate > 0 && std::isfinite(time_seconds)
      ? static_cast<std::uint64_t>(std::max(0.0, std::floor(time_seconds*h.cycle_rate))) : std::uint64_t{};
  for (std::uint32_t index = 0; index < count; ++index) {
    if (cache.colors[index].alpha <= 1e-12) continue;
    const auto response = cache.responses[cache.input_indices[index]];
    std::uint32_t glyph{};
    auto size = h.spacing*h.size*response;
    if (glyphs) {
      // Responses hold the square root of the remapped tone (area mapping).
      const auto tone = response*response;
      const auto pick = halftone_cell_random(h.seed, index, 1);
      // Every step draws its own share of cells, so different cells change each time.
      const bool cycling = h.cycle > 0 && h.cycle_rate > 0 &&
          halftone_cell_random(h.seed, index, 2+2*cycle_step) < h.cycle;
      const auto cycle_pick = cycling ? halftone_cell_random(h.seed, index, 3+2*cycle_step) : 0.0;
      glyph = static_cast<std::uint32_t>(
          geometry::halftone_glyph_index(marks.size(), tone, h.fit, pick, cycling, cycle_pick));
      if (glyph >= marks.size() || marks[glyph].items.empty()) continue;
      if (h.fit == HalftoneGlyphFit::tone) size = h.spacing*h.size;
    }
    if (size <= 1e-12) continue;
    placements.push_back({cosine*size, sine*size, -sine*size, cosine*size,
        cache.anchors[index].x, cache.anchors[index].y});
    indices.push_back(index);
    if (glyphs) chosen.push_back(glyph);
  }
  const bool recyclable = h.shape != HalftoneShape::custom && h.shape != HalftoneShape::shape_set;
  auto result = recyclable ? storage->take_records(placements.size()) : std::vector<DrawItem>{};
  result.reserve(placements.size()*largest_mark);
  std::size_t emitted{};
  const auto board = document.owning_artboard(generator.id)->id;
  const auto emit = [&](std::size_t occurrence_index, const AffineTransform& placement, const EffectorOccurrence* occurrence) {
    const auto index = indices[occurrence_index];
    const auto& chosen_mark = marks[glyphs ? chosen[occurrence_index] : 0];
    const auto delta = compose(world, compose(placement, chosen_mark.normalize));
    for (const auto& mark : chosen_mark.items) {
      if (emitted == result.size()) result.emplace_back();
      auto& item = result[emitted++];
      item = mark;
      if (item.source.text().empty()) item.source = mark.owner;
      item.owner = owner; item.artboard_owner = board;
      item.world_matrix = compose(delta, mark.world_matrix);
      item.transform = decompose(item.world_matrix).value_or(TransformIntent{});
      item.generated_instance = true; item.instance_index = index; item.instance_source_index = 0;
      item.member_index = index; item.member_count = static_cast<std::uint32_t>(count); item.paint_visible = true;
      for (auto& scope : item.composite_scopes) {
        scope.object = Uuid{scope.object.text() + "/halftone/"+generator.id.text()+"/"+std::to_string(index)};
        if (scope.clip || scope.shape_clip) scope.clip_to_world = compose(delta, scope.clip_to_world);
      }
      if (h.preserve_colors) sampled_color(item, cache.colors[index]);
      if (occurrence) apply_effector_appearance(item, *occurrence);
      item.transformed_bounds = transformed_bounds(item.local_bounds, item.world_matrix);
      item.visual_bounds = padded(item.transformed_bounds, 1.0);
      if (item.appearance_resolved) update_appearance_visual_bounds(item);
      select_generated_member(item, generator, index);
    }
  };
  if (generator.cloner_effectors.empty()) {
    for (std::size_t i = 0; i < indices.size(); ++i) emit(i, placements[i], nullptr);
  } else {
    const auto effected = evaluate_cloner_effectors(eval, document, generator, *inv, placements, indices, 1,
        {}, {}, effector_probe, time_seconds, audio);
    if (!effected.complete) return fail(effected.warning.value_or("Halftone effectors could not be evaluated"));
    if (effected.warning) warning = EvaluationWarning{generator.id, *effected.warning, false};
    for (const auto& occurrence : effected.occurrences)
      if (occurrence.occurrence_index < indices.size())
        emit(occurrence.occurrence_index, occurrence.transform, &occurrence);
  }
  result.resize(emitted);
  return result;
}
}
