ActionResult AppearanceCommands::edit_gradient_components(const std::vector<PathGradientStopSelection>& stops,
    AnimationValue value, bool color, bool path) {
  if (!editor_.session_.document_open || stops.empty()) return failure("select a gradient stop first");
  if (!color) {  // SWATCH-002: moving a stop of a linked gradient moves the swatch stop.
    std::vector<AppearanceEntrySelection> entries;
    for (const auto& stop : stops) entries.push_back(stop.appearance);
    const auto offset = std::get<double>(value);
    if (auto routed = editor_.swatches.route_linked_gradient(entries, path, "Move Gradient Stop",
            [&](Document& scratch, const AppearanceEntrySelection& entry) {
              (void)(path ? scratch.appearance.move_path_gradient_stops({{entry, stops.front().stop}}, offset)
                          : scratch.appearance.move_gradient_stop(entry, stops.front().stop, offset));
              return true;
            }))
      return *routed;
  }
  if (color) {
    std::vector<AnimationSample> colors;
    for (const auto& stop : stops) colors.push_back({{}, stop.appearance.target.id,
        gradient_stop_animation_property(stop.appearance.entry, stop.stop, "color", path), value});
    return editor_.colors.edit_color_values(colors, "Set Gradient Stop Color");
  }
  const auto before=editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  Document candidate=editor_.session_.document;
  std::vector<AnimationPropertyAddress> addresses;
  for (const auto& stop : stops) {
    AnimationPropertyAddress address{stop.appearance.target.id,
        gradient_stop_animation_property(stop.appearance.entry,stop.stop,color ? "color" : "offset",path)};
    if (!animation_component_editable(candidate,address)) return failure("gradient stop is missing or locked");
    const auto old=animation_base_value(candidate,address.owner,address.property);
    bool edited{};
    if (color) {
      const auto next=std::get<Color>(value);
      edited=path ? candidate.appearance.set_path_gradient_stop_colors({stop},next)
                  : candidate.appearance.set_gradient_stop_color(stop.appearance,stop.stop,next);
    } else {
      const auto next=std::get<double>(value);
      edited=path ? candidate.appearance.move_path_gradient_stops({stop},next)
                  : candidate.appearance.move_gradient_stop(stop.appearance,stop.stop,next);
    }
    if (!edited && (!old || *old!=value)) return failure("gradient edit rejected atomically");
    addresses.push_back(std::move(address));
  }
  if (!editor_.key_component_edits(candidate,addresses)) return failure("gradient animation edit rejected atomically");
  std::vector<Uuid> owners; for (const auto& address : addresses) owners.push_back(address.owner);
  publish_component_edit(editor_.session_.document,std::move(candidate),owners);
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history(color ? "Set Gradient Stop Color" : "Move Gradient Stop",*before);
  return success();
}

ActionResult AppearanceCommands::edit_gradient_stop_shape(const std::vector<PathGradientStopSelection>& stops,
    std::string_view field, AnimationValue value, bool path) {
  if (field != "interpolation" && field != "midpoint") return failure("unknown gradient stop field");
  if (!editor_.session_.document_open || stops.empty()) return failure("select a gradient stop first");
  const std::string label = field == "midpoint" ? "Set Gradient Stop Midpoint" : "Set Gradient Stop Interpolation";
  // A midpoint holds at its bounds, like a sampled one.
  if (const auto* midpoint = std::get_if<double>(&value))
    value = std::clamp(*midpoint, kGradientMidpointMinimum, kGradientMidpointMaximum);
  const auto assign = [&](Document& document, const AppearanceEntrySelection& entry, const Uuid& stop) {
    const auto property = gradient_stop_animation_property(entry.entry, stop, field, path);
    const auto binding = bind_authored_property(property);
    if (!binding.property || !binding.property->accepts(value)) return false;
    const auto old = bound_value(binding, document, entry.target.id);
    return old && (*old == value || assign_bound(binding, document, entry.target.id, value));
  };
  // SWATCH-002: a linked gradient edits its swatch stop.
  std::vector<AppearanceEntrySelection> entries;
  for (const auto& stop : stops) entries.push_back(stop.appearance);
  if (auto routed = editor_.swatches.route_linked_gradient(entries, path, label,
          [&](Document& scratch, const AppearanceEntrySelection& entry) {
            return assign(scratch, entry, stops.front().stop);
          }))
    return *routed;
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  Document candidate = editor_.session_.document;
  std::vector<AnimationPropertyAddress> addresses;
  for (const auto& stop : stops) {
    AnimationPropertyAddress address{stop.appearance.target.id,
        gradient_stop_animation_property(stop.appearance.entry, stop.stop, field, path)};
    if (!animation_component_editable(candidate, address)) return failure("gradient stop is missing or locked");
    if (!assign(candidate, stop.appearance, stop.stop)) return failure("gradient stop value rejected");
    addresses.push_back(std::move(address));
  }
  if (!editor_.key_component_edits(candidate, addresses)) return failure("gradient animation edit rejected atomically");
  if (candidate == editor_.session_.document) return success();
  std::vector<Uuid> owners;
  for (const auto& address : addresses)
    if (std::ranges::find(owners, address.owner) == owners.end()) owners.push_back(address.owner);
  publish_component_edit(editor_.session_.document, std::move(candidate), owners);
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history(label, *before);
  return success();
}
