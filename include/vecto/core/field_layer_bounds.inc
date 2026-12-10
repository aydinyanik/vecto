  // Conservative interval propagation reserves enough space for spatial Values.
  // It never samples a few locations and assumes they contain every extremum.
  struct Range { double low, high; };
  struct Ranges { Range value{}, mask{1,1}; bool values{}, masks{}, unbounded_mask{}; };
  static Range hull(Range a, Range b) { return {std::min(a.low,b.low),std::max(a.high,b.high)}; }
  static Range arithmetic(Range a, Range b, FieldBlendMode mode) {
    constexpr Range unknown{-1e100,1e100};
    if (mode == FieldBlendMode::divide) {
      const double low = std::min(b.low, b.high), high = std::max(b.low, b.high);
      if (low >= -1e-12 && high <= 1e-12) return a;
      if (low <= 1e-12 && high >= -1e-12) return unknown;
    }
    if (mode == FieldBlendMode::power) return unknown;
    if (mode == FieldBlendMode::difference)
      return {0, std::max(std::abs(a.low-b.high),std::abs(a.high-b.low))};
    Range result{1e100,-1e100};
    for (double x : {a.low,a.high}) for (double y : {b.low,b.high}) {
      const double n = operation(x,y,mode);
      result.low=std::min(result.low,n);result.high=std::max(result.high,n);
    }
    return result;
  }
  static void apply_bounds(const FieldAssignment& layer, Ranges& result, const Ranges& child,
                           std::optional<Range> echo = {}) noexcept {
      if (!layer.enabled || layer.strength == 0) return;
      const bool value=layer.mode==FieldLayerMode::value;
      if (value && layer.kind == FieldLayerKind::source && layer.value_type != FieldValueType::scalar) return;
      auto& current=value?result.value:result.mask;auto next=current;
      switch (layer.kind) {
        case FieldLayerKind::group: {
          if (value) {
            if (!child.values) return;
            next = child.unbounded_mask ? arithmetic(current, arithmetic(child.mask,
                arithmetic(child.value, current, FieldBlendMode::subtract), FieldBlendMode::multiply), FieldBlendMode::add)
                : hull(current, child.value);
          }
          else {
            if (!child.values&&!child.masks) return;
            next=arithmetic(current,child.values ? child.unbounded_mask
                ? arithmetic(child.value, child.mask, FieldBlendMode::multiply) : hull(child.value,{0,0}) : child.mask,layer.blend_mode);
            result.unbounded_mask |= child.unbounded_mask;
          }
          break;
        }
        case FieldLayerKind::source:
          next=arithmetic(current,value?Range{std::min(layer.low,layer.high),std::max(layer.low,layer.high)}:Range{0,1},layer.blend_mode);break;
        case FieldLayerKind::math:next=arithmetic(current,{layer.high,layer.high},layer.blend_mode);break;
        case FieldLayerKind::remap: {
          if (layer.remap.empty()) break;
          next={1e100,-1e100};
          for (const auto& point:layer.remap) for (const auto n:{point.value,point.value+point.in_handle.y,point.value+point.out_handle.y}) {
            next.low=std::min(next.low,n);next.high=std::max(next.high,n);
          }
          break;
        }
        case FieldLayerKind::rescale:
          if (std::abs(layer.input_high-layer.input_low)>1e-12) {
            const auto map=[&](double n){return layer.low+(n-layer.input_low)/(layer.input_high-layer.input_low)*(layer.high-layer.low);};
            const double a=map(current.low),b=map(current.high);next={std::min(a,b),std::max(a,b)};
          } break;
        case FieldLayerKind::clamp:next={std::clamp(current.low,std::min(layer.low,layer.high),std::max(layer.low,layer.high)),
            std::clamp(current.high,std::min(layer.low,layer.high),std::max(layer.low,layer.high))};break;
        case FieldLayerKind::invert:next={1-current.high,1-current.low};break;
        case FieldLayerKind::echo: {
          if (echo) next = *echo;
          if (!value && layer.echo_response != FieldEchoResponse::trail) result.unbounded_mask = true;
          break;
        }
      }
      current={std::lerp(current.low,next.low,layer.strength),std::lerp(current.high,next.high,layer.strength)};
      (value?result.values:result.masks)=true;
  }
  Ranges bounds(std::size_t parent, Range base, unsigned depth) const noexcept {
    Ranges result{base}; if (depth > 16) return result;
    for (const auto i : children_[parent]) {
      const auto& layer = layers_[i];
      const auto child = layer.kind == FieldLayerKind::group
          ? bounds(i, layer.mode == FieldLayerMode::value ? result.value : Range{0,0}, depth + 1) : Ranges{};
      apply_bounds(layer, result, child);
    }
    return result;
  }

  using HistoryBounds = std::array<Ranges, kMaxFieldHistoryFrames + 1>;
  static Range trail_bounds(const HistoryBounds& before, std::size_t age, std::size_t count,
      const FieldAssignment& layer, const FieldEchoCoefficients& c) noexcept {
    const auto value = [&](std::size_t at) { return layer.mode == FieldLayerMode::value ? before[at].value : before[at].mask; };
    auto result = value(age);
    for (std::size_t tap = 1; tap < c.trail_frames && age + tap < count; ++tap) {
      const auto input = value(age + tap);
      const double weight = field_trail_weight(c, tap);
      const Range faded{input.low * weight, input.high * weight};
      if (result.low >= 0 && faded.low >= 0) result = {std::max(result.low, faded.low), std::max(result.high, faded.high)};
      else if (result.high <= 0 && faded.high <= 0) result = {std::min(result.low, faded.low), std::min(result.high, faded.high)};
      else result = hull(result, faded);
    }
    return result;
  }
  static Range echo_bounds(std::span<const FieldLayerProgram> history, const HistoryBounds& before,
      std::size_t i, std::size_t age, std::size_t count) noexcept {
    Range result{0,0}; double x = 1, velocity = 0;
    for (std::size_t at = age; at < count; ++at) {
      const auto& layer = history[at].layers_[i];
      const auto& c = history[at].echoes_[i];
      const auto input = trail_bounds(before, at, count, layer, c);
      const bool reset = at + 1 == count || !c.spring_frames || layer.mode != history[at + 1].layers_[i].mode;
      const double weight = reset ? x : x * (1 - c.xx) - velocity * c.vx;
      const double low = weight * input.low, high = weight * input.high;
      result.low += std::min(low, high); result.high += std::max(low, high);
      if (reset) break;
      const double next_x = x * c.xx + velocity * c.vx;
      velocity = x * c.xv + velocity * c.vv; x = next_x;
    }
    // The reverse coefficient sum and forward state updates round differently.
    // Expand outwards so conservative support includes both evaluation orders.
    const double roundoff = 8 * (count - age) * std::numeric_limits<double>::epsilon() *
        (1 + std::max(std::abs(result.low), std::abs(result.high)));
    result.low -= roundoff; result.high += roundoff;
    return result;
  }
  static void history_bounds(std::span<const FieldLayerProgram> history, const HistoryPlan& plan, std::size_t parent,
                             HistoryBounds& result, unsigned depth) {
    if (depth > 16) return;
    for (const auto i : history.front().children_[parent]) {
      if (history.front().layers_[i].kind == FieldLayerKind::group) {
        auto& child = history_row<HistoryBounds>(depth + 1);
        for (std::size_t age = 0; age < history.size(); ++age)
          child[age] = {history[age].layers_[i].mode == FieldLayerMode::value ? result[age].value : Range{0,0}};
        history_bounds(history, plan, i, child, depth + 1);
        for (std::size_t age = 0; age < plan.outputs[i]; ++age) apply_bounds(history[age].layers_[i], result[age], child[age]);
      } else {
        auto& before = history_row<HistoryBounds>(18);
        bool unbounded = false;
        if (history.front().layers_[i].kind == FieldLayerKind::echo) {
          std::copy_n(result.begin(), plan.inputs[i], before.begin());
          for (std::size_t age = 0; age < plan.inputs[i]; ++age) unbounded |= before[age].unbounded_mask;
        }
        for (std::size_t age = 0; age < plan.outputs[i]; ++age) {
          const auto& layer = history[age].layers_[i];
          std::optional<Range> echo;
          if (layer.kind == FieldLayerKind::echo) {
            echo = echo_bounds(history, before, i, age, plan.inputs[i]);
            if (layer.enabled && layer.mode == FieldLayerMode::mask && layer.strength != 0) result[age].unbounded_mask |= unbounded;
          }
          apply_bounds(layer, result[age], {}, echo);
        }
      }
    }
  }
