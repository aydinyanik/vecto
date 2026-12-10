  template <typename Value>
  static void typed_history_echo(std::span<const FieldLayerProgram> history, const HistoryPlan& plan,
      std::size_t i, TypedHistory<Value>& result, std::string_view target) {
    const auto count = plan.inputs[i];
    auto& before = history_row<TypedHistory<Value>>(18);
    std::copy_n(result.begin(), count, before.begin());
    // Mask Echo retains the scalar algorithm, including the component target aliases.
    for (bool y : {false, true}) {
      if constexpr (std::is_same_v<Value, Color>) { if (y) break; }
      auto& masks = history_row<History>(17);
      for (std::size_t age = 0; age < count; ++age)
        masks[age] = {0, y ? before[age].mask_y : before[age].mask, false,
            y ? before[age].has_mask_y : before[age].has_mask,
            y ? before[age].unbounded_mask_y : before[age].unbounded_mask};
      // Passing no target lets the compiled history retain whole/component aliases;
      // eligibility is applied when copying the outputs back.
      history_echo(history, plan, i, masks, {});
      for (std::size_t age = 0; age < plan.outputs[i]; ++age) {
        const auto& layer = history[age].layers_[i];
        if (layer.mode != FieldLayerMode::mask || !layer.enabled || !typed_axis_affects(layer, target, y)) continue;
        (y ? result[age].mask_y : result[age].mask) = masks[age].mask;
        (y ? result[age].has_mask_y : result[age].has_mask) = masks[age].has_mask;
        (y ? result[age].unbounded_mask_y : result[age].unbounded_mask) = masks[age].unbounded_mask;
      }
    }
    if constexpr (std::is_same_v<Value, Point>) {
      Point position{}, velocity{};
      auto& lines = history_row<TrailLines>(0);
      std::size_t head{}, end{};
      auto previous_mode = history[count - 1].layers_[i].mode;
      for (std::size_t time = 0; time < count; ++time) {
        const auto age = count - 1 - time;
        const auto& layer = history[age].layers_[i];
        const auto& coefficients = history[age].echoes_[i];
        Point input = before[age].value;
        double strongest = std::hypot(input.x, input.y);
        // A Trail retains an entire vector, never unrelated historical maxima.
        // Share the scalar amortized O(history) envelope for constant timing.
        // Animated timing uses the same bounded fallback (at most 120 taps).
        if (coefficients.trail_frames && plan.uniform_echo[i]) {
          const auto& peak = trail_peak(strongest, time, age, coefficients, lines, head, end);
          const auto raw = before[peak.age].value;
          const double weight = field_trail_weight(coefficients, peak.age - age);
          if (std::hypot(raw.x, raw.y) * weight > strongest) input = {raw.x * weight, raw.y * weight};
        } else for (std::size_t tap = 1; tap < coefficients.trail_frames && age + tap < count; ++tap) {
            const auto raw = before[age + tap].value;
            const double weight = field_trail_weight(coefficients, tap);
            const double magnitude = std::hypot(raw.x, raw.y) * weight;
            if (magnitude > strongest) { strongest = magnitude; input = {raw.x * weight, raw.y * weight}; }
          }
        if (!time || previous_mode != layer.mode || !coefficients.spring_frames) { position = input; velocity = {}; }
        else {
          const Point offset{position.x - input.x, position.y - input.y};
          position = {input.x + coefficients.xx * offset.x + coefficients.xv * velocity.x,
                      input.y + coefficients.xx * offset.y + coefficients.xv * velocity.y};
          velocity = {coefficients.vx * offset.x + coefficients.vv * velocity.x,
                      coefficients.vx * offset.y + coefficients.vv * velocity.y};
        }
        previous_mode = layer.mode;
        if (age >= plan.outputs[i] || !layer.enabled || layer.mode != FieldLayerMode::value || !typed_affects(layer, target)) continue;
        const auto mixed = mix_value(result[age].value, position, layer.strength);
        if (!std::isfinite(mixed.x) || !std::isfinite(mixed.y)) continue;
        if (typed_axis_affects(layer, target, false)) result[age].value.x = mixed.x;
        if (typed_axis_affects(layer, target, true)) result[age].value.y = mixed.y;
        result[age].has_value = true;
      }
    }
  }
  template <typename Value, typename Source>
  static void typed_history_scope(std::span<const FieldLayerProgram> history, const HistoryPlan& plan,
      std::size_t parent, TypedHistory<Value>& result, Source& source, std::string_view target, unsigned depth) {
    if (depth > 16) return;
    for (const auto i : history.front().children_[parent]) {
      const auto kind = history.front().layers_[i].kind;
      if (kind == FieldLayerKind::group) {
        auto& child = history_row<TypedHistory<Value>>(depth + 1);
        for (std::size_t age = 0; age < history.size(); ++age) child[age] = {result[age].value};
        typed_history_scope(history, plan, i, child, source, target, depth + 1);
        if (std::ranges::any_of(history, [i](const auto& program) { return program.layers_[i].mode == FieldLayerMode::mask; })) {
          for (bool y : {false, true}) {
            if constexpr (std::is_same_v<Value, Color>) { if (y) break; }
            auto& masks = history_row<History>(depth + 1);
            std::fill_n(masks.begin(), history.size(), FieldLayerResult{});
            auto mask_source = [&](std::size_t age, std::size_t layer) { return scalar_source(source(age, layer)); };
            history_scope(history, plan, i, masks, mask_source, typed_axis_target(target, y), depth + 1);
            for (std::size_t age = 0; age < history.size(); ++age)
              if (history[age].layers_[i].mode == FieldLayerMode::mask) typed_group_mask(child[age], masks[age], y);
          }
        }
        for (std::size_t age = 0; age < plan.outputs[i]; ++age) {
          const auto& layer = history[age].layers_[i];
          if (layer.enabled && typed_affects(layer, target)) typed_apply(layer, result[age], {}, child[age], target);
        }
      } else if (kind == FieldLayerKind::echo) typed_history_echo(history, plan, i, result, target);
      else for (std::size_t age = 0; age < plan.outputs[i]; ++age) {
        const auto& layer = history[age].layers_[i];
        if (!layer.enabled || !typed_affects(layer, target)) continue;
        typed_apply(layer, result[age], kind == FieldLayerKind::source ? std::optional<FieldSourceSample>{source(age, i)} : std::nullopt, {}, target);
      }
    }
  }
