// Whole-color tracks establish the input; independent scalar channels override
// it afterwards, regardless of track creation/order. Convert RGB only once per
// color, and preserve exact RGB/encoding for an alpha-only override.
bool valid_color_component_key(std::string_view property, const AnimationValue& value) noexcept {
  const auto address = parse_color_component_property(property);
  if (!address) return true;
  const auto* number = std::get_if<double>(&value);
  return number && valid_color_component_value(address->component, *number);
}

// Applies the bound color component samples (SamplePass::color_components) grouped
// per owner and color, after the ordinary samples.
void apply_color_component_samples(Document& document, const std::vector<AnimationSample>& samples) {
  struct Pending { Uuid owner; PropertyBinding color; Color original; OklchColor channels; bool rgb{}; };
  std::vector<Pending> pending;
  for (const auto& sample : samples) {
    if (!sample.binding || sample.binding.property->pass != SamplePass::color_components) continue;
    const auto* number = std::get_if<double>(&sample.value);
    if (!number || !std::isfinite(*number)) continue;
    const auto color = sample.binding.wrapped();
    auto item = std::ranges::find_if(pending, [&](const Pending& entry) {
      return entry.owner == sample.owner && entry.color.property == color.property &&
          entry.color.ids == color.ids && entry.color.index == color.index;
    });
    if (item == pending.end()) {
      const auto value = bound_value(color, document, sample.owner);
      if (!value || !std::holds_alternative<Color>(*value)) continue;
      const auto original = std::get<Color>(*value);
      pending.push_back({sample.owner, color, original, animation_oklch(original)});
      item = std::prev(pending.end());
    }
    const auto& property = *sample.binding.property;
    const auto component = *static_cast<const ColorAnimationComponent*>(property.context);
    color_component(item->channels, component) = std::clamp(*number, property.minimum, property.maximum);
    item->rgb |= component != ColorAnimationComponent::alpha;
  }
  for (const auto& item : pending) {
    AnimationValue color = item.rgb ? color_in_space(animation_rgb(item.channels), item.original.space) : item.original;
    std::get<Color>(color).alpha = item.channels.alpha;
    if (item.color.property->accepts(color)) (void)assign_bound(item.color, document, item.owner, color);
  }
}
