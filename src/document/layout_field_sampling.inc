struct LayoutFields {
  // Reference transforms, anchors and the Fields' own transforms are solved on a copy bound without
  // Layout Fields: a Field may live beneath its consumer without sampling its own redistribution.
  // The samplers keep pointers into the copy.
  std::unique_ptr<Document> references;
  std::unique_ptr<LayoutEvaluationScope> unfielded;
  FieldStackSampler sampler;
  LayoutResult reference;
  Uuid owner;
  LayoutFields(const Document& doc, const Uuid& id) : owner(id) {
    const auto* group = doc.find_group(id);
    const auto* binding = bound_layout_evaluation(doc);
    if ((binding && !binding->layout_fields) || !group || group->layout_fields.empty() || !group->enabled) return;
    references = std::make_unique<Document>(doc);
    auto fields = binding ? binding->fields : EvalContext{};
    if (fields.sampled == &doc) fields.sampled = references.get();
    unfielded = std::make_unique<LayoutEvaluationScope>(*references, fields, false);
    reference = evaluate_layout(*references, id);
    const auto world = references->world_matrix(id);
    const auto inv = world ? inverse(*world) : std::nullopt;
    if (inv) sampler = prepare_field_stack_sampler(fields, *references, *inv, group->layout_fields);
  }
  double sample(double base, const LayoutChannelInfo& info, Point point,
                std::size_t index, std::size_t count, const Uuid& target, const FieldStackSampler* typed = nullptr) const {
    const auto value = (typed ? *typed : sampler).evaluate(base, point, static_cast<std::uint32_t>(index),
        {nullptr, 0, &target}, {static_cast<std::uint32_t>(index), static_cast<std::uint32_t>(count)}, info.property).weighted();
    return std::isfinite(value) ? std::clamp(value, info.minimum, info.maximum) : base;
  }
  void settings(LayoutSettings& settings) const {
    if (!sampler) return;
    const auto& frame = reference.frame;
    auto typed = sampler;
    visit_layout_settings(settings, "layout.", [&](const auto& info, const auto& value) {
      if constexpr (std::is_same_v<std::decay_t<decltype(value)>, double>) typed.bind_vector_component(info.property, value);
    });
    visit_layout_settings(settings, "layout.", [&](const auto& info, auto& value) {
      if constexpr (std::is_same_v<std::decay_t<decltype(value)>, double>)
        if (!info.property.starts_with("layout.column.") && !info.property.starts_with("layout.row."))
          value = sample(value, info, {frame.width / 2, frame.height / 2}, 0, 1, owner, &typed);
    });
  }
  void tracks(LayoutSettings& settings, std::size_t children) const {
    if (!sampler || !children) return;
    const auto& frame = reference.content_frame;
    const auto axis = [&](bool column, std::size_t count) {
      auto& tracks = column ? settings.column_tracks : settings.row_tracks;
      count = std::min(count, kMaxLayoutTracks);
      if (tracks.size() < count) tracks.resize(count);
      for (std::size_t i = 0; i < count; ++i) {
        const auto fraction = (static_cast<double>(i) + .5) / count;
        const Point point{frame.x + frame.width * (column ? fraction : .5),
                          frame.y + frame.height * (column ? .5 : fraction)};
        for (const bool weight : {false, true}) {
          auto& value = weight ? tracks[i].weight : tracks[i].size;
          value = sample(value, {std::string("layout.") + (column ? "column." : "row.") +
              (weight ? "weight" : "size"), ""}, point, i, count, owner);
        }
      }
    };
    if (settings.mode == LayoutMode::row) axis(true, children);
    if (settings.mode == LayoutMode::column) axis(false, children);
    if (settings.mode == LayoutMode::grid) {
      const auto columns = std::min(children, static_cast<std::size_t>(settings.columns));
      axis(true, columns); axis(false, (children + columns - 1) / columns);
    }
  }
  void item(Item& item, std::size_t index, std::size_t count) const {
    if (!sampler) return;
    const auto* slot = reference.item(item.id);
    const auto frame = slot ? slot->slot : reference.content_frame;
    auto typed = sampler;
    visit_layout_item(item.intent, [&](const auto& info, const auto& value) {
      if constexpr (std::is_same_v<std::decay_t<decltype(value)>, double>) typed.bind_vector_component(info.property, value);
    });
    visit_layout_item(item.intent, [&](const auto& info, auto& value) {
      if constexpr (std::is_same_v<std::decay_t<decltype(value)>, double>)
        if (!info.property.starts_with("layout_item.frame_"))
          value = sample(value, info, {frame.x + frame.width / 2, frame.y + frame.height / 2}, index, count, item.id, &typed);
    });
  }
};

std::vector<double> track_sizes(std::size_t count, LayoutTrackSizing mode,
    const std::vector<LayoutTrack>& tracks, double available, double gap) {
  std::vector<double> result(count);
  double total{};
  for (std::size_t i = 0; i < count; ++i) {
    const auto track = i < tracks.size() ? tracks[i] : LayoutTrack{};
    result[i] = mode == LayoutTrackSizing::fixed ? track.size :
        mode == LayoutTrackSizing::balanced ? track.weight : 1;
    total += result[i];
  }
  if (mode != LayoutTrackSizing::fixed && count) {
    const auto budget = std::max(0.0, available - (count - 1) * gap);
    for (auto& size : result) size = total > 0 ? budget * size / total : budget / count;
  }
  return result;
}
