  for (const auto& owner : editor_.session_.selection.ordered) for (const auto& property : layout_properties(frame_document, owner)) {
    const auto& key = property.info.property;
    if (!accepts_property(key) || (!needle.empty() && !matches(key) && !matches(property.info.label))) continue;
    if (std::ranges::any_of(result, [&](const auto& d) { return d.id == key; })) continue;
    const auto eligible = editor_.eligible_targets(key, editor_.session_.selection.ordered, &frame_document);
    const auto type = std::holds_alternative<bool>(property.value) ? PropertyType::boolean :
        std::holds_alternative<std::string>(property.value) ? PropertyType::string : PropertyType::number;
    PropertyDescriptor descriptor{key, std::string(property.info.label), type, eligible.size(), editor_.session_.selection.ordered.size()};
    descriptor.animatable = true;
    std::optional<PropertyValue> first;
    for (const auto& id : eligible) {
      const auto value = layout_animation_base(frame_document, id, key);
      if (!value) continue;
      PropertyValue converted;
      if (const auto* number = std::get_if<double>(&*value)) converted = *number;
      else if (const auto* integer = std::get_if<std::int64_t>(&*value)) converted = static_cast<double>(*integer);
      else if (const auto* flag = std::get_if<bool>(&*value)) converted = *flag;
      else converted = std::get<std::string>(*value);
      if (!first) first = converted; else descriptor.mixed |= *first != converted;
      descriptor.keyed += editor_.session_.document.find_container_animation_track(id, key) != nullptr;
    }
    if (!descriptor.mixed) descriptor.common_value = first;
    result.push_back(std::move(descriptor));
  }
