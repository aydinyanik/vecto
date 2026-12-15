#pragma once
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/field_echo.hpp"
#include "vecto/core/blend_color_interpolation.hpp"
#include "vecto/core/field_vector_targets.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <optional>
#include <limits>
#include <span>

namespace vecto::core {
// A source's scalar mask remains independent from its vector signal. `weight` scales a
// Value layer's contribution at this sample (1 everywhere for most sources; an Object
// Field fades its Values out with distance), so the layer blends from its incoming value.
struct FieldSourceSample {
  double scalar{};
  Point vector{};
  double weight{1.0};
  // A source that supplies the color itself (Data Source Field, 9.4): a color Value layer uses
  // it directly instead of mixing its two colors by the scalar.
  std::optional<Color> color{};
  FieldSourceSample(double value) : scalar(value), vector{value, value} {}
  FieldSourceSample(double value, Point channels, double contribution = 1.0)
      : scalar(value), vector(channels), weight(contribution) {}
};
[[nodiscard]] std::optional<double> evaluate_spline_profile(
    const std::vector<SplineProfilePoint>& profile, double position) noexcept;
struct FieldLayerResult final {
  double value{};
  double mask{1.0};
  bool has_value{};
  bool has_mask{};
  bool unbounded_mask{};
  [[nodiscard]] double mask_weight() const noexcept { return unbounded_mask ? mask : std::clamp(mask, 0.0, 1.0); }
  [[nodiscard]] double weighted() const noexcept { return value * mask_weight(); }
};

template <typename Value> struct TypedFieldLayerResult final {
  Value value{};
  double mask{1.0};
  bool has_value{}, has_mask{}, unbounded_mask{};
  double mask_y{1.0};
  bool has_mask_y{}, unbounded_mask_y{};
  [[nodiscard]] double mask_weight() const noexcept { return unbounded_mask ? mask : std::clamp(mask, 0.0, 1.0); }
  [[nodiscard]] double mask_weight_y() const noexcept { return unbounded_mask_y ? mask_y : std::clamp(mask_y, 0.0, 1.0); }
  [[nodiscard]] Point weighted() const noexcept requires std::is_same_v<Value, Point> {
    return {value.x * mask_weight(), value.y * mask_weight_y()};
  }
};

// One counter for every translation unit. A lambda in the member initializer would not
// be: MSVC names such lambdas per translation unit, giving each its own static counter.
[[nodiscard]] inline std::uint64_t next_field_layer_program_id() noexcept {
  static std::atomic<std::uint64_t> counter{1};
  return counter++;
}

// Compiled once per evaluation snapshot. Sampling traverses each eligible layer
// once, with bounded nesting and no geometry readback. Per-thread scratch and
// target address resolution may allocate and propagate failures.
class FieldLayerProgram final {
 public:
  struct HistoryPlan {
    std::vector<std::size_t> outputs, inputs;
    std::vector<bool> uniform_echo;
  };
  FieldLayerProgram() : children_(1) {}
  explicit FieldLayerProgram(std::vector<FieldAssignment> layers) : layers_(std::move(layers)), children_(layers_.size() + 1), echoes_(layers_.size()) {
    for (std::size_t i = 0; i < layers_.size(); ++i) {
      const auto parent = layers_[i].parent_id
          ? std::ranges::find(layers_, *layers_[i].parent_id, &FieldAssignment::id) : layers_.end();
      children_[parent == layers_.end() ? layers_.size() : std::size_t(parent - layers_.begin())].push_back(i);
      if (layers_[i].kind == FieldLayerKind::echo) echoes_[i] = field_echo_coefficients(layers_[i]);
      if (layers_[i].mode == FieldLayerMode::value && layers_[i].kind == FieldLayerKind::source)
        value_types_[static_cast<std::size_t>(layers_[i].value_type)] = true;
      // Text values replace a Text target's running value (text_field_sampling.hpp); numeric
      // stacks skip them.
      if (layers_[i].value_type == FieldValueType::text && layers_[i].kind == FieldLayerKind::source)
        layers_[i].enabled = false;
    }
  }
  [[nodiscard]] const std::vector<FieldAssignment>& layers() const noexcept { return layers_; }
  [[nodiscard]] bool has_values() const noexcept {
    return std::ranges::any_of(layers_, [](const auto& layer) { return layer.mode == FieldLayerMode::value; });
  }
  [[nodiscard]] bool has_type(FieldValueType type) const noexcept {
    return value_types_[static_cast<std::size_t>(type)];
  }
  FieldLayerProgram component_projection(std::string_view property) const {
    auto layers = field_layers_for_target(layers_, property);
    if (auto vector = field_vector_component(property)) for (auto& layer : layers) {
      if (layer.mode != FieldLayerMode::value) continue;
      if (layer.value_type == FieldValueType::vector2) {
        const bool y = property == vector->y;
        layer.low = y ? layer.vector_low.y : layer.vector_low.x;
        layer.high = y ? layer.vector_high.y : layer.vector_high.x;
        layer.value_type = FieldValueType::scalar;
      }
      if (layer.kind == FieldLayerKind::invert) layer.enabled = false;
    }
    return FieldLayerProgram(std::move(layers));
  }
  [[nodiscard]] double maximum_value(double base) const noexcept {
    const auto range = bounds(layers_.size(), {base, base}, 0);
    return std::max(range.value.low, range.value.high);
  }
  [[nodiscard]] double minimum_value(double base) const noexcept {
    const auto range = bounds(layers_.size(), {base, base}, 0);
    return std::min(range.value.low, range.value.high);
  }
  [[nodiscard]] static std::pair<double, double> history_value_bounds(
      std::span<const FieldLayerProgram> history, double base) {
    return history_value_bounds(history, prepare_history(history), base);
  }
  [[nodiscard]] static std::pair<double, double> history_value_bounds(
      std::span<const FieldLayerProgram> history, const HistoryPlan& plan, double base) {
    if (history.empty() || history.size() > kMaxFieldHistoryFrames + 1) return {base, base};
    auto& ranges = history_row<HistoryBounds>(0);
    for (std::size_t age = 0; age < history.size(); ++age) ranges[age] = {{base, base}};
    history_bounds(history, plan, history.front().layers_.size(), ranges, 0);
    auto result = ranges[0].value;
    if (ranges[0].unbounded_mask) {
      // Field-aware attributes blend from neutral zero or one. Reserve support
      // for both so spring masks cannot clip effects or generated geometry.
      for (const double neutral : {0., 1.})
        result = hull(result, arithmetic({neutral, neutral}, arithmetic(ranges[0].mask,
            arithmetic(ranges[0].value, {neutral, neutral}, FieldBlendMode::subtract), FieldBlendMode::multiply), FieldBlendMode::add));
    }
    return {result.low, result.high};
  }
  template <typename Source>
  FieldLayerResult evaluate(double base, Source&& source, std::string_view target = {}) const {
    return scope(layers_.size(), base, source, target, 0);
  }
  // Which layers drive `target`, resolved once per thread, program and target rather than
  // at every sample: FX maps and member loops query the same target many times.
  struct TargetFlags final { bool any{}, typed{}, x{}, y{}; };
  [[nodiscard]] TargetFlags target_flags(std::size_t layer, std::string_view target) const {
    struct Entry final { std::uint64_t program{}; std::string target; std::vector<TargetFlags> flags; };
    thread_local std::array<Entry, 4> cache;
    thread_local std::size_t next{};
    for (const auto& entry : cache)
      if (entry.program == id_ && entry.target == target) return entry.flags[layer];
    // Publish only a complete entry so a failed allocation cannot poison a later hit.
    Entry pending;
    pending.target = target;
    pending.flags.resize(layers_.size());
    for (std::size_t i = 0; i < layers_.size(); ++i)
      pending.flags[i] = {field_assignment_affects(layers_[i], target), typed_affects(layers_[i], target),
                          typed_axis_affects(layers_[i], target, false), typed_axis_affects(layers_[i], target, true)};
    pending.program = id_;
    auto& entry = cache[next++ % cache.size()];
    entry = std::move(pending);
    // A caller may recursively sample another target and replace this cache slot.
    return entry.flags[layer];
  }
  template <typename Value, typename Source>
  TypedFieldLayerResult<Value> evaluate_typed(Value base, Source&& source, std::string_view target) const {
    return typed_scope(layers_.size(), base, source, target, 0);
  }
  template <typename Value, typename Source>
  static TypedFieldLayerResult<Value> evaluate_typed_history(std::span<const FieldLayerProgram> history,
      const HistoryPlan& plan, Value base, Source&& source, std::string_view target) {
    if (history.empty() || history.size() > kMaxFieldHistoryFrames + 1) return {base};
    auto& result = history_row<TypedHistory<Value>>(0);
    for (std::size_t age = 0; age < history.size(); ++age) result[age] = {base};
    typed_history_scope(history, plan, history.front().layers_.size(), result, source, target, 0);
    return result[0];
  }
  template <typename Source>
  static FieldLayerResult evaluate_history(std::span<const FieldLayerProgram> history,
      double base, Source&& source, std::string_view target = {}) {
    return evaluate_history(history, prepare_history(history), base, source, target);
  }
  template <typename Source>
  static FieldLayerResult evaluate_history(std::span<const FieldLayerProgram> history,
      const HistoryPlan& plan, double base, Source&& source, std::string_view target = {}) {
    if (history.empty() || history.size() > kMaxFieldHistoryFrames + 1) return {base};
    auto& result = history_row<History>(0);
    for (std::size_t age = 0; age < history.size(); ++age) result[age] = {base};
    history_scope(history, plan, history.front().layers_.size(), result, source, target, 0);
    return result[0];
  }
  [[nodiscard]] static HistoryPlan prepare_history(std::span<const FieldLayerProgram> history) {
    HistoryPlan plan;
    if (history.empty()) return plan;
    const auto size = history.front().layers_.size();
    plan.outputs.resize(size); plan.inputs.resize(size);
    std::vector<std::size_t> support(size);
    for (const auto& frame : history) for (std::size_t i = 0; i < size; ++i)
      support[i] = std::max(support[i], frame.echoes_[i].history_frames());
    history.front().history_requirements(plan, support, size, 1, history.size());
    plan.uniform_echo.resize(size,true);
    for (std::size_t i=0;i<size;++i) {
      const auto& first=history.front().echoes_[i];
      const auto mode=history.front().layers_[i].mode;
      for (std::size_t age=1;age<plan.inputs[i];++age) {
        const auto& c=history[age].echoes_[i];
        if (c.trail_frames!=first.trail_frames || c.power!=first.power || history[age].layers_[i].mode!=mode) {
          plan.uniform_echo[i]=false; break;
        }
      }
    }
    return plan;
  }
 private:
  // Reusable per-thread scratch, allocated only for nesting depths actually
  // visited. No point samples survive a call; this is not a playback cache.
  template <typename Row> static Row& history_row(unsigned depth) {
    static thread_local std::array<std::unique_ptr<Row>, 19> rows;
    if (!rows[depth]) rows[depth] = std::make_unique<Row>();
    return *rows[depth];
  }
  std::size_t history_requirements(HistoryPlan& plan, const std::vector<std::size_t>& support,
      std::size_t parent, std::size_t wanted, std::size_t available) const {
    for (auto it = children_[parent].rbegin(); it != children_[parent].rend(); ++it) {
      const auto i = *it;
      plan.outputs[i] = wanted;
      if (layers_[i].kind == FieldLayerKind::group)
        wanted = history_requirements(plan, support, i, wanted, available);
      else wanted = std::min(available, wanted + (wanted == 1 && layers_[i].kind == FieldLayerKind::echo &&
          layers_[i].echo_response == FieldEchoResponse::trail ? echoes_[i].trail_frames : support[i]));
      plan.inputs[i] = wanted;
    }
    return wanted;
  }
#include "vecto/core/field_layer_bounds.inc"
  static double operation(double current, double operand, FieldBlendMode mode) noexcept {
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
  template <typename Source>
  FieldLayerResult scope(std::size_t parent, double base, Source& source,
                         std::string_view target, unsigned depth) const {
    FieldLayerResult result{base};
    if (depth > 16) return result;
    for (const auto i : children_[parent]) {
      const auto& layer = layers_[i];
      if (!layer.enabled || (!target.empty() && !target_flags(i, target).any)) continue;
      const auto child = layer.kind == FieldLayerKind::group
          ? scope(i, layer.mode == FieldLayerMode::value ? result.value : 0.0, source, target, depth + 1) : FieldLayerResult{};
      apply(layer, result, layer.kind == FieldLayerKind::source ? std::optional<FieldSourceSample>{source(i)} : std::nullopt, child, {});
    }
    return result;
  }
#include "vecto/core/field_layer_history.inc"
#include "vecto/core/field_layer_typed.inc"
  std::vector<FieldAssignment> layers_;
  std::vector<std::vector<std::size_t>> children_;
  std::vector<FieldEchoCoefficients> echoes_;
  std::array<bool, 4> value_types_{};
  // Identifies this compiled content for target_flags; copies share it.
  std::uint64_t id_{next_field_layer_program_id()};
};
} // namespace vecto::core
