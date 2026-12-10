// Stable object/definition-owned appearance addresses. Aliases are UI conveniences only.
template <class D> [[nodiscard]] match_const_t<D, AppearanceEntry>* animation_color_entry_in(D& doc, const Uuid& owner,
                                             std::string_view property) noexcept {
  auto* entries = appearance_entries_in(doc, appearance_property_target(doc, owner, property));
  if (!entries) return nullptr;
  const bool fill = property == kBaseFillColor, stroke = property == kBaseStrokeColor;
  constexpr std::string_view prefix = "appearance.entry.";
  if (!fill && !stroke && !(property.starts_with(prefix) && property.ends_with(".color")))
    return nullptr;
  const auto id = fill || stroke ? std::string_view{} : property.substr(prefix.size(),
      property.size() - prefix.size() - std::string_view(".color").size());
  for (auto& entry : *entries)
    if ((fill && entry.kind == AppearanceEntryKind::fill) ||
        (stroke && entry.kind == AppearanceEntryKind::stroke) || (!id.empty() && entry.id.text() == id))
      return &entry;
  return nullptr;
}
[[nodiscard]] inline const AppearanceEntry* animation_color_entry(const Document& doc, const Uuid& owner,
                                             std::string_view property) noexcept { return animation_color_entry_in(doc, owner, property); }
[[nodiscard]] inline AppearanceEntry* mutable_animation_color_entry(Document& doc, const Uuid& owner,
                                             std::string_view property) noexcept { return animation_color_entry_in(doc, owner, property); }

bool animation_color_alias_matches(const AppearanceEntry* alias, std::string_view property,
    std::optional<ColorComponentAddress> requested) noexcept {
  const auto component = parse_color_component_property(property);
  if (requested.has_value() != component.has_value() ||
      (requested && requested->component != component->component)) return false;
  if (component) property = component->color_property;
  constexpr std::string_view prefix = "appearance.entry.";
  return alias && property.starts_with(prefix) && property.ends_with(".color") &&
      property.substr(prefix.size(), property.size()-prefix.size()-6) == alias->id.text();
}

std::string canonical_color_animation_property(const Document& doc, const Uuid& owner, std::string property) {
  const auto component = parse_color_component_property(property);
  const auto color = component ? component->color_property : std::string_view{property};
  if (color == kBaseFillColor || color == kBaseStrokeColor)
    if (const auto* entry = animation_color_entry(doc, owner, color)) {
      const auto canonical = appearance_color_animation_property(entry->id);
      return component ? color_component_animation_property(canonical, component->component) : canonical;
    }
  return property;
}
