// Included by authored_properties.cpp: color targets. Each address resolves to one
// Color member for its owner kinds. Appearance colors name an entry by id or the
// first fill or stroke entry (the base aliases); their samples sync the legacy base
// entry and sort ramps. Particle color is a particle component. Color component
// addresses (<color address>.component.<name>) wrap any color address's binding
// (kColorComponentProperties).
template <auto Target, SampleFinalize Finalize = SampleFinalize::none>
constexpr AuthoredProperty color_property(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::color};
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* target = Target(document, binding, owner);
    if (!target) return std::nullopt;
    return *target;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* target = Target(document, binding, owner);
    if (!target) return false;
    *target = std::get<Color>(value);
    return true;
  };
  property.finalize = Finalize;
  return property;
}

template <class D>
auto* color_entries_of(D& document, const Uuid& owner, std::uint32_t hint = 0, const Uuid* entry = nullptr) noexcept {
  // A node's base appearance is indexed; style definitions are searched, and a
  // serialized record binds its definition's position (`hint`), checked first.
  // An entry the node's own list lacks may be one of its Rasterize nodes' fills.
  auto* entries = appearance_entries_in(document, AppearanceTarget{AppearanceOwnerKind::base, owner, {}});
  if (entry && (!entries || std::ranges::find(*entries, *entry, &AppearanceEntry::id) == entries->end()))
    if (const auto target = appearance_target_holding(document, owner, entry->text());
        target.kind == AppearanceOwnerKind::graph_node)
      if (auto* graph = appearance_entries_in(document, target)) return graph;
  if (entries) return entries;
  if constexpr (std::is_const_v<D>) {
    const auto& definitions = document.appearance.style_definitions();
    if (hint < definitions.size() && definitions[hint].id == owner) return &definitions[hint].entries;
  }
  return appearance_entries_in(document, {AppearanceOwnerKind::style_definition, owner});
}
template <AppearanceEntryKind Kind>
constexpr auto first_entry_color = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  auto* entries = color_entries_of(document, owner);
  using Pointer = decltype(&entries->front().color);
  if (!entries) return Pointer{};
  for (auto& entry : *entries)
    if (entry.kind == Kind) return &entry.color;
  return Pointer{};
};
// appearance.entry.<entry id>.color, any entry kind.
constexpr auto entry_color = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entries = color_entries_of(document, owner, binding.index, &binding.ids[0]);
  using Pointer = decltype(&entries->front().color);
  if (!entries) return Pointer{};
  for (auto& entry : *entries)
    if (entry.id == binding.ids[0]) return &entry.color;
  return Pointer{};
};
// appearance.entry.<stroke entry id>.stroke.brush_secondary_color.
constexpr auto brush_secondary_color = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entries = color_entries_of(document, owner, binding.index, &binding.ids[0]);
  using Pointer = decltype(&entries->front().brush_secondary_color);
  if (!entries) return Pointer{};
  for (auto& entry : *entries)
    if (entry.kind == AppearanceEntryKind::stroke && entry.id == binding.ids[0]) return &entry.brush_secondary_color;
  return Pointer{};
};
constexpr auto swatch_color = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  auto* swatch = find_in<SwatchIntent>(document, owner);
  return swatch && swatch->kind == SwatchKind::color ? &swatch->color : nullptr;
};
// Point Generators and Cloner modifiers share the clone color.
constexpr auto cloner_color = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  using Points = match_const_t<std::remove_reference_t<decltype(document)>, PointGenerationIntent>;
  Points* points = find_in<PointGeneratorIntent>(document, owner);
  if (!points)
    if (auto* generate = find_in<GenerateModifierIntent>(document, owner);
        generate && clones_child_sources(generate->kind)) points = generate;
  return points ? &points->cloner_color : nullptr;
};
template <class Intent>
constexpr auto display_color = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  auto* intent = find_in<Intent>(document, owner);
  return intent ? &intent->display_color : nullptr;
};
// Generate modifiers of every kind carry the three fills.
template <auto Fill>
constexpr auto generate_color = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  auto* generate = find_in<GenerateModifierIntent>(document, owner);
  return generate ? &(generate->*Fill).color : nullptr;
};

template <auto Member>
constexpr auto speed_lines_color = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  auto* generate = find_in<GenerateModifierIntent>(document, owner);
  return generate && generate->kind == GenerateModifierKind::speed_lines ? &(generate->speed_lines.lines.*Member) : nullptr;
};

constexpr AuthoredProperty kColorTargetProperties[]{
    as_alias(color_property<first_entry_color<AppearanceEntryKind::fill>, SampleFinalize::appearance>(kBaseFillColor)),
    as_alias(color_property<first_entry_color<AppearanceEntryKind::stroke>, SampleFinalize::appearance>(kBaseStrokeColor)),
    color_property<entry_color, SampleFinalize::appearance>("appearance.entry.*.color"),
    color_property<brush_secondary_color, SampleFinalize::appearance>("appearance.entry.*.stroke.brush_secondary_color"),
    color_property<swatch_color>(kSwatchColorProperty),
    color_property<cloner_color>("cloner.transform.color"),
    color_property<display_color<PointGeneratorIntent>>("point_generator.display_color"),
    color_property<display_color<PointCloudIntent>>("point_cloud.display_color"),
    color_property<generate_color<&GenerateModifierIntent::primary_fill>>(kGeneratePrimaryColor),
    color_property<generate_color<&GenerateModifierIntent::secondary_fill>>(kGenerateSecondaryColor),
    color_property<generate_color<&GenerateModifierIntent::tertiary_fill>>(kGenerateTertiaryColor),
    color_property<speed_lines_color<&SpeedLinesSettings::color>>("speed_lines.color"),
    color_property<speed_lines_color<&SpeedLinesSettings::paper_color>>("speed_lines.paper_color"),
    color_property<speed_lines_color<&SpeedLinesSettings::end_color>>("speed_lines.end_color"),
};

// OKLCH components of a wrapped color (PropertyBinding::color); context points at
// the ColorAnimationComponent. Alpha clamps to
// 0..1 and chroma to at least 0; keys outside them are rejected by
// valid_color_component_key. Sampled components apply grouped per owner and color
// (apply_color_component_samples); a single write converts the base color alone.
template <ColorAnimationComponent Component>
constexpr AuthoredProperty color_component_property() {
  AuthoredProperty property{color_component_name(Component)};
  property.context = &kColorAnimationComponents[static_cast<std::size_t>(Component)];
  if constexpr (Component == ColorAnimationComponent::alpha) {
    property.minimum = 0.0;
    property.maximum = 1.0;
  } else if constexpr (Component == ColorAnimationComponent::chroma) property.minimum = 0.0;
  property.clamp = true;
  property.pass = SamplePass::color_components;
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto value = bound_value(binding.wrapped(), document, owner);
    const auto* color = value ? std::get_if<Color>(&*value) : nullptr;
    if (!color) return std::nullopt;
    return color_component_value(*color, Component);
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    const auto color = binding.wrapped();
    const auto base = bound_value(color, document, owner);
    if (!base || !std::holds_alternative<Color>(*base)) return false;
    const AnimationValue result = color_with_component(std::get<Color>(*base), Component, std::get<double>(value));
    return color.property->accepts(result) && assign_bound(color, document, owner, result);
  };
  return property;
}

constexpr AuthoredProperty kColorComponentProperties[]{
    color_component_property<ColorAnimationComponent::lightness>(),
    color_component_property<ColorAnimationComponent::chroma>(),
    color_component_property<ColorAnimationComponent::hue>(),
    color_component_property<ColorAnimationComponent::alpha>(),
};
