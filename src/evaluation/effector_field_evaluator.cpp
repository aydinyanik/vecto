#include "effector_field_evaluator.hpp"
#include "vecto/core/compact_image_pixels.hpp"
#include "automata_field_response.hpp"
#include "clone_space_sources.hpp"
#include "growth_field_sampler.hpp"
#include "optical_flow_field_sampler.hpp"
#include "vecto/core/depth_ai_analysis.hpp"
#include "vecto/core/video_time_map.hpp"
#include "field_reference.hpp"
#include "path_field_data.hpp"
#include "path_field_spline_3d.hpp"
#include "curve_reference.hpp"
#include "seeded_random.hpp"
#include "vecto/core/noise_animation.hpp"
#include "vecto/core/time_field_dependencies.hpp"
#include "distribution_layout.hpp"
#include "field_heat_map.hpp"
#include "selection_field_sampling.hpp"
#include "sound_effector_sampling.hpp"
#include "field_echo_frame.hpp"
#include "point_field_source.hpp"

#include "scalar_noise_evaluator.hpp"
#include "physics_force_field_sampler.hpp"
#include "spatial_field_sampler.hpp"
#include "physics_spatial_sampling.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/work_pool.hpp"
#include "object_field_sampler.hpp"
#include "curvature_field_sampler.hpp"
#include "curvature_heat_map.hpp"
#include "data_source_field_sampler.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <unordered_map>
#include <utility>

