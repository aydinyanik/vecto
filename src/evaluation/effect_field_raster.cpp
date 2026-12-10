#include "effect_field_raster.hpp"

#include "effector_field_evaluator.hpp"
#include "fx_pass_fields.hpp"
#include "object_field_sampler.hpp"
#include "curvature_field_sampler.hpp"
#include "growth_field_sampler.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/core/noise.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace vecto::core {
namespace {
constexpr std::size_t sample_grain = 4096;
// Each layer reads its arrival map again per pixel, so a stack cannot grow without limit.
constexpr std::size_t kMaximumGrowthStackLayers = 8;

struct MaskGroup {
  std::vector<bool> affected_layers;
  std::vector<std::size_t> targets;
};

}  // namespace

// The Noise Field's whole signal, clamp01(Remap(Invert((noise + 1) / 2))), as one signed
// noise Remap: Invert mirrors the Field Remap's X, and its [0, 1] values scale to [-1, 1].
// Bezier profiles map exactly. Two non-identity Remaps do not compose into one profile.
std::optional<ScalarNoiseSettings> noise_field_signal(const FieldStackSampler::ProceduralGpuSource& source) {
  auto noise = source.noise;
  const auto near = [](double a, double b) { return std::abs(a - b) <= 1e-9; };
  const auto& own = noise.remap;
  const bool own_identity = own.empty() || (own.size() == 2 && own[0].position == 0.0 && own[0].value == -1.0 &&
      near(own[0].out_handle.x, 1.0 / 3.0) && near(own[0].out_handle.y, 2.0 / 3.0) &&
      own[1].position == 1.0 && own[1].value == 1.0 &&
      near(own[1].in_handle.x, -1.0 / 3.0) && near(own[1].in_handle.y, -2.0 / 3.0));
  if (source.remap.empty()) {
    if (!source.invert) return noise;
    if (own_identity) noise.remap = default_noise_remap();
    for (auto& point : noise.remap) { point.value = -point.value; point.in_handle.y = -point.in_handle.y; point.out_handle.y = -point.out_handle.y; }
    return noise;
  }
  if (!own_identity) return std::nullopt;
  noise.remap.clear();
  for (const auto& point : source.remap) {
    auto signed_point = point;
    signed_point.value = 2 * point.value - 1;
    signed_point.in_handle.y *= 2; signed_point.out_handle.y *= 2;
    noise.remap.push_back(signed_point);
  }
  if (source.invert) {
    std::ranges::reverse(noise.remap);
    for (auto& point : noise.remap) {
      point.position = 1 - point.position;
      const auto in = point.in_handle;
      point.in_handle = {-point.out_handle.x, point.out_handle.y};
      point.out_handle = {-in.x, in.y};
    }
  }
  return noise;
}

