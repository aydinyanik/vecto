  // Typed values share the compiled tree, scalar mask algebra and history plan.
  // Normalized sources acquire units only at the explicitly selected output range.
  static Point mix_value(Point a, Point b, double t) noexcept {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
  }
  static Color mix_value(Color a, Color b, double t) noexcept {
    if (t == 0) return a;
    if (t == 1) return b;
    return BlendColorInterpolator(a, b, BlendColorSpace::oklch).sample(t);
  }
  static bool typed_affects(const FieldAssignment& layer, std::string_view target) {
    if (field_assignment_affects(layer, target)) return true;
    auto vector = field_vector_target(target);
    return vector && (field_assignment_affects(layer, vector->x) || field_assignment_affects(layer, vector->y));
  }
  static bool typed_axis_affects(const FieldAssignment& layer, std::string_view target, bool y) {
    if (field_assignment_affects(layer, target)) return true;
    auto vector = field_vector_target(target);
    return vector && field_assignment_affects(layer, y ? vector->y : vector->x);
  }
  static std::string typed_axis_target(std::string_view target, bool y) {
    if (auto vector = field_vector_target(target)) return std::string(y ? vector->y : vector->x);
    return std::string(target);
  }
  static std::optional<double> scalar_source(std::optional<FieldSourceSample> source) noexcept {
    return source ? std::optional{source->scalar} : std::nullopt;
  }
  template <typename Value>
  static void typed_group_mask(TypedFieldLayerResult<Value>& child, const FieldLayerResult& scalar, bool y) noexcept {
    (y ? child.mask_y : child.mask) = scalar.has_value ? scalar.weighted() : scalar.mask;
    (y ? child.has_mask_y : child.has_mask) = scalar.has_value || scalar.has_mask;
    (y ? child.unbounded_mask_y : child.unbounded_mask) = scalar.unbounded_mask;
  }
  template <typename Value>
  static void typed_apply(const FieldAssignment& layer, TypedFieldLayerResult<Value>& result,
      std::optional<FieldSourceSample> sampled, const TypedFieldLayerResult<Value>& child,
      std::string_view target, const TargetFlags* flags = nullptr) {
    const auto axis = [&](bool y) { return flags ? (y ? flags->y : flags->x) : typed_axis_affects(layer, target, y); };
    if (layer.mode == FieldLayerMode::mask) {
      for (bool y : {false, true}) {
        if constexpr (std::is_same_v<Value, Color>) { if (y) break; }
        if (!axis(y)) continue;
        auto& current = y ? result.mask_y : result.mask;
        auto& has = y ? result.has_mask_y : result.has_mask;
        auto& unbounded = y ? result.unbounded_mask_y : result.unbounded_mask;
        FieldLayerResult mask{0, current, false, has, unbounded};
        // There is deliberately no implicit Vector/Color -> Mask conversion.
        apply(layer, mask, scalar_source(sampled), {0, y ? child.mask_y : child.mask, false,
            y ? child.has_mask_y : child.has_mask, y ? child.unbounded_mask_y : child.unbounded_mask}, {});
        current = mask.mask; has = mask.has_mask; unbounded = mask.unbounded_mask;
      }
      return;
    }
    if (layer.kind == FieldLayerKind::group) {
      if (child.has_value) {
        if constexpr (std::is_same_v<Value, Point>) {
          if (axis(false))
            result.value.x += layer.strength * child.mask_weight() * (child.value.x - result.value.x);
          if (axis(true))
            result.value.y += layer.strength * child.mask_weight_y() * (child.value.y - result.value.y);
        } else result.value = mix_value(result.value, child.value, layer.strength * child.mask_weight());
        result.has_value = true;
      }
      return;
    }
    if constexpr (std::is_same_v<Value, Color>) {
      if (layer.kind != FieldLayerKind::source || layer.value_type != FieldValueType::color || !sampled ||
          (layer.blend_mode != FieldBlendMode::replace && layer.blend_mode != FieldBlendMode::average)) return;
      const auto value = sampled->color ? *sampled->color : mix_value(layer.color_low, layer.color_high, sampled->scalar);
      result.value = mix_value(result.value, value,
          layer.strength * (layer.blend_mode == FieldBlendMode::average ? .5 : 1));
      result.has_value = true;
    } else {
      if (layer.value_type == FieldValueType::color || layer.kind == FieldLayerKind::echo ||
          layer.kind == FieldLayerKind::invert) return;
      // Vector operations are component-wise. Scalar Value layers still address
      // the existing individual channels, in the same order as compound layers.
      for (bool y : {false, true}) {
        if (!axis(y)) continue;
        std::optional<std::pair<double, double>> range;
        if (layer.value_type == FieldValueType::vector2) {
          range = {y ? layer.vector_low.y : layer.vector_low.x, y ? layer.vector_high.y : layer.vector_high.x};
        }
        FieldLayerResult value{y ? result.value.y : result.value.x};
        const auto channel = sampled ? std::optional{FieldSourceSample{range ? (y ? sampled->vector.y : sampled->vector.x) : sampled->scalar,
            {}, sampled->weight}} : std::nullopt;
        apply(layer, value, channel, {}, {}, range);
        (y ? result.value.y : result.value.x) = value.value;
        result.has_value |= value.has_value;
      }
    }
  }
  template <typename Value, typename Source>
  TypedFieldLayerResult<Value> typed_scope(std::size_t parent, Value base, Source& source,
      std::string_view target, unsigned depth) const {
    TypedFieldLayerResult<Value> result{base};
    if (depth > 16) return result;
    for (const auto i : children_[parent]) {
      const auto& layer = layers_[i];
      const auto& flags = target_flags(i, target);
      if (!layer.enabled || !flags.typed) continue;
      TypedFieldLayerResult<Value> child;
      if (layer.kind == FieldLayerKind::group) {
        if (layer.mode == FieldLayerMode::value) child = typed_scope(i, result.value, source, target, depth + 1);
        else for (bool y : {false, true}) {
          if constexpr (std::is_same_v<Value, Color>) { if (y) break; }
          auto mask_source = [&](std::size_t layer) { return scalar_source(source(layer)); };
          typed_group_mask(child, scope(i, 0, mask_source, typed_axis_target(target, y), depth + 1), y);
        }
      }
      typed_apply(layer, result, layer.kind == FieldLayerKind::source ? std::optional<FieldSourceSample>{source(i)} : std::nullopt,
          child, target, &flags);
    }
    return result;
  }
  template <typename Value> using TypedHistory = std::array<TypedFieldLayerResult<Value>, kMaxFieldHistoryFrames + 1>;
#include "vecto/core/field_layer_typed_history.inc"
