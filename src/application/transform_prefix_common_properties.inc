  for (const auto& owner : editor_.session_.selection.ordered) {
    const auto* t = editor_.session_.document.transform_of(owner);
    if (!t) continue;
    for (std::size_t index = 0; index < t->prefixes.size(); ++index) {
      const auto& prefix = t->prefixes[index];
      for (auto channel : kTransformPrefixChannels) {
        const auto property = transform_prefix_property(prefix.id, channel);
        if (!accepts_property(property)) continue;
        if (std::ranges::any_of(result, [&](const auto& d) { return d.id == property; })) continue;
        const auto label = "Released Transform " + std::to_string(index + 1) + " " + std::string(channel);
        if (!needle.empty() && !matches(property) && !matches(label)) continue;
        const auto eligible = editor_.eligible_targets(property, editor_.session_.selection.ordered, &frame_document);
        PropertyDescriptor descriptor{property, label, PropertyType::number, eligible.size(), editor_.session_.selection.ordered.size()};
        descriptor.animatable = true;
        std::optional<double> first;
        for (const auto& id : eligible) {
          const auto value = animation_base_value(frame_document, id, property);
          if (!value) continue;
          const auto number = std::get<double>(*value);
          if (!first) first = number;
          else descriptor.mixed |= *first != number;
          descriptor.keyed += editor_.session_.document.find_container_animation_track(id, property) != nullptr;
        }
        if (first && !descriptor.mixed) descriptor.common_value = *first;
        result.push_back(std::move(descriptor));
      }
    }
  }