namespace {
template<class Task>
void raster_ranges(const FieldStackSampler& sampler, std::size_t count, std::size_t work, Task&& task) {
  const auto ranges = (count + sample_grain - 1) / sample_grain;
  if (sampler.parallel_samples) parallel_work(ranges, work, task, WorkOrder::stable);
  else for (std::size_t range = 0; range < ranges; ++range) task(range);
}

// A target driven by exactly one top-level Object Field source layer, without history,
// renders per pixel on the GPU (docs/features/object-field.md section 7).
std::shared_ptr<const EvaluatedObjectFieldParameter> object_field_parameter(const FieldStackSampler& sampler,
    std::span<const FieldAssignment> layers, const EffectFieldTarget& target,
    std::vector<std::shared_ptr<const EvaluatedObjectFieldProgram>>& programs) {
  if (sampler.history_sample_work != 0 || target.logarithmic_mask || sampler.object_fields.size() != layers.size())
    return nullptr;
  std::optional<std::size_t> only;
  for (std::size_t i = 0; i < layers.size(); ++i) {
    if (!layers[i].enabled || !field_assignment_affects(layers[i], target.property)) continue;
    if (only) return nullptr;
    only = i;
  }
  if (!only) return nullptr;
  const auto& layer = layers[*only];
  const auto& prepared = sampler.object_fields[*only];
  if (layer.kind != FieldLayerKind::source || layer.parent_id || !prepared || layer.value_type == FieldValueType::color)
    return nullptr;
  if (programs.size() != layers.size()) programs.resize(layers.size());
  if (!programs[*only]) programs[*only] = prepared->gpu_program();
  if (!programs[*only]) return nullptr;
  auto parameter = std::make_shared<EvaluatedObjectFieldParameter>();
  parameter->program = programs[*only];
  parameter->value = layer.mode == FieldLayerMode::value;
  auto vector = field_vector_component(target.property);
  if (parameter->value && layer.value_type == FieldValueType::vector2 && !vector)
    return nullptr;
  const bool y = vector && target.property == vector->y;
  const bool axis = parameter->value && layer.value_type == FieldValueType::vector2 && vector;
  parameter->channel = axis ? (y ? 1 : 0) : 2;
  parameter->low = axis ? (y ? layer.vector_low.y : layer.vector_low.x) : layer.low;
  parameter->high = axis ? (y ? layer.vector_high.y : layer.vector_high.x) : layer.high;
  parameter->blend = layer.blend_mode; parameter->strength = layer.strength;
  parameter->base = target.base; parameter->neutral = target.neutral;
  parameter->minimum = target.minimum; parameter->maximum = target.maximum;
  return parameter;
}

std::shared_ptr<const EvaluatedCurvatureParameter> curvature_parameter(const FieldStackSampler& sampler,
    std::span<const FieldAssignment> layers, const EffectFieldTarget& target) {
  if (sampler.history_sample_work || target.logarithmic_mask || sampler.curvatures.size() != layers.size()) return {};
  std::optional<std::size_t> only;
  for (std::size_t i = 0; i < layers.size(); ++i) {
    if (!layers[i].enabled || !field_assignment_affects(layers[i], target.property)) continue;
    if (only) return {};
    only = i;
  }
  if (!only) return {};
  const auto& layer = layers[*only];
  const auto& source = sampler.curvatures[*only];
  if (!source || layer.kind != FieldLayerKind::source || layer.parent_id || layer.value_type == FieldValueType::color) return {};
  const bool value = layer.mode == FieldLayerMode::value;
  auto vector = field_vector_component(target.property);
  if (value && layer.value_type == FieldValueType::vector2 && !vector) return {};
  const bool vector_value = value && layer.value_type == FieldValueType::vector2;
  const bool y = vector && target.property == vector->y;
  auto result = std::make_shared<EvaluatedCurvatureParameter>();
  result->analysis = source->field->analysis(); result->geometry_key = result->analysis->key();
  result->rays = result->analysis->rays(); result->settings = source->field->settings();
  result->owner_to_world = source->field->owner_to_world(); result->invert = source->invert;
  result->value = value; result->blend = layer.blend_mode; result->strength = layer.strength;
  result->low = vector_value ? (y ? layer.vector_low.y : layer.vector_low.x) : layer.low;
  result->high = vector_value ? (y ? layer.vector_high.y : layer.vector_high.x) : layer.high;
  result->base = target.base; result->neutral = target.neutral;
  result->minimum = target.minimum; result->maximum = target.maximum;
  return result;
}

// One Growth source layer read per pixel from the GPU arrival map, over the layers below it.
std::shared_ptr<const EvaluatedGrowthParameter> growth_layer_parameter(const FieldStackSampler::GrowthGpuSource& source,
    const FieldAssignment& layer, const EffectFieldTarget& target, std::shared_ptr<const EvaluatedGrowthParameter> below) {
  const bool value = layer.mode == FieldLayerMode::value;
  const auto vector = field_vector_component(target.property);
  // A Vector2 Value drives only vector components (a scalar target ignores it).
  if (value && layer.value_type == FieldValueType::vector2 && !vector) return {};
  const auto& field = *source.field;
  const auto to_owner = inverse(field.owner_to_solve);
  if (!to_owner) return {};
  const bool axis = value && layer.value_type == FieldValueType::vector2;
  const bool y = vector && target.property == vector->y;
  auto result = std::make_shared<EvaluatedGrowthParameter>();
  result->input = field.input;
  result->output = layer.growth_output == FieldGrowthOutput::field
      ? field.settings.output
      : static_cast<GrowthOutput>(static_cast<int>(layer.growth_output) - 1);
  result->clock = field.clock;
  result->trail_length = field.settings.trail_length;
  result->softness = field.settings.softness;
  result->push = field.settings.push;
  result->direction_smoothing = field.settings.direction_smoothing;
  result->owner_to_solve = field.owner_to_solve;
  result->solve_to_owner = *to_owner;
  result->channel = axis ? (y ? 1 : 0) : 2;
  result->invert = source.invert;
  result->value = value;
  result->blend = layer.blend_mode;
  result->strength = layer.strength;
  result->low = axis ? (y ? layer.vector_low.y : layer.vector_low.x) : layer.low;
  result->high = axis ? (y ? layer.vector_high.y : layer.vector_high.x) : layer.high;
  result->base = target.base;
  result->neutral = target.neutral;
  result->minimum = target.minimum;
  result->maximum = target.maximum;
  result->below = std::move(below);
  return result;
}

// A target driven only by top-level Growth layers reads the GPU arrival maps per pixel. The
// shader chains them bottom first, each with its own Field, Output and blend.
std::shared_ptr<const EvaluatedGrowthParameter> growth_parameter(const FieldStackSampler& sampler,
    std::span<const FieldAssignment> layers, const EffectFieldTarget& target) {
  if (sampler.history_sample_work || target.logarithmic_mask || sampler.growths.size() != layers.size()) return {};
  std::shared_ptr<const EvaluatedGrowthParameter> stack;
  std::size_t count = 0;
  for (std::size_t i = 0; i < layers.size(); ++i) {
    const auto& layer = layers[i];
    if (!layer.enabled || !field_assignment_affects(layer, target.property)) continue;
    const auto& source = sampler.growths[i];
    if (!source || layer.kind != FieldLayerKind::source || layer.parent_id || layer.value_type == FieldValueType::color ||
        ++count > kMaximumGrowthStackLayers) return {};
    stack = growth_layer_parameter(*source, layer, target, std::move(stack));
    if (!stack) return {};
  }
  return stack;
}

// A target driven by exactly one top-level Noise source layer, without history, evaluates
// the authored signal per pixel on the GPU instead of a CPU-sampled grid.
std::shared_ptr<const EvaluatedNoiseFieldParameter> noise_field_parameter(const FieldStackSampler& sampler,
    std::span<const FieldAssignment> layers, const EffectFieldTarget& target) {
  if (sampler.history_sample_work || target.logarithmic_mask || sampler.procedurals.size() != layers.size()) return {};
  std::optional<std::size_t> only;
  for (std::size_t i = 0; i < layers.size(); ++i) {
    if (!layers[i].enabled || !field_assignment_affects(layers[i], target.property)) continue;
    if (only) return {};
    only = i;
  }
  if (!only) return {};
  const auto& layer = layers[*only];
  const auto& source = sampler.procedurals[*only];
  // A Vector2 Value reads a second noise stream for Y; it keeps the CPU map.
  if (!source || source->kind != FieldKind::noise || layer.kind != FieldLayerKind::source || layer.parent_id || layer.value_type != FieldValueType::scalar)
    return {};
  if (source->parameters) return {};  // Its own layers need the Field program (fx_pass_fields.hpp).
  auto signal = noise_field_signal(*source);
  if (!signal || !valid_scalar_noise_settings(*signal) || signal->remap.size() == 1 || signal->remap.size() > 64) return {};
  auto result = std::make_shared<EvaluatedNoiseFieldParameter>();
  result->noise = std::move(*signal); result->owner_to_noise = source->owner_to_field;
  result->value = layer.mode == FieldLayerMode::value; result->blend = layer.blend_mode; result->strength = layer.strength;
  result->low = layer.low; result->high = layer.high;
  result->base = target.base; result->neutral = target.neutral;
  result->minimum = target.minimum; result->maximum = target.maximum;
  return result;
}

// A target driven by exactly one top-level Optical Flow source layer with an identity
// Remap, without history, renders per pixel on the GPU from the analysis grid.
std::shared_ptr<const EvaluatedOpticalFlowParameter> optical_flow_parameter(const FieldStackSampler& sampler,
    std::span<const FieldAssignment> layers, const EffectFieldTarget& target) {
  if (sampler.history_sample_work != 0 || target.logarithmic_mask || sampler.optical_flows.size() != layers.size())
    return nullptr;
  std::optional<std::size_t> only;
  for (std::size_t i = 0; i < layers.size(); ++i) {
    if (!layers[i].enabled || !field_assignment_affects(layers[i], target.property)) continue;
    if (only) return nullptr;
    only = i;
  }
  if (!only) return nullptr;
  const auto& layer = layers[*only];
  const auto& source = sampler.optical_flows[*only];
  if (layer.kind != FieldLayerKind::source || layer.parent_id || !source || layer.value_type == FieldValueType::color)
    return nullptr;
  const bool value = layer.mode == FieldLayerMode::value;
  auto vector = field_vector_component(target.property);
  // A Vector2 Value drives only vector components (a scalar target ignores it).
  if (value && layer.value_type == FieldValueType::vector2 && !vector) return nullptr;
  const auto& field = source->field;
  const auto& settings = field.settings;
  auto parameter = std::make_shared<EvaluatedOpticalFlowParameter>();
  const bool accumulated = settings.mode == OpticalFlowMode::accumulated;
  parameter->grid = field.grid && (!accumulated || field.grid->has_accumulated()) ? field.grid : nullptr;
  parameter->vectors = !accumulated ? OpticalFlowVectors::motion
      : field.map == OpticalFlowMap::inverse ? OpticalFlowVectors::inverse : OpticalFlowVectors::forward;
  const auto& m = field.owner_to_image;
  const auto& b = field.bounds;
  parameter->owner_to_uv = {m.a / b.width, m.b / b.height, m.c / b.width, m.d / b.height,
                            (m.tx - b.x) / b.width, (m.ty - b.y) / b.height};
  parameter->camera = settings.camera_motion;
  if (parameter->grid) {
    parameter->translation = accumulated ? parameter->grid->accumulated_translation : parameter->grid->translation;
    parameter->similarity = accumulated ? parameter->grid->accumulated_similarity : parameter->grid->similarity;
  }
  parameter->accumulated = accumulated;
  parameter->lost_zero = settings.lost_content == OpticalFlowLostContent::zero;
  parameter->time_scale = field.time_scale; parameter->deadzone = settings.deadzone;
  parameter->cell_source_pixels = field.cell_source_pixels; parameter->gain = settings.gain;
  parameter->cell_to_owner = field.cell_to_owner;
  parameter->output = settings.output; parameter->full_magnitude = std::max(settings.full_magnitude, 1e-9);
  parameter->invert = source->invert;
  const bool y = vector && target.property == vector->y;
  parameter->vector_axes = value && layer.value_type == FieldValueType::vector2;
  parameter->channel = y ? 1 : 0;
  parameter->value = value;
  parameter->low = parameter->vector_axes ? (y ? layer.vector_low.y : layer.vector_low.x) : layer.low;
  parameter->high = parameter->vector_axes ? (y ? layer.vector_high.y : layer.vector_high.x) : layer.high;
  parameter->blend = layer.blend_mode; parameter->strength = layer.strength;
  parameter->base = target.base; parameter->neutral = target.neutral;
  parameter->minimum = target.minimum; parameter->maximum = target.maximum;
  return parameter;
}

void raster_group(const FieldStackSampler& sampler, std::span<const EffectFieldTarget> targets,
    const MaskGroup& group, std::span<EvaluatedEffect::ParameterMap> maps, Rect bounds,
    std::uint32_t width, std::uint32_t height, bool mask_only) {
  const auto count = std::size_t(width) * height;
  const auto ranges = (count + sample_grain - 1) / sample_grain;
  std::vector<std::shared_ptr<std::vector<float>>> pixels;
  for (const auto i : group.targets) {
    auto& map = maps[i];
    map.bounds = bounds; map.width = width; map.height = height;
    pixels.push_back(std::make_shared<std::vector<float>>(count));
  }
  std::vector<std::pair<float, float>> extrema(ranges * pixels.size());
  const auto& first = targets[group.targets.front()];
  raster_ranges(sampler, count, count * std::max(std::size_t{1}, sampler.sample_work), [&](std::size_t range) {
    const auto begin = range * sample_grain, end = std::min(begin + sample_grain, count);
    auto x = static_cast<std::uint32_t>(begin % width);
    auto y = static_cast<std::uint32_t>(begin / width);
    for (auto pixel = begin; pixel < end; ++pixel) {
      const Point p{bounds.x + (x + .5) * bounds.width / width,
                    bounds.y + (y + .5) * bounds.height / height};
      const auto sample = sampler.evaluate(first.base, p, 0, {}, {}, first.property);
      const auto weight = sample.mask_weight();
      for (std::size_t j = 0; j < pixels.size(); ++j) {
        const auto& target = targets[group.targets[j]];
        const auto value = masked_effect_field_value(target, mask_only ? target.base : sample.value, weight);
        (*pixels[j])[pixel] = static_cast<float>(std::clamp(value, target.minimum, target.maximum));
      }
      if (++x == width) { x = 0; ++y; }
    }
    for (std::size_t j = 0; j < pixels.size(); ++j) {
      const auto [low, high] = std::minmax_element(pixels[j]->begin() + begin, pixels[j]->begin() + end);
      extrema[range * pixels.size() + j] = {*low, *high};
    }
  });
  for (std::size_t j = 0; j < pixels.size(); ++j) {
    auto& map = maps[group.targets[j]];
    map.minimum = extrema[j].first; map.maximum = extrema[j].second;
    for (std::size_t range = 1; range < ranges; ++range) {
      map.minimum = std::min(map.minimum, double(extrema[range * pixels.size() + j].first));
      map.maximum = std::max(map.maximum, double(extrema[range * pixels.size() + j].second));
    }
  }
  // Keep the existing float-value encoding: normalizing weights directly would
  // change signed/clamped/logarithmic targets and lose small-offset precision.
  raster_ranges(sampler, count, count * pixels.size(), [&](std::size_t range) {
    const auto begin = range * sample_grain, end = std::min(begin + sample_grain, count);
    for (std::size_t j = 0; j < pixels.size(); ++j) {
      const auto& map = maps[group.targets[j]];
      const double extent = map.maximum - map.minimum;
      for (auto pixel = begin; pixel < end; ++pixel) {
        auto& value = (*pixels[j])[pixel];
        value = extent > 0 ? float((value - map.minimum) / extent) : 0.f;
      }
    }
  });
  for (std::size_t j = 0; j < pixels.size(); ++j) maps[group.targets[j]].pixels = std::move(pixels[j]);
}
} // namespace

