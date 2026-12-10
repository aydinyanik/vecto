  static void apply(const FieldAssignment& layer, FieldLayerResult& result,
      std::optional<FieldSourceSample> sampled, const FieldLayerResult& child, std::optional<double> echo,
      std::optional<std::pair<double, double>> range = {}) noexcept {
    const bool values = layer.mode == FieldLayerMode::value;
    if (values && layer.kind == FieldLayerKind::source && layer.value_type != FieldValueType::scalar && !range) return;
    const double low = range ? range->first : layer.low, high = range ? range->second : layer.high;
    double& current = values ? result.value : result.mask;
    double next = current;
    if (layer.kind == FieldLayerKind::group) {
      if (values) {
        if (!child.has_value) return;
        next = current + child.mask_weight() * (child.value - current);
      } else {
        if (!child.has_mask && !child.has_value) return;
        next = operation(current, child.has_value ? child.weighted() : child.mask, layer.blend_mode);
        result.unbounded_mask |= child.unbounded_mask && layer.strength != 0;
      }
    } else if (layer.kind == FieldLayerKind::source) {
      if (!sampled) return;
      next = operation(current, values ? low + (high - low) * sampled->scalar : sampled->scalar, layer.blend_mode);
    } else if (layer.kind == FieldLayerKind::math) next = operation(current, high, layer.blend_mode);
    else if (layer.kind == FieldLayerKind::remap) next = evaluate_spline_profile(layer.remap, current).value_or(current);
    else if (layer.kind == FieldLayerKind::rescale) {
      const double extent = layer.input_high - layer.input_low;
      if (std::abs(extent) > 1e-12) next = low + (current - layer.input_low) / extent * (high - low);
    } else if (layer.kind == FieldLayerKind::clamp)
      next = std::clamp(current, std::min(low, high), std::max(low, high));
    else if (layer.kind == FieldLayerKind::invert) next = 1.0 - current;
    else if (layer.kind == FieldLayerKind::echo) {
      if (!echo) return;
      next = *echo;
      if (!values && layer.strength != 0 && layer.echo_response != FieldEchoResponse::trail) result.unbounded_mask = true;
    }
    const double weight = values && sampled && layer.kind == FieldLayerKind::source ? sampled->weight : 1.0;
    const double mixed = current + layer.strength * weight * (next - current);
    if (std::isfinite(mixed)) current = mixed;
    (values ? result.has_value : result.has_mask) = true;
  }

  using History = std::array<FieldLayerResult, kMaxFieldHistoryFrames + 1>;
#include "vecto/core/field_layer_echo.inc"
  // Time runs across columns; each layer consumes only the prefix above it.
  // This dynamic program avoids recursive resampling/exponential work for
  // multiple Echo layers. Each nested group has a bounded stack-local row.
  template <typename Source>
  static void history_scope(std::span<const FieldLayerProgram> history, const HistoryPlan& plan, std::size_t parent,
      History& result, Source& source, std::string_view target, unsigned depth) {
    if (depth > 16) return;
    for (const auto i : history.front().children_[parent]) {
      const auto kind = history.front().layers_[i].kind;
      if (kind == FieldLayerKind::group) {
        auto& child = history_row<History>(depth + 1);
        for (std::size_t age = 0; age < history.size(); ++age)
          child[age] = {history[age].layers_[i].mode == FieldLayerMode::value ? result[age].value : 0.0};
        history_scope(history, plan, i, child, source, target, depth + 1);
        for (std::size_t age = 0; age < plan.outputs[i]; ++age) {
          const auto& layer = history[age].layers_[i];
          if (layer.enabled && (target.empty() || field_assignment_affects(layer, target)))
            apply(layer, result[age], {}, child[age], {});
        }
      } else if (kind == FieldLayerKind::echo) {
        history_echo(history, plan, i, result, target);
      } else {
        for (std::size_t age = 0; age < plan.outputs[i]; ++age) {
          const auto& layer = history[age].layers_[i];
          if (!layer.enabled || (!target.empty() && !field_assignment_affects(layer, target))) continue;
          apply(layer, result[age], kind == FieldLayerKind::source ? std::optional<FieldSourceSample>{source(age, i)} : std::nullopt, {}, {});
        }
      }
    }
  }