namespace vecto::core {
std::shared_ptr<const EvaluatedPathFieldProgram> FieldStackSampler::ProceduralGpuSource::path_program() const {
  if (!path || !path_once || !path_result) return nullptr;
  std::call_once(*path_once, [this] { *path_result = path->gpu_program(); });
  return *path_result;
}
bool identity_field_remap(const std::vector<SplineProfilePoint>& profile) noexcept {
  // Edited handles round-trip with last-bit error (-0.33333333333333326), still the identity.
  const auto near = [](double a, double b) { return std::abs(a - b) <= 1e-9; };
  return profile.empty() || (profile.size() == 2 &&
      profile.front().position == 0.0 && profile.front().value == 0.0 &&
      near(profile.front().out_handle.x, 1.0 / 3.0) && near(profile.front().out_handle.y, 1.0 / 3.0) &&
      profile.back().position == 1.0 && profile.back().value == 1.0 &&
      near(profile.back().in_handle.x, -1.0 / 3.0) && near(profile.back().in_handle.y, -1.0 / 3.0));
}

namespace {
constexpr double kPi = 3.1415926535897932384626433832795;
using field_reference::Contour;
using field_reference::Reference;
using field_reference::build_reference;
using field_reference::sample_contour;
#include "field_reference_geometry.inc"

double clamp01(double value) noexcept { return std::max(0.0, std::min(1.0, value)); }
using seeded_random::hash32;
using seeded_random::random_unit;
double random_signed(std::int32_t seed, std::uint32_t occurrence,
                     std::uint32_t channel) noexcept {
  return random_unit(seed, occurrence, channel) * 2.0 - 1.0;
}
std::int32_t phase_seed(std::int32_t seed, int slice) noexcept {
  return static_cast<std::int32_t>(hash32(static_cast<std::uint32_t>(seed) ^
      static_cast<std::uint32_t>(slice) * 0x9e3779b1u));
}
double phased_random(std::int32_t seed, std::uint32_t occurrence, std::uint32_t channel,
                     double phase, bool loop) noexcept {
  constexpr int lattice_size = 8;
  const double unit = std::fmod(std::fmod(phase, 1.0) + 1.0, 1.0);
  const double scaled = loop ? unit * lattice_size : phase;
  const int lattice = static_cast<int>(std::floor(scaled));
  const double t = scaled - lattice;
  const auto slice = [&](int offset) {
    const int value = lattice + offset;
    return loop ? (value % lattice_size + lattice_size) % lattice_size : value;
  };
  const double previous = random_signed(phase_seed(seed, slice(-1)), occurrence, channel);
  const double start = random_signed(phase_seed(seed, slice(0)), occurrence, channel);
  const double end = random_signed(phase_seed(seed, slice(1)), occurrence, channel);
  const double next = random_signed(phase_seed(seed, slice(2)), occurrence, channel);
  const double t2 = t * t, t3 = t2 * t;
  return std::clamp(0.5 * (2.0 * start + (-previous + end) * t +
      (2.0 * previous - 5.0 * start + 4.0 * end - next) * t2 +
      (-previous + 3.0 * start - 3.0 * end + next) * t3), -1.0, 1.0);
}

#include "noise_effector_sampling.inc"

// `height` is the distance off the curve's plane: the 3D reading is a capsule around the curve,
// or for a Closed Field a pillow reading 100% only on the plane, and height zero is the 2D value.
std::optional<double> path_field_value_within(const Reference& reference, const FieldIntent& field, double radius,
                                              Point point, double height = 0.0) noexcept {
  if (reference.total_length() <= 0.0) return std::nullopt;
  // Only a Closed Field builds regions into the reference: their interior reads 100%.
  if (reference.inside(point)) return height == 0.0 ? 1.0 : clamp01(1.0 - std::abs(height) / radius);
  // Only pieces within the radius can contribute; clamp01 makes a zero radius
  // keep exact hits and a negative or NaN radius unbounded.
  const double limit = !(radius >= 0.0) || !std::isfinite(radius)
      ? std::numeric_limits<double>::infinity() : radius;
  const auto falloff = [&](const field_reference::Nearest& nearest) {
    return std::isfinite(nearest.distance_squared)
        ? clamp01(1.0 - std::sqrt(nearest.distance_squared + height * height) / radius) : 0.0;
  };
  const auto nearest = reference.nearest(point, limit);
  // A region fades out from its boundary, continuous with the interior, rather
  // than taking the along value of whichever curve point is nearest.
  const double region = !reference.has_regions() ? 0.0
      : falloff(reference.all_regions() ? nearest : reference.nearest(point, limit, true));
  // Start and End trim the curve itself, so its ends stay rounded like the path's own.
  const double total = reference.total_length();
  const double low = (field.path_start - field.path_offset) * total, high = (field.path_end - field.path_offset) * total;
  const auto trimmed = low <= 0.0 && high >= total ? nearest : reference.nearest(point, limit, false, low, high);
  const double distance_influence = falloff(trimmed);
  std::optional<double> curve;
  if (distance_influence > 0.0) {
    const double shifted = trimmed.length / total + field.path_offset;
    const double along = std::clamp((shifted - field.path_start) / (field.path_end - field.path_start), 0.0, 1.0);
    if (const auto remapped = evaluate_spline_profile(field.path_along_remap, along))
      curve = distance_influence * clamp01(*remapped);
  }
  if (region <= 0.0) return curve;
  return std::max(region, curve.value_or(0.0));
}
std::optional<double> path_field_value(const Reference& reference, const FieldIntent& field,
                                       Point point, double height = 0.0) noexcept {
  return path_field_value_within(reference, field, field.path_radius, point, height);
}

#include "image_field_sampler.inc"
struct PreparedField { const FieldIntent* intent{}; FieldAssignment assignment; AffineTransform transform; std::optional<Reference> reference{}; std::shared_ptr<const PreparedPathField> path_data{}; std::shared_ptr<const PreparedPathField> path_influence{}; PreparedImageField image{}; PreparedOpticalFlowField optical_flow{}; const Document* document{}; std::shared_ptr<const FieldIntent> snapshot{}; std::optional<AffineTransform> inverse_transform{}; AffineTransform world{}; double seconds{}, sound_value{}; FieldStackSampler parameters{}; std::optional<SpatialFieldFrame> spatial{}; std::shared_ptr<const PreparedObjectField> object{};
  std::shared_ptr<const PreparedCurvatureField> curvature{};
  std::shared_ptr<const PreparedGrowthField> growth{};
  std::shared_ptr<const PreparedDataSourceField> data_source{};  // Data Source Field: its pinned table and column
  // Data Source Field in clone space (9.2): the copy's ordinal from the walk's chain, and
  // whether it is flattened over every enclosing Cloner (Final Clone).
  std::optional<std::uint64_t> clone_ordinal{};
  bool clone_final{};
  std::shared_ptr<const InputRestriction> selection{};  // Selection Set Field rows (selection_field_sampling.hpp)
  std::shared_ptr<const PointFieldIndex> points{};
  AffineTransform point_to_artboard{};
  FieldPointSampling point_sampling{};  // the outermost layer's Points (field_read_site)
  RepeatIteration repeat{};  // the enclosing Repeat iteration when prepared (eval_context.hpp)
  std::optional<SpatialPathFrame> path_frame{};  // Path Field: the curve's own plane (spatial_path_frame)
  std::shared_ptr<const PathFieldSpline3D> path_spline{};  // Path Field over a 3D Spline off its plane: what a 3D reader searches
};
FieldStackSampler prepare_field_stack_at(const EvalContext&, const Document&, const Document&, AffineTransform,
    const std::vector<FieldAssignment>&, bool, double, std::size_t);
#include "time_field_sampling.inc"
std::optional<double> field_source_sample(const PreparedField&, Point, std::uint32_t, SelectionSample, FieldSampleIndex) noexcept;
double local_field(const FieldIntent& field, Point local, std::uint32_t index,
                   const Reference* reference = nullptr, FieldSampleIndex member = {},
                   AffineTransform world = {}) noexcept {
  const double nx = local.x / field.size.x, ny = local.y / field.size.y;
  switch (field.kind) {
    case FieldKind::linear: return clamp01(0.5 - nx);
    case FieldKind::radial: return clamp01(1.0 - std::hypot(local.x, local.y) / (std::max(field.size.x, field.size.y) / 2.0));
    case FieldKind::ellipse: return clamp01(1.0 - 2.0 * std::hypot(nx, ny));
    case FieldKind::rectangle: return clamp01(1.0 - 2.0 * std::max(std::abs(nx), std::abs(ny)));
    case FieldKind::path: {
      const auto value = reference ? path_field_value(*reference, field, local) : std::nullopt;
      return value.value_or(-1.0);
    }
    case FieldKind::noise: {
      const auto map = scalar_noise_mapping_transform(field.noise.mapping,
          {-field.size.x/2, -field.size.y/2, field.size.x, field.size.y}, world);
      const auto value = sample_scalar_noise(field.noise, {1,1}, transform_point(map,local));
      return value ? clamp01((*value + 1.0) / 2.0) : 0.0;
    }
    case FieldKind::image: case FieldKind::color_range: case FieldKind::optical_flow: case FieldKind::depth_ai: return -1.0;
    case FieldKind::object: case FieldKind::curvature: return -1.0; // Prepared referenced objects required.
    case FieldKind::growth: return -1.0; // GPU only: per-point consumers contribute nothing yet.
    case FieldKind::data_source: return -1.0; // Reads the prepared table by member (data_source_field_sampler).
    case FieldKind::selection_set: return 0.0;
    case FieldKind::time: return 0.0; // Requires the prepared clock and parameter inputs.
    case FieldKind::sound: return 0.0; // Requires the prepared absolute-time sound signal.
    case FieldKind::point: case FieldKind::particle_property: case FieldKind::automata_data: return -1.0; // Prepared population context required.
    case FieldKind::paint: return sample_paint_field(field.paint_grid, local, field.paint_blur);
    case FieldKind::random: return random_unit(field.random_seed, index, 101);
    case FieldKind::index: {
      if (field.index_modulo) {
        member.index %= field.index_modulo;
        member.count = field.index_modulo;
      }
      return member.count > 1
          ? double(std::min(member.index, member.count - 1)) / double(member.count - 1)
          : field.index_single_full ? 1.0 : 0.0;
    }
  }
  return 0.0;
}
#include "field_source_sampling.inc"
#include "field_layer_sampling.inc"
#include "prepared_field_sources.inc"


void set_field_sampling_traits(FieldStackSampler& sampler,
    const std::vector<std::vector<PreparedField>>& sources) {
  sampler.depends_on_components = false;
  sampler.constant_per_member = true;
  // Echo and nested Time Fields can use different raster sources at each frame.
  for (const auto& frame : sources) for (const auto& field : frame) {
    sampler.depends_on_components |= field_source_components(field);
    sampler.constant_per_member &= field_source_constant(field);
    if (!field.intent || !field.assignment.enabled || !field.intent->enabled) continue;
    Point density{};
    if (field.image.pixels && !field.image.bounds.empty())
      density = {field.image.pixels->width / field.image.bounds.width,
                 field.image.pixels->height / field.image.bounds.height};
    else if (field.image.paint) density = {field.image.paint->density, field.image.paint->density};
    const auto& matrix = field.image.owner_to_image;
    sampler.raster_density.x = std::max({sampler.raster_density.x, field.parameters.raster_density.x,
        field.optical_flow.raster_density.x, std::abs(matrix.a) * density.x + std::abs(matrix.b) * density.y});
    sampler.raster_density.y = std::max({sampler.raster_density.y, field.parameters.raster_density.y,
        field.optical_flow.raster_density.y, std::abs(matrix.c) * density.x + std::abs(matrix.d) * density.y});
  }
  if (sources.size() != 1) return;
  sampler.object_fields.clear();
  for (const auto& field : sources.front()) sampler.object_fields.push_back(field.object);
  sampler.growths.clear();
  for (const auto& field : sources.front())
    sampler.growths.push_back(field.intent && field.intent->enabled && field.growth &&
        (field.point_sampling == FieldPointSampling::automatic || field.point_sampling == FieldPointSampling::per_point) &&
        identity_field_remap(field.intent->remap)
        ? std::make_shared<const FieldStackSampler::GrowthGpuSource>(FieldStackSampler::GrowthGpuSource{field.growth, field.intent->invert})
        : nullptr);
  sampler.curvatures.clear();
  for (const auto& field : sources.front())
    sampler.curvatures.push_back(field.intent && field.intent->enabled && field.curvature &&
        (field.point_sampling == FieldPointSampling::automatic || field.point_sampling == FieldPointSampling::per_point) &&
        identity_field_remap(field.intent->remap)
        ? std::make_shared<const FieldStackSampler::CurvatureGpuSource>(FieldStackSampler::CurvatureGpuSource{field.curvature, field.intent->invert})
        : nullptr);
  sampler.procedurals.clear();
  for (const auto& field : sources.front()) {
    std::shared_ptr<FieldStackSampler::ProceduralGpuSource> source;
    const auto to_field = field.inverse_transform ? field.inverse_transform : inverse(field.transform);
    const auto kind = field.intent ? field.intent->kind : FieldKind::noise;
    if (field.intent && field.intent->enabled && field_procedural_gpu_kind(kind) && to_field &&
        (field.point_sampling == FieldPointSampling::automatic || field.point_sampling == FieldPointSampling::per_point)) {
      const auto& intent = *field.intent;  // Noise: its local_field mapping, composed once rather than per sample
      const auto map = kind == FieldKind::noise ? scalar_noise_mapping_transform(intent.noise.mapping,
          {-intent.size.x / 2, -intent.size.y / 2, intent.size.x, intent.size.y}, field.world) : AffineTransform{};
      source = std::make_shared<FieldStackSampler::ProceduralGpuSource>(FieldStackSampler::ProceduralGpuSource{kind,
          intent.size, intent.noise, compose(map, *to_field), identity_field_remap(intent.remap) ? std::vector<SplineProfilePoint>{} : intent.remap,
          intent.invert});
    }
    const auto& curve = field.path_data ? field.path_data : field.path_influence;
    if (curve && field.intent->enabled &&
        (field.point_sampling == FieldPointSampling::automatic || field.point_sampling == FieldPointSampling::per_point)) {
      const auto& intent = *field.intent;
      source = std::make_shared<FieldStackSampler::ProceduralGpuSource>(FieldStackSampler::ProceduralGpuSource{FieldKind::path,
          intent.size, {}, {}, identity_field_remap(intent.remap) ? std::vector<SplineProfilePoint>{} : intent.remap,
          intent.invert, curve, std::make_shared<std::once_flag>(),
          std::make_shared<std::shared_ptr<const EvaluatedPathFieldProgram>>()});
    }
    if (source && field.parameters && field_accepts_parameter_inputs(kind)) {
      for (const auto& spec : field_parameter_inputs(*field.intent))
        if (field_drives_parameter(*field.intent, spec.property))
          source->inputs.push_back({spec, field_parameter_base(*field.intent, spec.slot)});
      if (!source->inputs.empty()) source->parameters = std::make_shared<const FieldStackSampler>(field.parameters);
    }
    sampler.procedurals.push_back(std::move(source));
  }
  sampler.optical_flows.clear();
  for (const auto& field : sources.front())
    sampler.optical_flows.push_back(field.intent && field.intent->enabled && field.intent->kind == FieldKind::optical_flow && field.optical_flow.valid &&
        identity_field_remap(field.intent->remap)
        ? std::make_shared<const FieldStackSampler::OpticalFlowGpuSource>(FieldStackSampler::OpticalFlowGpuSource{field.optical_flow, field.intent->invert})
        : nullptr);
  auto layers = std::make_shared<std::vector<EvaluatedColorRangeLayer>>();
  for (std::size_t i = 0; i < sources.front().size(); ++i) {
    const auto& field = sources.front()[i];
    const auto& assignment = field.assignment;
    if (assignment.kind != FieldLayerKind::source || assignment.parent_id ||
        assignment.mode != FieldLayerMode::mask) return;
    if (!assignment.enabled || !field.intent || !field.intent->enabled) continue;
    const auto& image = field.image;
    if (field.intent->kind != FieldKind::color_range || !identity_field_remap(field.intent->remap) ||
        assignment.blend_mode == FieldBlendMode::power || !image.pixels || image.paint ||
        image.bounds.empty() || !has_cpu_pixels(*image.pixels) || layers->size() == kColorRangeGpuLayers) return;
    layers->push_back({image.pixels, image.owner_to_image, image.bounds, field.intent->color_range,
        assignment.blend_mode, assignment.strength, field.intent->invert, i});
  }
  if (!layers->empty()) sampler.color_range = std::move(layers);
}

double shortest_delta(double target, double current) noexcept {
  return std::fmod(std::fmod(target - current + 180.0, 360.0) + 360.0, 360.0) - 180.0;
}
double component_mask(std::span<const ComponentResourceIntent> components,
                      const EffectorAssignment& assignment,
                      std::uint32_t occurrence) noexcept {
  if (!assignment.selection_id && !assignment.weight_map_id) return 1.0;
  const std::string component = "occurrence:" + std::to_string(occurrence);
  const auto value = [&](const std::optional<Uuid>& id, ComponentResourceKind kind) {
    if (!id) return 1.0;
    const auto found = std::ranges::find(components, *id, &ComponentResourceIntent::id);
    if (found == components.end() || found->kind != kind) return 0.0;
    if (kind == ComponentResourceKind::selection_set)
      return std::ranges::find(found->member_ids, component) != found->member_ids.end() ? 1.0 : 0.0;
    const auto weight = std::ranges::find(found->weights, component, &ComponentWeight::component_id);
    return weight == found->weights.end() ? 0.0 : weight->value;
  };
  return value(assignment.selection_id, ComponentResourceKind::selection_set) *
      value(assignment.weight_map_id, ComponentResourceKind::weight_map);
}
struct State {
  AffineTransform matrix;
  double density{1.0};
  double source_offset{};
  double time_offset{};
  double draw_order{};
  double opacity{1.0};
  double hue{};
  double saturation{};
  double lightness{};
  double value{1.0};
  Color color{255,255,255,255};
  SpatialTransformIntent depth{};
};
void transform_about(State& state, Point anchor, double rotation,
                     Point scale) noexcept {
  if (rotation == 0.0 && scale == Point{1.0, 1.0}) return;
  TransformIntent delta;
  delta.rotation = rotation;
  delta.scale = scale;
  AffineTransform to_anchor;
  to_anchor.tx = anchor.x;
  to_anchor.ty = anchor.y;
  AffineTransform from_anchor;
  from_anchor.tx = -anchor.x;
  from_anchor.ty = -anchor.y;
  state.matrix = compose(state.matrix, compose(to_anchor,
      compose(affine_from(delta), from_anchor)));
}
#include "effector_transform_channels.inc"

Color varied_color(Color color, double hue_delta, double saturation_delta,
                   double lightness_delta, double opacity = 1.0) {
  if (hue_delta == 0 && saturation_delta == 0 && lightness_delta == 0) {
    color.alpha *= std::clamp(opacity, 0.0, 1.0); return color;
  }
  color = color_in_space(color, ColorSpace::srgb);
  const double red = color.red, green = color.green, blue = color.blue;
  const double maximum = std::max({red, green, blue});
  const double minimum = std::min({red, green, blue});
  const double delta = maximum - minimum;
  double hue = 0.0;
  if (delta > 0.0) {
    if (maximum == red) hue = std::fmod((green - blue) / delta, 6.0);
    else if (maximum == green) hue = (blue - red) / delta + 2.0;
    else hue = (red - green) / delta + 4.0;
    hue *= 60.0;
  }
  const double lightness = (maximum + minimum) / 2.0;
  const double saturation = delta == 0.0 ? 0.0
      : delta / (1.0 - std::abs(2.0 * lightness - 1.0));
  hue = std::fmod(std::fmod(hue + hue_delta, 360.0) + 360.0, 360.0);
  const double next_saturation = std::clamp(
      saturation + saturation_delta, 0.0, 1.0);
  const double next_lightness = std::clamp(
      lightness + lightness_delta, 0.0, 1.0);
  const double chroma = (1.0 - std::abs(2.0 * next_lightness - 1.0)) *
      next_saturation;
  const double section = hue / 60.0;
  const double secondary = chroma *
      (1.0 - std::abs(std::fmod(section, 2.0) - 1.0));
  Point first{};
  double third{};
  if (section < 1.0) first = {chroma, secondary};
  else if (section < 2.0) first = {secondary, chroma};
  else if (section < 3.0) { first = {0.0, chroma}; third = secondary; }
  else if (section < 4.0) { first = {0.0, secondary}; third = chroma; }
  else if (section < 5.0) { first = {secondary, 0.0}; third = chroma; }
  else { first = {chroma, 0.0}; third = secondary; }
  const double match = next_lightness - chroma / 2.0;
  const auto channel = [&](double value) {
    return std::clamp(value + match, 0.0, 1.0);
  };
  return {channel(first.x), channel(first.y), channel(third),
          color.alpha * std::clamp(opacity, 0.0, 1.0)};
}

void vary_material(FillMaterialIntent& material,
                   const EffectorOccurrence& occurrence) {
  for (auto& stop : material.stops)
    stop.color = varied_color(modulate_color(stop.color,occurrence.color), occurrence.hue,
                              occurrence.saturation, occurrence.lightness);
  if (material.sampling)
    for (auto& stop : material.sampling->raw_stops)
      stop.color = varied_color(modulate_color(stop.color,occurrence.color), occurrence.hue,
                                occurrence.saturation, occurrence.lightness);
}
}

std::optional<AffineTransform> instance_field_placement(const Document& document,
    const InstancePlacements* placements, const Uuid& field) {
  if (!placements) return std::nullopt;
  for (const auto& placement : *placements)
    for (std::optional<Uuid> node = field; node; node = document.parent_of(*node))
      if (*node == placement.source) return placement.source_to_instance;
  return std::nullopt;
}

Point resolve_generated_member_anchor(Rect bounds,
                                      std::optional<double> baseline,
                                      GeneratedMemberAnchor anchor) noexcept {
  const double left = bounds.x, center_x = bounds.x + bounds.width * 0.5;
  const double right = bounds.x + bounds.width;
  const double top = bounds.y, center_y = bounds.y + bounds.height * 0.5;
  const double bottom = bounds.y + bounds.height;
  switch (anchor) {
    case GeneratedMemberAnchor::pivot: return {};
    case GeneratedMemberAnchor::top_left: return {left, top};
    case GeneratedMemberAnchor::top_center: return {center_x, top};
    case GeneratedMemberAnchor::top_right: return {right, top};
    case GeneratedMemberAnchor::left: return {left, center_y};
    case GeneratedMemberAnchor::center: return {center_x, center_y};
    case GeneratedMemberAnchor::right: return {right, center_y};
    case GeneratedMemberAnchor::bottom_left: return {left, bottom};
    case GeneratedMemberAnchor::bottom_center: return {center_x, bottom};
    case GeneratedMemberAnchor::bottom_right: return {right, bottom};
    case GeneratedMemberAnchor::baseline:
      return baseline ? Point{center_x, *baseline} : Point{};
  }
  return {};
}

Color point_display_color(Color base,const PointCloudPoint& p) {
  base=modulate_color(base,p.color);
  return varied_color(base,p.hue,p.saturation,p.lightness,p.opacity);
}

bool composites_effector_opacity(const DrawItem& item) noexcept {
  return !item.image_key.empty() || item.paint_raster;
}

// Pixels have no paint entry to fade. They fade as a whole through the object's own opacity scope,
// added when its authored opacity needed none; nested generators multiply into the same scope.
static void fade_object_scope(DrawItem& item, double opacity) {
  opacity = std::clamp(opacity, 0.0, 1.0);
  if (opacity == 1.0) return;
  const auto object = item.source.empty() ? item.owner : item.source;
  const auto own = std::ranges::find_if(item.composite_scopes, [&](const ObjectCompositeScope& scope) {
    return scope.object == object && !scope.clip && !scope.shape_clip;
  });
  if (own != item.composite_scopes.end()) {
    own->opacity *= opacity;
    return;
  }
  ObjectCompositeScope scope{object, opacity, BlendMode::normal};
  if (!item.expansion_path.empty()) {
    scope.occurrence.owner = object;
    scope.occurrence.expansion_path = item.expansion_path;
  }
  item.composite_scopes.push_back(std::move(scope));  // Outermost first.
}

void apply_effector_appearance(DrawItem& item,
                               const EffectorOccurrence& occurrence) {
  item.member_draw_order = occurrence.draw_order;
  const bool composited = composites_effector_opacity(item);
  if (composited) fade_object_scope(item, occurrence.opacity);
  // The scope already fades any fill, stroke or Style drawn with the pixels.
  const double paint_opacity = composited ? 1.0 : occurrence.opacity;
  const auto tint=[&](Color color) {
    return modulate_color(color,occurrence.color);
  };
  item.color = varied_color(tint(item.color), occurrence.hue,
                            occurrence.saturation, occurrence.lightness,
                            paint_opacity);
  for (auto& layer : item.appearance_layers) {
    layer.opacity *= paint_opacity;
    layer.color = varied_color(tint(layer.color), occurrence.hue,
                               occurrence.saturation, occurrence.lightness);
    vary_material(layer.material, occurrence);
  }
  const auto apply_entry = [&](EvaluatedAppearanceEntry& entry) {
    entry.opacity *= paint_opacity;
    entry.color = varied_color(tint(entry.color), occurrence.hue,
                               occurrence.saturation, occurrence.lightness);
    vary_material(entry.material, occurrence);
    if (entry.path_length_material)
      for (auto& stop : entry.path_length_material->stops)
        stop.color = varied_color(tint(stop.color), occurrence.hue,
                                  occurrence.saturation,
                                  occurrence.lightness);
  };
  for (auto& entry : item.appearance_program) apply_entry(entry);
  for (auto& style : item.style_program)
    for (auto& entry : style.entries) apply_entry(entry);
}

CloneShading clone_shading(const EffectorOccurrence& occurrence, std::uint32_t member,
                           std::uint32_t count, const CloneShading* inner) {
  CloneShading shading;
  // The color the clone's paint is varied by, as it varies a white fill; an inner Cloner's
  // color is varied again, like its paint.
  const Color base = inner ? inner->color : Color{1.0, 1.0, 1.0, 1.0};
  shading.color = varied_color(modulate_color(base, occurrence.color), occurrence.hue,
                               occurrence.saturation, occurrence.lightness, occurrence.opacity);
  shading.hue = occurrence.hue + (inner ? inner->hue : 0.0);
  shading.saturation = occurrence.saturation + (inner ? inner->saturation : 0.0);
  shading.lightness = occurrence.lightness + (inner ? inner->lightness : 0.0);
  shading.opacity = std::clamp(occurrence.opacity, 0.0, 1.0) * (inner ? inner->opacity : 1.0);
  shading.value = occurrence.value;
  shading.index = occurrence.occurrence_index;
  shading.member = member;
  shading.count = std::max<std::uint32_t>(count, 1);
  // Its own channel of the Effectors' identity hash: a stable value no Effector reads.
  constexpr std::int32_t kCloneInfoSeed = 0x434c4f4e;
  shading.random = seeded_random::random_unit(kCloneInfoSeed, occurrence.random_index);
  const auto planar = decompose(occurrence.transform).value_or(TransformIntent{});
  const auto& depth = occurrence.depth;
  shading.position = {planar.position.x, planar.position.y, depth.position_z};
  shading.rotation = {depth.rotation_x, depth.rotation_y, planar.rotation};
  shading.scale = {planar.scale.x, planar.scale.y, depth.scale_z};
  return shading;
}

#include "physics_force_field_sampler.inc"

FieldSampleIndex field_sample_index(const DrawItem& item, std::size_t ordinal,
                                   std::size_t count) noexcept {
  return item.member_count > 1 ? FieldSampleIndex{item.member_index, item.member_count}
      : FieldSampleIndex{static_cast<std::uint32_t>(ordinal), static_cast<std::uint32_t>(count)};
}

#include "field_stack_sampler.inc"

std::pair<std::uint32_t, std::uint32_t> field_raster_size(
    const FieldStackSampler& sampler, Rect bounds, EvaluationQuality quality) {
  if (bounds.empty()) return {};
  const double edge = quality == EvaluationQuality::interactive ? 128 :
      quality == EvaluationQuality::preview ? 256 : 512;
  const double extent = std::max(bounds.width, bounds.height);
  // Keep inexpensive procedural grids, but retain native raster detail up to
  // 1/4/16 megapixels across interactive/preview/final quality, and 8192 per axis.
  const double budget = (quality == EvaluationQuality::interactive ? 1. :
      quality == EvaluationQuality::preview ? 4. : 16.) * 1024. * 1024.;
  const double width = std::clamp(std::ceil(std::max(bounds.width / extent * edge,
      bounds.width * sampler.raster_density.x)), 2., 8192.);
  const double height = std::clamp(std::ceil(std::max(bounds.height / extent * edge,
      bounds.height * sampler.raster_density.y)), 2., 8192.);
  const double scale = std::min(1., std::sqrt(budget / (width * height)));
  return {static_cast<std::uint32_t>(std::max(2., std::floor(width * scale))),
          static_cast<std::uint32_t>(std::max(2., std::floor(height * scale)))};
}

#include "field_heat_map.inc"
#include "sampler_effector_sampling.inc"

EffectorEvaluationResult evaluate_generator_effectors(const EvalContext& eval,
    const Document& document, const GeneratorEffectorContext& context,
    AffineTransform owner_inverse, std::span<const AffineTransform> placements,
    std::span<const std::uint32_t> random_indices, std::uint32_t source_count, const AppearanceProbeResolver& probe, double time_seconds, const SoundAudioResolver& audio) {
  EffectorEvaluationResult result;
  const bool spatial = !context.spatial_positions.empty();
  if (spatial && context.spatial_positions.size() != placements.size()) {
    result.warning = "Spatial Field queries require one XYZ site per member."; return result;
  }
  struct PreparedEffector {
    const EffectorIntent* intent{};
    EffectorAssignment assignment;
    std::vector<PreparedField> fields{};
    FieldLayerProgram field_program{};
    FieldStackSampler echo_fields{};
    bool shared_echo_mask{};
    std::optional<Reference> spline{};
    std::optional<Point> target{};
    std::optional<AffineTransform> output_frame{};
    std::optional<AffineTransform> output_frame_inverse{};
    std::optional<NoiseEffectorSampling> noise{};
    AppearanceProbeResult sampled{};
    PreparedSoundBands audio_influence{};
    double random_phase{};
  };
  std::vector<PreparedEffector> effectors;
  std::size_t work_per_occurrence{};
  constexpr std::size_t maximum_sample_work = 4'000'000'000ULL;
  for (const auto& assignment : context.assignments) {
    const auto* effector = document.find_effector(assignment.effector_id);
    if (!effector) { result.warning = "An assigned Effector is unavailable."; return result; }
    if (!effector->enabled || assignment.strength == 0.0) continue;
    PreparedEffector prepared{effector, assignment};
    prepared.random_phase = std::clamp(effector->random_phase + effector->random_speed * time_seconds,
                                      -1'000'000.0, 1'000'000.0);
    prepared.field_program = FieldLayerProgram{effector->fields};
    if (std::ranges::any_of(effector->fields, [](const auto& layer) { return layer.kind == FieldLayerKind::echo; })) {
      prepared.echo_fields = prepare_field_stack_sampler(eval, document, owner_inverse, effector->fields);
      if (!prepared.echo_fields) {
        result.warning = "Echo Field history could not be prepared.";
        if (context.disable_invalid_assignments) continue;
        return result;
      }
      if (spatial && !prepared.echo_fields.spatial_warning.empty()) {
        result.warning = prepared.echo_fields.spatial_warning; continue;
      }
      prepared.shared_echo_mask = !prepared.echo_fields.has_values && std::ranges::all_of(effector->fields,
          [](const auto& layer) { return std::ranges::find(layer.target_properties, "*") != layer.target_properties.end(); });
      work_per_occurrence += prepared.echo_fields.history_sample_work * (prepared.shared_echo_mask ? 1 : 22) * (spatial ? 3 : 1);
    }
    if (effector->kind == EffectorKind::sound && assignment.strength != 0)
      prepared.audio_influence = prepare_sound_audio_influence(*effector, audio, time_seconds, placements.size(), result.warning);
    if (effector->kind == EffectorKind::sampler && effector->enabled && assignment.strength != 0) {
      prepared.sampled = prepare_sampler(document, *effector, placements.size(), probe);
      if (prepared.sampled.warning) result.warning = prepared.sampled.warning;
    }
    if (effector->transform_space == GeneratedMemberTransformSpace::distribution && effector->enabled && assignment.strength != 0) {
      if (!context.layout) { result.warning = "Distribution-space Effector skipped: choose a Grid, Rings or Path layout."; continue; }
      work_per_occurrence += context.layout->sample_work;
    }
    if (effector->transform_space == GeneratedMemberTransformSpace::effector || effector->transform_space == GeneratedMemberTransformSpace::document) {
      const auto world = document.world_matrix(effector->id);
      if (!world) {
        result.warning = "The Effector coordinate system is unavailable.";
        return result;
      }
      if (effector->transform_space == GeneratedMemberTransformSpace::effector) {
        prepared.output_frame = compose(owner_inverse, *world);
      } else {
        AffineTransform document_frame;
        const auto origin = transform_point(*world, {});
        document_frame.tx = origin.x;
        document_frame.ty = origin.y;
        prepared.output_frame = compose(owner_inverse, document_frame);
      }
      prepared.output_frame_inverse = inverse(*prepared.output_frame);
      if (!prepared.output_frame_inverse) {
        result.warning = "The selected output coordinate system is invalid.";
        return result;
      }
    }
    bool invalid_spatial_assignment{};
    for (const auto& field_assignment : effector->fields) {
      if (field_assignment.kind != FieldLayerKind::source) {
        prepared.fields.push_back({nullptr, field_assignment, {}}); ++work_per_occurrence; continue;
      }
      PreparedField prepared_field;
      if (!prepare_field_source(eval, document, document, owner_inverse, field_assignment,
          prepared_field, false, eval.frame_of(document))) {
        result.warning = "An assigned Field or one of its inputs is unavailable or cyclic.";
        if (spatial || context.disable_invalid_assignments) { invalid_spatial_assignment = true; break; }
        return result;
      }
      if (spatial) if (const auto issue = spatial_field_source_warning(prepared_field); !issue.empty()) {
        result.warning = std::string(issue); invalid_spatial_assignment = true; break;
      }
      if (effector->enabled && assignment.strength != 0.0 && prepared_field.intent->enabled)
        work_per_occurrence += field_source_work(prepared_field) *
            (field_assignment.mode == FieldLayerMode::value && field_assignment.value_type == FieldValueType::vector2 &&
              prepared_field.intent->kind == FieldKind::noise ? 2U : 1U) * (spatial ? 3U : 1U);
      prepared.fields.push_back(std::move(prepared_field));
    }
    if (invalid_spatial_assignment) continue;
    if (effector->kind == EffectorKind::spline && effector->spline_path_id) {
      const auto path = evaluated_curve_reference(eval, document, *effector->spline_path_id, owner_inverse);
      if (!path) { result.warning = "A Spline Effector reference is unavailable."; return result; }
      prepared.spline = build_reference(*path, {});
      if (effector->spline_contour >= prepared.spline->contours().size() ||
          prepared.spline->contours()[effector->spline_contour].length <= 0.0) {
        result.warning = "The selected Spline Effector contour has no usable length."; return result;
      }
    }
    if (effector->kind == EffectorKind::target) {
      if (effector->target_node_id) {
        const auto world = document.world_matrix(*effector->target_node_id);
        if (!world) { result.warning = "A Target Effector reference is unavailable."; return result; }
        prepared.target = transform_point(compose(owner_inverse, *world), {});
      } else prepared.target = effector->target_point;
    }
    if (effector->enabled && assignment.strength != 0.0) {
      if (effector->kind == EffectorKind::random) work_per_occurrence += 22;
      if (effector->kind == EffectorKind::shader) {
        prepared.noise.emplace(*effector, owner_inverse,
            document.world_matrix(effector->id).value_or(AffineTransform{}));
        work_per_occurrence += prepared.noise->work;
      }
      if (effector->kind == EffectorKind::spline && prepared.spline)
        work_per_occurrence += std::max<std::size_t>(1,
            prepared.spline->contours()[effector->spline_contour].pieces.size());
    }
    if (placements.size() > 0 && work_per_occurrence > maximum_sample_work / placements.size()) {
      result.warning = "The complete Effector and Field sample work exceeds the bounded evaluation limit.";
      return result;
    }
    effectors.push_back(std::move(prepared));
  }
  if (random_indices.size() != placements.size()) {
    result.warning = "Cloner placement random identities are incomplete."; return result;
  }
  // Occurrences are independent: each one runs its own pass through the ordered effector stack,
  // reading only prepared, immutable state (Field sources are parallel-safe, see `parallel_samples`).
  enum class Outcome : unsigned char { dropped, kept, out_of_bounds };
  std::vector<Outcome> outcomes(placements.size());
  std::vector<EffectorOccurrence> evaluated(placements.size());
  const auto evaluate_occurrence = [&](std::uint32_t occurrence) {
    const std::uint32_t random_index = random_indices[occurrence];
    const auto member = occurrence < context.stable_members.size() ? context.stable_members[occurrence] : occurrence;
    const auto members = context.stable_member_count ? context.stable_member_count : static_cast<std::uint32_t>(placements.size());
    State state{placements[occurrence]}; bool degenerate = false;
    if (occurrence < context.depths.size()) state.depth = context.depths[occurrence];
    bool deleted = false;
    if(occurrence<context.attributes.size()) {
      const auto& a=context.attributes[occurrence];state.opacity=a.opacity;state.value=a.value;
      state.color=a.color;state.hue=a.hue;state.saturation=a.saturation;state.lightness=a.lightness;
    }
    for (const auto& prepared : effectors) {
      const auto& effector = *prepared.intent;
      if (!effector.enabled || prepared.assignment.strength == 0.0) continue;
      const auto base_source = context.source_selector
          ? context.source_selector(random_index, source_count)
          : source_count == 0 ? 0U : random_index % source_count;
      const auto shifted_source = static_cast<std::int64_t>(base_source) +
          static_cast<std::int64_t>(std::llround(state.source_offset));
      const auto current_source = source_count == 0 ? 0U :
          static_cast<std::uint32_t>((shifted_source % source_count + source_count) % source_count);
      const Point anchor = context.member_anchor
          ? context.member_anchor(occurrence, current_source,
                                  prepared.assignment.member_anchor)
          : Point{};
      const Point point = transform_point(state.matrix, anchor);
      const SelectionSample selection{nullptr, 0, &context.owner, context.components, member, {},
          occurrence < context.text_ranges.size() ? std::optional{context.text_ranges[occurrence]} : std::nullopt,
          spatial ? std::optional{context.spatial_positions[occurrence]} : std::nullopt, nullptr, {}, {}, context.automata.get()};
      std::array<std::optional<FieldSourceSample>, 256> source_values;
      std::array<bool, 256> source_sampled{};
#include "field_layer_typed_sampling.inc"
      std::optional<double> echo_mask;
      const auto field_value = [&](std::string_view target, double base) {
        if (prepared.echo_fields) {
          if (prepared.shared_echo_mask && echo_mask) return base * *echo_mask;
          const auto value = prepared.echo_fields.evaluate(base, point, random_index,
              selection, {member, members}, target);
          if (prepared.shared_echo_mask) echo_mask = value.mask_weight();
          return value.weighted();
        }
        return prepared.field_program.evaluate(base, [&](std::size_t i) {
          if (!source_sampled[i]) {
            source_sampled[i] = true;
            source_values[i] = field_weighted_source_sample(prepared.fields[i], point, random_index,
                selection, {member, members});
          }
          return source_values[i];
        }, target).weighted();
      };
      double amount = prepared.assignment.strength * component_mask(context.components, prepared.assignment, member);
      if(effector.use_value)amount*=state.value;
      const auto sound = effector.kind == EffectorKind::sound ? std::optional{sound_channel_influences(
          effector, prepared.audio_influence, time_seconds, occurrence, placements.size())} : std::nullopt;
      if (effector.kind == EffectorKind::sampler) {
        if (prepared.sampled.warning || occurrence >= prepared.sampled.colors.size()) continue;
        const auto color = prepared.sampled.colors[occurrence];
        if (effector.sampler_output == SamplerOutput::color) {
          const auto typed = typed_field_value("effector.color", color);
          state.color = typed.has_value
              ? BlendColorInterpolator(state.color, typed.value, BlendColorSpace::oklch).sample(amount * typed.mask_weight())
              : sampler_mix(state.color, color, amount * field_value("effector.color", 1.0));
          continue;
        }
        amount *= clamp01(evaluate_spline_profile(effector.sampler_remap,
            sampler_scalar(color, effector.sampler_channel)).value_or(0.0));
      }
      if (effector.kind == EffectorKind::step) {
        const double progress = members <= 1 ? 0.0 : std::min(1.0, static_cast<double>(member) / (members - 1));
        amount *= effector.step_start + (effector.step_end - effector.step_start) *
            clamp01(evaluate_spline_profile(effector.step_progress_remap, progress).value_or(0.0));
      } else if (effector.kind == EffectorKind::delete_members) {
        if (context.appearance_only) continue;
        // Delete is a hard influence cutoff, not a seeded density lottery.
        // Once removed, later effectors cannot restore this member.
        if (amount * field_value("effector.influence", 1.0) >= 0.5) {
          deleted = true;
          break;
        }
      } else if (effector.kind == EffectorKind::target) {
        if (prepared.target && std::hypot(prepared.target->x - point.x, prepared.target->y - point.y) > 1e-12) {
          const double target = std::atan2(prepared.target->y - point.y, prepared.target->x - point.x) * 180.0 / kPi;
          const bool x_axis = effector.target_axis == EffectorAimAxis::positive_x || effector.target_axis == EffectorAimAxis::negative_x;
          double current = x_axis ? std::atan2(state.matrix.b, state.matrix.a) * 180.0 / kPi :
                                  std::atan2(state.matrix.d, state.matrix.c) * 180.0 / kPi;
          if (effector.target_axis == EffectorAimAxis::negative_x || effector.target_axis == EffectorAimAxis::negative_y) current += 180.0;
          transform_about(state, anchor,
                          field_value("effector.rotation", shortest_delta(target, current)) * amount,
                          {1.0, 1.0});
        }
        state.opacity = clamp01(state.opacity + field_value("effector.opacity", effector.channels.opacity) * amount);
        state.value=clamp01(state.value+field_value("effector.value", effector.channels.value)*amount);
      } else if (effector.kind == EffectorKind::spline && prepared.spline &&
                 effector.spline_contour < prepared.spline->contours().size()) {
        const auto& contour = prepared.spline->contours()[effector.spline_contour];
        double progress = placements.size() <= 1 ?
            (effector.spline_single_copy_position == SplineSingleCopyPosition::start ? 0.0 :
             effector.spline_single_copy_position == SplineSingleCopyPosition::middle ? 0.5 : 1.0) :
            static_cast<double>(occurrence) / (placements.size() - 1);
        if (effector.spline_reverse) progress = 1.0 - progress;
        double parameter = effector.spline_start + (effector.spline_end - effector.spline_start) * progress;
        if (contour.length > 0.0) {
          parameter += (effector.spline_along_offset + random_signed(effector.spline_seed, random_index, 7) *
              effector.spline_offset_variation) / contour.length;
          parameter = effector.spline_loop ? std::fmod(std::fmod(parameter, 1.0) + 1.0, 1.0) : clamp01(parameter);
          const auto sample = sample_contour(contour, parameter * contour.length, effector.spline_reverse ? -1 : 1);
          if (sample) {
            if (effector.position_enabled) {
              const double normal = effector.spline_normal_offset + random_signed(effector.spline_seed, random_index, 8) * effector.spline_normal_offset_variation;
              const Point sampled{sample->point.x - sample->tangent.y * normal, sample->point.y + sample->tangent.x * normal};
              if (prepared.field_program.has_type(FieldValueType::vector2) || prepared.echo_fields.has_vector_values) {
                const auto offset = typed_field_value("effector.position", Point{sampled.x - point.x, sampled.y - point.y}).weighted();
                state.matrix.tx += offset.x * amount; state.matrix.ty += offset.y * amount;
              } else {
                state.matrix.tx += field_value("effector.position.x", sampled.x - point.x) * amount;
                state.matrix.ty += field_value("effector.position.y", sampled.y - point.y) * amount;
              }
            }
            if (effector.rotation_enabled && effector.spline_orientation == SplineEffectorOrientation::tangent) {
              const double target = std::atan2(sample->tangent.y, sample->tangent.x) * 180.0 / kPi;
              const double current = std::atan2(state.matrix.b, state.matrix.a) * 180.0 / kPi;
              transform_about(state, anchor,
                              field_value("effector.rotation", shortest_delta(target, current)) * amount,
                              {1.0, 1.0});
            }
          }
        }
      }
      if (effector.kind != EffectorKind::target && effector.kind != EffectorKind::delete_members) {
        auto channels = effector.channels;
#include "field_layer_effector_channels.inc"
        const auto color = typed_field_value("effector.color", state.color);
        if (color.has_value) state.color = BlendColorInterpolator(state.color, color.value,
            BlendColorSpace::oklch).sample(amount * color.mask_weight());
        apply_channels(state, effector, channels, anchor, random_index, amount, prepared.random_phase,
                       prepared.noise ? &*prepared.noise : nullptr, point,
                       prepared.output_frame ? &*prepared.output_frame : nullptr,
                       prepared.output_frame_inverse
                             ? &*prepared.output_frame_inverse : nullptr, sound ? &*sound : nullptr, context.layout.get());
      }
      if (context.appearance_only) {
        state.matrix = placements[occurrence]; state.density = 1; state.source_offset = 0; state.time_offset = 0;
      }
      const std::array components{state.matrix.a, state.matrix.b, state.matrix.c, state.matrix.d, state.matrix.tx, state.matrix.ty};
      if (!std::ranges::all_of(components, [](double value) { return std::isfinite(value) && std::abs(value) <= 1e9; }))
        return Outcome::out_of_bounds;
      if (!inverse(state.matrix)) { degenerate = true; break; }
    }
    if (deleted || degenerate || random_unit(context.population_seed, random_index, 200) >= state.density || source_count == 0)
      return Outcome::dropped;
    const auto base = context.source_selector
        ? context.source_selector(random_index, source_count)
        : random_index % source_count;
    const auto shifted = static_cast<std::int64_t>(base) + static_cast<std::int64_t>(std::llround(state.source_offset));
    const auto source = static_cast<std::uint32_t>((shifted % source_count + source_count) % source_count);
    evaluated[occurrence] = {occurrence, source, state.matrix, state.opacity,
                             state.hue, state.saturation, state.lightness, state.value, state.color, state.time_offset,
                             state.draw_order, state.depth, random_index};
    return Outcome::kept;
  };
  constexpr std::size_t occurrences_per_task = 64;
  parallel_work((placements.size() + occurrences_per_task - 1) / occurrences_per_task,
      placements.size() * (work_per_occurrence + 16 * effectors.size()), [&](std::size_t task) {
    const auto end = std::min(placements.size(), (task + 1) * occurrences_per_task);
    for (auto occurrence = task * occurrences_per_task; occurrence < end; ++occurrence)
      outcomes[occurrence] = evaluate_occurrence(static_cast<std::uint32_t>(occurrence));
  });
  // Assemble in occurrence order; the first out-of-bounds occurrence fails the stack as the serial walk did.
  result.occurrences.reserve(placements.size());
  for (std::size_t occurrence = 0; occurrence < placements.size(); ++occurrence) {
    if (outcomes[occurrence] == Outcome::out_of_bounds) {
      result.warning = "The complete Effector stack produces an out-of-bounds occurrence transform."; return result;
    }
    if (outcomes[occurrence] == Outcome::kept) result.occurrences.push_back(evaluated[occurrence]);
  }
  result.complete = true;
  return result;
}

EffectorEvaluationResult evaluate_cloner_effectors(const EvalContext& eval,
    const Document& document, const GenerateModifierIntent& cloner,
    AffineTransform cloner_inverse, std::span<const AffineTransform> placements,
    std::span<const std::uint32_t> random_indices,
    std::uint32_t source_count, GeneratorMemberAnchorResolver member_anchor, std::span<const PointCloudPoint> attributes, const AppearanceProbeResolver& probe, double time_seconds, const SoundAudioResolver& audio, std::shared_ptr<const DistributionLayout> layout, std::shared_ptr<const AutomataSnapshot> automata,
    std::span<const SpatialTransformIntent> depths) {
  return evaluate_generator_effectors(eval,
      document,
      {cloner.cloner_effectors, cloner.cloner_components,
       cloner.cloner_source_seed,
       [&cloner](std::uint32_t occurrence, std::uint32_t count) {
         return cloner_source_index(cloner, occurrence, count);
        }, std::move(member_anchor), attributes, cloner.id, {}, std::move(layout), false, {}, 0, {}, false,
        std::move(automata), depths},
      cloner_inverse, placements, random_indices, source_count, probe, time_seconds, audio);
}

double field_time_value(const TimeFieldSettings& time, double seconds) noexcept {
  return sample_time_field(time, seconds, 0, {});
}
}  // namespace vecto::core