void sample_effect_field_maps(const FieldStackSampler& sampler,
    std::span<const EffectFieldTarget> targets, std::span<const FieldAssignment> layers,
    std::span<EvaluatedEffect::ParameterMap> maps, Rect bounds, EvaluationQuality quality,
    bool allow_color_range_gpu, bool allow_object_field_gpu, unsigned maximum_dimension) {
  std::vector<std::shared_ptr<const EvaluatedObjectFieldProgram>> object_programs;
  if (bounds.empty()) return;
  auto [width, height] = field_raster_size(sampler, bounds, quality);
  if(maximum_dimension) {width=std::min(width,maximum_dimension);height=std::min(height,maximum_dimension);}
  // Historical/typed Value programs can vary independently of the current mask.
  const bool mask_only = !sampler.has_values && !sampler.has_vector_values &&
      !sampler.has_color_values && sampler.history_sample_work == 0;
  std::vector<MaskGroup> groups;
  for (std::size_t i = 0; i < targets.size(); ++i) {
    maps[i].color_range.reset();
    maps[i].object_field.reset();
    maps[i].optical_flow.reset();
    maps[i].curvature.reset();
    maps[i].growth.reset();
    maps[i].noise.reset();
    maps[i].pass_program.reset();
    // A parameter no enabled layer drives keeps its base value: no raster to sample.
    if (std::ranges::none_of(layers, [&](const FieldAssignment& layer) {
          return layer.enabled && field_assignment_affects(layer, targets[i].property);
        })) {
      auto& map = maps[i]; map.bounds = bounds; map.width = map.height = 0; map.pixels.reset();
      map.minimum = map.maximum = std::clamp(targets[i].base, targets[i].minimum, targets[i].maximum);
      continue;
    }
    if (allow_object_field_gpu)
      if (auto parameter = object_field_parameter(sampler, layers, targets[i], object_programs); parameter) {
        auto& map = maps[i]; map.bounds = bounds; map.width = map.height = 0; map.pixels.reset();
        map.object_field = std::move(parameter);
        continue;
      }
    if (allow_object_field_gpu)
      if (auto parameter = growth_parameter(sampler, layers, targets[i]); parameter) {
        auto& map = maps[i]; map.bounds = bounds; map.width = map.height = 0; map.pixels.reset();
        map.growth = std::move(parameter);
        continue;
      }
    if (allow_object_field_gpu)
      if (auto parameter = curvature_parameter(sampler, layers, targets[i]); parameter) {
        auto& map = maps[i]; map.bounds = bounds; map.width = map.height = 0; map.pixels.reset();
        map.curvature = std::move(parameter);
        continue;
      }
    if (allow_object_field_gpu)
      if (auto parameter = noise_field_parameter(sampler, layers, targets[i]); parameter) {
        auto& map = maps[i]; map.bounds = bounds; map.width = map.height = 0; map.pixels.reset();
        map.noise = std::move(parameter);
        continue;
      }
    if (allow_object_field_gpu)
      if (auto parameter = optical_flow_parameter(sampler, layers, targets[i]); parameter) {
        auto& map = maps[i]; map.bounds = bounds; map.width = map.height = 0; map.pixels.reset();
        map.optical_flow = std::move(parameter);
        continue;
      }
    if (allow_color_range_gpu && sampler.color_range && mask_only && !targets[i].logarithmic_mask) {
      const auto& target = targets[i];
      auto program = std::make_shared<EvaluatedColorRangeParameter>();
      for (const auto& layer : *sampler.color_range)
        if (field_assignment_affects(layers[layer.assignment_index], target.property)) program->layers.push_back(layer);
      program->base = target.base; program->neutral = target.neutral;
      program->minimum = target.minimum; program->maximum = target.maximum;
      auto& map = maps[i]; map.bounds = bounds; map.width = map.height = 0; map.pixels.reset();
      map.minimum = std::clamp(std::min(target.base, target.neutral), target.minimum, target.maximum);
      map.maximum = std::clamp(std::max(target.base, target.neutral), target.minimum, target.maximum);
      map.color_range = std::move(program);
      continue;
    }
    const auto& target = targets[i];
    if (mask_only && target.base == target.neutral) {
      auto& map = maps[i];
      map.bounds = bounds; map.width = map.height = 1;
      map.minimum = map.maximum = static_cast<float>(std::clamp(target.base, target.minimum, target.maximum));
      map.pixels = std::make_shared<const std::vector<float>>(1, 0.f);
      continue;
    }
    if (allow_object_field_gpu && sample_field_program_map(sampler, target, maps[i], bounds, quality)) continue;
    std::vector<bool> affected;
    if (mask_only) {
      affected.reserve(layers.size());
      for (const auto& layer : layers) affected.push_back(field_assignment_affects(layer, target.property));
      const auto existing = std::ranges::find(groups, affected, &MaskGroup::affected_layers);
      if (existing != groups.end()) { existing->targets.push_back(i); continue; }
    }
    groups.push_back({std::move(affected), {i}});
  }
  for (const auto& group : groups) raster_group(sampler, targets, group, maps, bounds, width, height, mask_only);
}
} // namespace vecto::core
