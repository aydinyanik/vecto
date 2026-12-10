#include "fx_pass_fields.hpp"

#include "effect_field_raster.hpp"
#include "effector_field_evaluator.hpp"
#include "path_field_data.hpp"
#include "scalar_noise_evaluator.hpp"
#include "seeded_random.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/core/fx_pass_view.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <tuple>

namespace vecto::core {
namespace {
using Program = EvaluatedFieldPassProgram;
constexpr std::size_t kGrain = 4096;
constexpr double kUnknown = 1e100;
// Fallback maps of all passes together stay within this many samples (64 MiB of floats).
constexpr std::size_t kFallbackSampleBudget = 16U * 1024U * 1024U;
constexpr std::size_t kMaximumPlaneEdge = 16384;

struct Range final { double low{}, high{}; };
Range hull(Range a, Range b) { return {std::min(a.low, b.low), std::max(a.high, b.high)}; }
// The CPU layer operation (FieldLayerProgram::operation) at interval endpoints.
double operation(double current, double operand, FieldBlendMode mode) noexcept {
  double result = current;
  switch (mode) {
    case FieldBlendMode::add: result = current + operand; break;
    case FieldBlendMode::subtract: result = current - operand; break;
    case FieldBlendMode::multiply: result = current * operand; break;
    case FieldBlendMode::divide: if (std::abs(operand) > 1e-12) result = current / operand; break;
    case FieldBlendMode::minimum: result = std::min(current, operand); break;
    case FieldBlendMode::maximum: result = std::max(current, operand); break;
    case FieldBlendMode::difference: result = std::abs(current - operand); break;
    case FieldBlendMode::exclude: result = current + operand - 2.0 * current * operand; break;
    case FieldBlendMode::replace: result = operand; break;
    case FieldBlendMode::average: result = (current + operand) * 0.5; break;
    case FieldBlendMode::power: result = std::pow(current, operand); break;
  }
  return std::isfinite(result) ? result : current;
}
Range arithmetic(Range a, Range b, FieldBlendMode mode) {
  if (mode == FieldBlendMode::divide) {
    const double low = std::min(b.low, b.high), high = std::max(b.low, b.high);
    if (low >= -1e-12 && high <= 1e-12) return a;
    if (low <= 1e-12 && high >= -1e-12) return {-kUnknown, kUnknown};
  }
  if (mode == FieldBlendMode::power) return {-kUnknown, kUnknown};
  if (mode == FieldBlendMode::difference) return {0, std::max(std::abs(a.low - b.high), std::abs(a.high - b.low))};
  Range result{kUnknown, -kUnknown};
  for (const double x : {a.low, a.high}) for (const double y : {b.low, b.high}) {
    const double n = operation(x, y, mode);
    result = {std::min(result.low, n), std::max(result.high, n)};
  }
  return result;
}
// current + t * (next - current), with t spanning `t`.
Range mix(Range current, Range next, Range t) {
  return arithmetic(current, arithmetic(t, arithmetic(next, current, FieldBlendMode::subtract),
      FieldBlendMode::multiply), FieldBlendMode::add);
}

// FX that read map pixels or exact extremes on the CPU get exact per-pass maps.
bool reads_map_pixels(EffectType type) noexcept {
  return type == EffectType::erode_dilate || type == EffectType::contour_lines || type == EffectType::fragment_shift ||
      type == EffectType::temporal_shift || type == EffectType::datamosh || type == EffectType::organic_flow ||
      type == EffectType::ink_bleed || is_grid_simulation(type);
}

struct Compiled final {
  std::shared_ptr<Program> program;
  std::vector<std::size_t> operand_layers, iteration_layers;  // source layer indices in the sampler
  std::vector<Range> operand_scalar, operand_weight;
  std::vector<bool> operand_absent;
  struct Parameter;
  std::vector<Parameter> parameters;  // driven parameters of this program's procedural sources
};
// One driven parameter: its own stack, compiled, with the source that reads it.
struct Compiled::Parameter final {
  Compiled compiled;
  std::shared_ptr<const FieldStackSampler> stack;
  EffectFieldTarget target;
  FieldParameterSlot slot{};
  std::size_t procedural{};
};

std::uint64_t mix_hash(std::uint64_t hash, std::uint64_t value) noexcept {
  hash ^= value + 0x9e3779b97f4a7c15ULL + (hash << 6) + (hash >> 2);
  return hash * 0xff51afd7ed558ccdULL;
}
std::uint64_t hash_floats(std::uint64_t hash, const std::vector<float>& values) noexcept {
  for (const float value : values) hash = mix_hash(hash, std::bit_cast<std::uint32_t>(value));
  return hash;
}

// The layers driving `property`, in scope order, as the program evaluates them
// (FieldLayerProgram::scope): disabled and unaffected layers drop with their children.
// Sources with a `procedurals` entry become procedural operands. For a vector component
// (`axis` 0 for X, 1 for Y) the typed scopes, the top level and Value groups, read a
// Vector2 Value's channel and skip Value Inverts; Mask group scopes stay scalar
// (field_layer_typed.inc).
std::optional<Compiled> compile(const FieldStackSampler::PassAccess& access, std::string_view property,
    std::span<const std::shared_ptr<const FieldStackSampler::ProceduralGpuSource>> procedurals = {}, int axis = -1,
    bool path_sources = true, std::size_t nesting = 0) {
  Compiled compiled;
  auto program = std::make_shared<Program>();
  const auto& layers = access.layers;
  const auto lut = [&](const std::vector<SplineProfilePoint>& profile) {
    const auto row = std::int32_t(program->luts.size() / Program::kLutSize);
    for (std::uint32_t x = 0; x < Program::kLutSize; ++x) {
      const double position = double(x) / double(Program::kLutSize - 1);
      program->luts.push_back(float(evaluate_spline_profile(profile, position).value_or(position)));
    }
    return row;
  };
  // remap_field_source(local_field(...)): Noise folds Invert and the Field Remap into its
  // own signed Remap when they compose exactly; otherwise Invert and a LUT row follow.
  const auto procedural = [&](const FieldStackSampler::ProceduralGpuSource& source, bool y_stream, int channel) -> std::int32_t {
    Program::Procedural out{source.kind, source.size, source.noise, source.owner_to_field, source.invert};
    if (source.kind == FieldKind::path) {
      out.path = source.path_program();
      out.path_channel = channel;
      if (!out.path) return -1;
    }
    bool folded = false;
    if (source.kind == FieldKind::noise) {
      if (auto signal = noise_field_signal(source);
          signal && valid_scalar_noise_settings(*signal) && signal->remap.size() != 1 && signal->remap.size() <= 64) {
        out.noise = std::move(*signal); out.invert = false; folded = true;
      } else if (!valid_scalar_noise_settings(out.noise) || out.noise.remap.size() == 1 || out.noise.remap.size() > 64) {
        return -1;
      }
      // A Vector2 Value's Y channel is a second noise stream (field_vector_source_sample).
      if (y_stream) out.noise.seed = std::int32_t(seeded_random::hash32(std::uint32_t(source.noise.seed) ^ 0x68bc21ebu));
    }
    if (!folded && !source.remap.empty()) out.lut = lut(source.remap);
    if (source.parameters) {
      // Only a stack the GPU computes entirely stays per pixel. Anything else returns -1: this
      // source then becomes a raster operand, which the CPU samples through its own layers.
      const auto& stack = *source.parameters;
      const auto* nested = stack.pass_access.get();
      if (nesting >= kMaximumGpuParameterDepth || !nested || !nested->separable || stack.history_sample_work ||
          stack.has_color_values || stack.procedurals.size() != nested->layers.size()) return -1;
      std::vector<Compiled::Parameter> inputs;
      for (const auto& input : source.inputs) {
        auto child = compile(*nested, input.spec.property, stack.procedurals, -1, path_sources, nesting + 1);
        if (!child || !child->operand_layers.empty() || !child->iteration_layers.empty() ||
            child->program->procedurals.empty()) return -1;
        out.parameters.push_back({input.spec.slot, input.base, child->program});
        inputs.push_back({std::move(*child), source.parameters,
            {input.spec.property, input.spec.label, input.base, input.spec.low, input.spec.high, 0.0},
            input.spec.slot, program->procedurals.size()});
      }
      std::ranges::move(inputs, std::back_inserter(compiled.parameters));
    }
    program->procedurals.push_back(std::move(out));
    return std::int32_t(program->procedurals.size() - 1);
  };
  std::vector<std::vector<std::size_t>> children(layers.size() + 1);
  for (std::size_t i = 0; i < layers.size(); ++i) {
    const auto parent = layers[i].parent_id ? std::ranges::find(layers, *layers[i].parent_id, &FieldAssignment::id) : layers.end();
    children[parent == layers.end() ? layers.size() : std::size_t(parent - layers.begin())].push_back(i);
  }
  bool supported = true;
  const auto visit = [&](auto&& self, std::size_t parent, std::int32_t output, unsigned depth, bool typed) -> void {
    if (depth > 16) return;
    for (const auto i : children[parent]) {
      const auto& layer = layers[i];
      if (!layer.enabled || !field_assignment_affects(layer, property)) continue;
      if (layer.kind == FieldLayerKind::echo) { supported = false; return; }
      const bool value = layer.mode == FieldLayerMode::value;
      if (typed && value && layer.kind == FieldLayerKind::invert) continue;
      const bool channel = typed && value && layer.kind == FieldLayerKind::source && layer.value_type == FieldValueType::vector2;
      // A non-scalar Value source never changes a scalar target (FieldLayerProgram::apply).
      if (layer.kind == FieldLayerKind::source && value && layer.value_type != FieldValueType::scalar && !channel) continue;
      Program::Layer out{layer.kind, layer.mode, layer.blend_mode, output, -1, -1, -1, -1, float(layer.strength),
          float(layer.low), float(layer.high), float(layer.input_low), float(layer.input_high)};
      if (channel) {
        out.low = float(axis == 1 ? layer.vector_low.y : layer.vector_low.x);
        out.high = float(axis == 1 ? layer.vector_high.y : layer.vector_high.x);
      }
      if (layer.kind == FieldLayerKind::source) {
        auto* source = i < procedurals.size() ? procedurals[i].get() : nullptr;
        if (source && source->kind == FieldKind::path && !path_sources) source = nullptr;
        if (i < access.iteration_sources.size() && access.iteration_sources[i]) {
          out.iteration = std::int32_t(compiled.iteration_layers.size()); compiled.iteration_layers.push_back(i);
        } else if (source) {
          out.procedural = procedural(*source, channel && axis == 1, channel ? axis : 2);
        }
        if (out.iteration < 0 && out.procedural < 0) {
          if (channel) { supported = false; return; }  // raster operands carry only the scalar channel
          out.operand = std::int32_t(compiled.operand_layers.size()); compiled.operand_layers.push_back(i);
        }
      }
      if (layer.kind == FieldLayerKind::remap && layer.remap.size() >= 2) out.lut = lut(layer.remap);
      program->layers.push_back(out);
      if (layer.kind == FieldLayerKind::group)
        self(self, i, std::int32_t(program->layers.size() - 1), depth + 1, typed && value);
    }
  };
  visit(visit, layers.size(), -1, 0, axis >= 0);
  if (!supported || program->layers.size() > Program::kMaximumLayers ||
      compiled.operand_layers.size() > Program::kMaximumOperands ||
      program->procedurals.size() > Program::kMaximumOperands ||
      compiled.iteration_layers.size() > Program::kMaximumIterationSources) return std::nullopt;
  for (const auto& layer : program->layers) {
    program->structure += char('a' + int(layer.kind)); program->structure += char('a' + int(layer.mode));
    program->structure += char('a' + int(layer.blend));
    program->structure += std::to_string(layer.parent) +
        (layer.operand >= 0 ? "o" : layer.iteration >= 0 ? "i" : layer.procedural >= 0 ? "p" : "") +
        (layer.lut >= 0 ? "l" : "") + std::to_string(std::max({layer.operand, layer.iteration, layer.procedural, layer.lut})) + ';';
  }
  for (const auto& source : program->procedurals) {
    program->structure += "|" + std::string(1, char('a' + int(source.kind))) + std::to_string(source.lut);
    for (const auto& parameter : source.parameters) program->structure += "s" + std::to_string(int(parameter.slot));
  }
  program->iteration_sources = std::uint32_t(compiled.iteration_layers.size());
  compiled.program = std::move(program);
  return compiled;
}

void raster_operands(Compiled& compiled, const FieldStackSampler& sampler, const FieldStackSampler::PassAccess& access) {
  if (compiled.operand_layers.empty()) return;
  auto& program = *compiled.program;
  const auto count = std::size_t(program.width) * program.height;
  const auto ranges = (count + kGrain - 1) / kGrain;
  const auto operands = compiled.operand_layers.size();
  std::vector<std::shared_ptr<std::vector<float>>> pixels;
  for (std::size_t j = 0; j < operands; ++j) pixels.push_back(std::make_shared<std::vector<float>>(count * 2));
  struct Extent final { Range scalar{kUnknown, -kUnknown}, weight{kUnknown, -kUnknown}; bool absent{}; };
  std::vector<Extent> extents(ranges * operands);
  const auto& bounds = program.bounds;
  const auto task = [&](std::size_t range) {
    const auto begin = range * kGrain, end = std::min(begin + kGrain, count);
    for (auto pixel = begin; pixel < end; ++pixel) {
      const auto x = pixel % program.width, y = pixel / program.width;
      const Point p{bounds.x + (double(x) + .5) * bounds.width / program.width,
                    bounds.y + (double(y) + .5) * bounds.height / program.height};
      for (std::size_t j = 0; j < operands; ++j) {
        auto& extent = extents[range * operands + j];
        const auto sample = access.sample(compiled.operand_layers[j], p);
        auto* out = pixels[j]->data() + pixel * 2;
        if (!sample || !std::isfinite(sample->scalar) || !std::isfinite(sample->weight)) {
          out[0] = 0; out[1] = -1; extent.absent = true; continue;
        }
        out[0] = float(sample->scalar); out[1] = float(std::max(0.0, sample->weight));
        extent.scalar = {std::min(extent.scalar.low, double(out[0])), std::max(extent.scalar.high, double(out[0]))};
        extent.weight = {std::min(extent.weight.low, double(out[1])), std::max(extent.weight.high, double(out[1]))};
      }
    }
  };
  const auto work = count * std::max<std::size_t>(1, sampler.sample_work);
  if (sampler.parallel_samples) parallel_work(ranges, work, task, WorkOrder::stable);
  else for (std::size_t range = 0; range < ranges; ++range) task(range);
  compiled.operand_scalar.assign(operands, {kUnknown, -kUnknown});
  compiled.operand_weight.assign(operands, {kUnknown, -kUnknown});
  compiled.operand_absent.assign(operands, false);
  for (std::size_t range = 0; range < ranges; ++range) for (std::size_t j = 0; j < operands; ++j) {
    const auto& extent = extents[range * operands + j];
    compiled.operand_scalar[j] = hull(compiled.operand_scalar[j], extent.scalar);
    compiled.operand_weight[j] = hull(compiled.operand_weight[j], extent.weight);
    if (extent.absent) compiled.operand_absent[j] = true;
  }
  for (auto& operand : pixels) program.operands.push_back(std::move(operand));
}

// Conservative range of one pass's parameter values (field_layer_bounds.inc, with the
// operands' measured ranges, Value weights and this pass's iteration values).
std::pair<double, double> pass_range(const Compiled& compiled, std::uint32_t pass, const EffectFieldTarget& target) {
  const auto& program = *compiled.program;
  struct Scope final { Range value, mask{1, 1}; bool has_value{}, has_mask{}, unbounded{}; };
  const auto weight_of = [](const Scope& scope) {
    return scope.unbounded ? scope.mask : Range{std::clamp(scope.mask.low, 0.0, 1.0), std::clamp(scope.mask.high, 0.0, 1.0)};
  };
  const auto evaluate = [&](auto&& self, std::int32_t parent, Range start) -> Scope {
    Scope scope{start};
    for (std::size_t i = 0; i < program.layers.size(); ++i) {
      const auto& layer = program.layers[i];
      if (layer.parent != parent) continue;
      const bool values = layer.mode == FieldLayerMode::value;
      auto& current = values ? scope.value : scope.mask;
      Range next = current, weight{1, 1};
      bool absent = false;
      switch (layer.kind) {
        case FieldLayerKind::group: {
          const auto child = self(self, std::int32_t(i), values ? scope.value : Range{});
          if (values) {
            if (!child.has_value) continue;
            next = mix(current, child.value, weight_of(child));
          } else {
            if (!child.has_mask && !child.has_value) continue;
            next = arithmetic(current, child.has_value ? arithmetic(child.value, weight_of(child), FieldBlendMode::multiply)
                : child.mask, layer.blend);
            scope.unbounded |= child.unbounded && layer.strength != 0;
          }
          break;
        }
        case FieldLayerKind::source: {
          Range sample;
          if (layer.iteration >= 0) {
            const auto at = (std::size_t(pass) * program.iteration_sources + std::size_t(layer.iteration)) * 2;
            if (program.iterations[at + 1] < 0) continue;
            sample = {program.iterations[at], program.iterations[at]};
            weight = {program.iterations[at + 1], program.iterations[at + 1]};
          } else if (layer.procedural >= 0) {
            sample = {0, 1};  // remap_field_source clamps to [0, 1]; only a Path source can contribute less
            if (program.procedurals[std::size_t(layer.procedural)].kind == FieldKind::path) weight = {0, 1};
          } else {
            sample = compiled.operand_scalar[std::size_t(layer.operand)];
            weight = compiled.operand_weight[std::size_t(layer.operand)];
            absent = compiled.operand_absent[std::size_t(layer.operand)];
            if (sample.low > sample.high) continue;  // absent everywhere
          }
          if (!values) weight = {1, 1};
          next = arithmetic(current, values ? Range{layer.low + (layer.high - layer.low) * sample.low,
              layer.low + (layer.high - layer.low) * sample.high} : sample, layer.blend);
          if (next.low > next.high) std::swap(next.low, next.high);
          break;
        }
        case FieldLayerKind::math: next = arithmetic(current, {layer.high, layer.high}, layer.blend); break;
        case FieldLayerKind::remap: {
          if (layer.lut < 0) break;
          const auto row = program.luts.begin() + std::ptrdiff_t(layer.lut) * Program::kLutSize;
          const auto index = [](double x) { return std::size_t(std::clamp(x, 0.0, 1.0) * (Program::kLutSize - 1)); };
          const auto first = index(current.low), last = std::min<std::size_t>(Program::kLutSize - 1, index(current.high) + 1);
          next = {kUnknown, -kUnknown};
          for (auto x = first; x <= last; ++x) next = {std::min(next.low, double(row[std::ptrdiff_t(x)])), std::max(next.high, double(row[std::ptrdiff_t(x)]))};
          break;
        }
        case FieldLayerKind::rescale:
          if (std::abs(layer.input_high - layer.input_low) > 1e-12) {
            const auto map = [&](double n) { return layer.low + (n - layer.input_low) / (layer.input_high - layer.input_low) * (layer.high - layer.low); };
            next = {std::min(map(current.low), map(current.high)), std::max(map(current.low), map(current.high))};
          }
          break;
        case FieldLayerKind::clamp: {
          const double low = std::min(layer.low, layer.high), high = std::max(layer.low, layer.high);
          next = {std::clamp(current.low, low, high), std::clamp(current.high, low, high)};
          break;
        }
        case FieldLayerKind::invert: next = {1 - current.high, 1 - current.low}; break;
        case FieldLayerKind::echo: break;
      }
      const Range t{layer.strength * weight.low, layer.strength * weight.high};
      auto mixed = mix(current, next, t);
      if (absent) mixed = hull(mixed, current);
      current = mixed;
      (values ? scope.has_value : scope.has_mask) = true;
    }
    return scope;
  };
  const auto result = evaluate(evaluate, -1, {program.base, program.base});
  const auto value = program.mask_only ? Range{program.base, program.base} : result.value;
  const auto weight = weight_of(result);
  Range masked;
  if (!program.logarithmic) {
    masked = arithmetic(arithmetic(arithmetic(value, {program.neutral, program.neutral}, FieldBlendMode::subtract), weight,
        FieldBlendMode::multiply), {program.neutral, program.neutral}, FieldBlendMode::add);
  } else {
    masked = {kUnknown, -kUnknown};
    for (const double v : {value.low, value.high}) for (const double w : {weight.low, weight.high}) {
      const double m = masked_effect_field_value(target, v, w);
      masked = {std::min(masked.low, m), std::max(masked.high, m)};
    }
  }
  return {std::clamp(masked.low, target.minimum, target.maximum), std::clamp(masked.high, target.minimum, target.maximum)};
}

// Operand planes are one texture of 2W x (H x operands) texels (skia_field_pass_shader.cpp).
bool fits_planes(const Compiled& compiled, std::uint32_t width, std::uint32_t height) noexcept {
  return std::size_t(width) * 2 <= kMaximumPlaneEdge && std::size_t(height) * compiled.operand_layers.size() <= kMaximumPlaneEdge;
}

// Places the program for `target` over `bounds`: rasterizes its operands, samples each
// pass's iteration values and hashes its content.
void place(Compiled& compiled, const FieldStackSampler& sampler, const FieldStackSampler::PassAccess& access,
    const EffectFieldTarget& target, Rect bounds, std::pair<std::uint32_t, std::uint32_t> size, bool mask_only,
    std::uint32_t passes) {
  auto& program = *compiled.program;
  program.bounds = bounds; std::tie(program.width, program.height) = size;
  program.base = target.base; program.neutral = target.neutral;
  program.minimum = target.minimum; program.maximum = target.maximum;
  program.logarithmic = target.logarithmic_mask; program.mask_only = mask_only;
  program.passes = passes;
  raster_operands(compiled, sampler, access);
  for (std::uint32_t pass = 0; pass < passes; ++pass)
    for (const auto layer : compiled.iteration_layers) {
      const auto sample = access.iteration(layer, {pass, passes});
      const bool present = sample && std::isfinite(sample->scalar) && std::isfinite(sample->weight);
      program.iterations.push_back(present ? float(sample->scalar) : 0.f);
      program.iterations.push_back(present ? float(std::max(0.0, sample->weight)) : -1.f);
    }
  // Noise settings are compared by EvaluatedFieldPassProgram's operator==, not hashed.
  std::uint64_t content = std::hash<std::string>{}(program.structure);
  for (auto& input : compiled.parameters) {
    const auto& stack = *input.stack;
    place(input.compiled, stack, *stack.pass_access, input.target, bounds, size,
        !stack.has_values && !stack.has_vector_values, 1);
    content = mix_hash(content, input.compiled.program->content);
    if (input.slot != FieldParameterSlot::path_radius) continue;
    // The flood reaches the largest Radius this stack can give. The stack can then animate
    // freely, as uniforms over the same retained flood.
    auto& source = program.procedurals[input.procedural];
    auto reached = std::make_shared<EvaluatedPathFieldProgram>(*source.path);
    reached->radius = pass_range(input.compiled, 0, input.target).second;
    source.path = std::move(reached);
  }
  for (const auto& operand : program.operands) content = hash_floats(content, *operand);
  content = hash_floats(hash_floats(content, program.luts), program.iterations);
  for (const auto& layer : program.layers)
    for (const float value : {layer.strength, layer.low, layer.high, layer.input_low, layer.input_high})
      content = mix_hash(content, std::bit_cast<std::uint32_t>(value));
  for (const auto& source : program.procedurals)
    for (const double value : {source.size.x, source.size.y, source.owner_to_field.a, source.owner_to_field.b, source.owner_to_field.c,
                               source.owner_to_field.d, source.owner_to_field.tx, source.owner_to_field.ty, double(source.invert)})
      content = mix_hash(content, std::bit_cast<std::uint64_t>(value));
  for (const double value : {target.base, target.neutral, target.minimum, target.maximum, bounds.x, bounds.y, bounds.width, bounds.height})
    content = mix_hash(content, std::bit_cast<std::uint64_t>(value));
  program.content = content;
}

bool target_reads_iteration(const FieldStackSampler::PassAccess& access, std::string_view property) {
  if (access.nested_iteration) return true;
  for (std::size_t i = 0; i < access.layers.size(); ++i)
    if (i < access.iteration_sources.size() && access.iteration_sources[i] && access.layers[i].enabled &&
        field_assignment_affects(access.layers[i], property)) return true;
  return false;
}
} // namespace

void bind_fx_pass_fields(std::vector<EvaluatedEffect>& effects, EvaluatedEffect& effect,
    const FieldStackSampler& sampler, std::span<const EffectFieldTarget> targets,
    std::span<const FieldAssignment> layers, Rect bounds, EvaluationQuality quality,
    const std::function<FieldStackSampler(RepeatIteration)>& prepare_pass) {
  const auto* access = sampler.pass_access.get();
  if (!access || bounds.empty() || targets.size() != effect.parameter_maps.size()) return;
  auto occurrences = fx_occurrences(effects, effect.effect);
  std::erase_if(occurrences, [](const FxOccurrence& occurrence) { return occurrence.path == 0; });
  if (occurrences.empty()) return;
  const auto passes = occurrences.front().count;
  const bool mask_only = !sampler.has_values && !sampler.has_vector_values && !sampler.has_color_values &&
      sampler.history_sample_work == 0;
  const auto [width, height] = field_raster_size(sampler, bounds, quality);
  std::vector<EvaluatedEffect::ParameterMap> pass_maps;  // per target and pass index
  std::vector<bool> varies(targets.size());
  pass_maps.resize(targets.size() * passes);
  // Fallback maps rasterize once per pass index, shared by every occurrence of it.
  std::map<std::uint32_t, FieldStackSampler> fallback_samplers;
  std::size_t fallback_samples{};
  for (std::size_t i = 0; i < targets.size(); ++i) {
    const auto& target = targets[i];
    const auto& base = effect.parameter_maps[i];
    if (!target_reads_iteration(*access, target.property) || (mask_only && target.base == target.neutral)) continue;
    varies[i] = true;
    const bool exact_cpu = !access->separable || access->nested_iteration || reads_map_pixels(effect.type) ||
        sampler.has_color_values || (sampler.has_vector_values && field_vector_component(target.property));
    auto compiled = exact_cpu ? std::nullopt : compile(*access, target.property, sampler.procedurals);
    if (compiled && !fits_planes(*compiled, width, height)) compiled.reset();
    if (compiled && !compiled->iteration_layers.empty()) {
      place(*compiled, sampler, *access, target, bounds, {width, height}, mask_only, passes);
      std::shared_ptr<const Program> shared = compiled->program;
      for (std::uint32_t pass = 0; pass < passes; ++pass) {
        auto map = base;
        map.bounds = bounds; map.width = width; map.height = height;
        map.pixels.reset(); map.color_range.reset(); map.object_field.reset(); map.optical_flow.reset(); map.curvature.reset(); map.growth.reset();
        map.noise.reset();
        std::tie(map.minimum, map.maximum) = pass_range(*compiled, pass, target);
        map.pass_program = shared; map.pass = pass;
        pass_maps[i * passes + pass] = std::move(map);
      }
      continue;
    }
    // Exact CPU maps, one per pass index.
    fallback_samples += std::size_t(width) * height * passes;
    const auto fallback_quality = fallback_samples > kFallbackSampleBudget ? EvaluationQuality::interactive : quality;
    for (std::uint32_t pass = 0; pass < passes; ++pass) {
      auto found = fallback_samplers.find(pass);
      if (found == fallback_samplers.end()) found = fallback_samplers.emplace(pass, prepare_pass({pass, passes, false})).first;
      if (!found->second) continue;
      auto map = base;
      sample_effect_field_maps(found->second, {&target, 1}, layers, {&map, 1}, bounds, fallback_quality);
      pass_maps[i * passes + pass] = std::move(map);
    }
  }
  if (std::ranges::none_of(varies, std::identity{})) return;
  for (const auto& occurrence : occurrences) {
    auto& slot = pass_slot(effect, occurrence.path);
    slot.parameter_maps = effect.parameter_maps;
    slot.has_parameter_maps = true;
    for (std::size_t i = 0; i < targets.size(); ++i)
      if (varies[i] && occurrence.index < passes) slot.parameter_maps[i] = pass_maps[i * passes + occurrence.index];
  }
}

bool sample_field_program_map(const FieldStackSampler& sampler, const EffectFieldTarget& target,
    EvaluatedEffect::ParameterMap& map, Rect bounds, EvaluationQuality quality, bool include_single_shape, bool path_sources) {
  const auto* access = sampler.pass_access.get();
  if (!access || bounds.empty() || sampler.history_sample_work || sampler.has_color_values ||
      sampler.procedurals.size() != access->layers.size()) return false;
  auto vector = sampler.has_vector_values ? field_vector_component(target.property) : std::nullopt;
  auto compiled = compile(*access, target.property, sampler.procedurals, vector ? int(target.property == vector->y) : -1, path_sources);
  // Without a procedural source the GPU program would only move the layer math: the CPU map costs the same.
  // A lone shape source keeps its CPU map; Noise reaches here when its single-layer path declined.
  if (!compiled || compiled->program->procedurals.empty() || !compiled->iteration_layers.empty() ||
      (!compiled->operand_layers.empty() && !access->separable)) return false;
  if (!include_single_shape && compiled->program->layers.size() == 1 && std::ranges::none_of(compiled->program->procedurals,
          [](const Program::Procedural& source) {
            return source.kind == FieldKind::noise || source.kind == FieldKind::path || !source.parameters.empty();
          })) return false;
  auto size = field_raster_size(sampler, bounds, quality);
  if(include_single_shape) {size.first=std::min(size.first,512u);size.second=std::min(size.second,512u);}
  if (!fits_planes(*compiled, size.first, size.second)) return false;
  const bool mask_only = !sampler.has_values && !sampler.has_vector_values;
  place(*compiled, sampler, *access, target, bounds, size, mask_only, 1);
  map.bounds = bounds; std::tie(map.width, map.height) = size;
  map.pixels.reset();
  const auto [minimum, maximum] = pass_range(*compiled, 0, target);
  // FX surfaces are sized from the stack's support range: never report a wider one.
  map.minimum = std::clamp(minimum, map.support_minimum, map.support_maximum);
  map.maximum = std::clamp(maximum, map.support_minimum, map.support_maximum);
  map.pass_program = std::move(compiled->program); map.pass = 0;
  return true;
}
} // namespace vecto::core
