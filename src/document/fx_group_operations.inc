bool effect_inside_mask(const std::vector<EffectEntry>& effects, std::optional<Uuid> parent) noexcept {
  for (std::size_t depth = 0; parent && depth < effects.size(); ++depth) {
    const auto found = std::ranges::find(effects, *parent, &EffectEntry::id);
    if (found == effects.end()) break;
    if (found->type == EffectType::mask) return true;
    parent = found->group;
  }
  return false;
}

bool effect_descends_from(const std::vector<EffectEntry>& effects,
                         const Uuid& effect, const Uuid& ancestor) noexcept {
  auto current = std::ranges::find(effects, effect, &EffectEntry::id);
  for (std::size_t depth = 0; current != effects.end() && current->group && depth < effects.size(); ++depth) {
    if (*current->group == ancestor) return true;
    current = std::ranges::find(effects, *current->group, &EffectEntry::id);
  }
  return false;
}

std::string_view effect_group_input_name(EffectGroupInput value) noexcept {
  switch (value) {
    case EffectGroupInput::parent_input: return "parent_input";
    case EffectGroupInput::previous_result: return "previous_result";
    case EffectGroupInput::object_original: return "object_original";
  }
  return {};
}

std::optional<EffectGroupInput> parse_effect_group_input(std::string_view value) noexcept {
  for (const auto input : {EffectGroupInput::parent_input, EffectGroupInput::previous_result,
                           EffectGroupInput::object_original})
    if (effect_group_input_name(input) == value) return input;
  return std::nullopt;
}

std::string_view effect_group_composition_name(EffectGroupComposition value) noexcept {
  switch (value) {
    case EffectGroupComposition::composite_branch: return "composite_branch";
    case EffectGroupComposition::replace: return "replace";
  }
  return {};
}

std::optional<EffectGroupComposition> parse_effect_group_composition(std::string_view value) noexcept {
  if (value == "composite_branch") return EffectGroupComposition::composite_branch;
  if (value == "replace") return EffectGroupComposition::replace;
  return std::nullopt;
}

bool EffectFamily::ungroup_effect(const Uuid& target, const Uuid& effect_id) noexcept {
  auto* definition = resolve_definition(doc(), target);
  if (!definition || !owners_editable(doc(), definition->id)) return false;
  auto& effects = definition->effects;
  const auto found = std::ranges::find(effects, effect_id, &EffectEntry::id);
  if (found == effects.end() || found->type != EffectType::group) return false;
  std::vector<EffectEntry> result;
  result.reserve(effects.size() - 1);
  for (const auto& entry : effects) {
    if (entry.id == effect_id) {
      for (auto child : effects) if (child.group == effect_id) {
        child.group = found->group;
        result.push_back(std::move(child));
      }
    } else if (entry.group != effect_id) result.push_back(entry);
  }
  effects = std::move(result);
  doc().mark_changed(doc().appearance.style_owners(definition->id), false);
  return true;
}

Uuid EffectFamily::add_fx_step(const Uuid& target, const Uuid& group_id) {
  auto* definition = resolve_definition(doc(), target);
  if (!definition || !owners_editable(doc(), definition->id)) return {};
  auto& effects = definition->effects;
  const auto group = std::ranges::find(effects, group_id, &EffectEntry::id);
  if (group == effects.end() || group->type != EffectType::group || effect_inside_mask(effects, group_id)) return {};
  auto index = static_cast<std::size_t>(group - effects.begin()) + 1;
  for (auto i = index; i < effects.size(); ++i)
    if (effect_descends_from(effects, effects[i].id, group_id)) index = i + 1;
  auto step = default_effect(EffectType::step);
  step.group = group_id;
  const auto id = step.id;
  effects.insert(effects.begin() + static_cast<std::ptrdiff_t>(index), std::move(step));
  doc().mark_changed(doc().appearance.style_owners(definition->id), false);
  return id;
}

Uuid EffectFamily::add_fx_graph_node(const Uuid& target, const Uuid& graph, EffectType type, Point position) {
  auto* definition = resolve_definition(doc(), target);
  if (!definition || !owners_editable(doc(), definition->id)) return {};
  if (!std::isfinite(position.x) || !std::isfinite(position.y)) return {};
  auto effects = definition->effects;
  // A node's Mask input limits where it applies: by default its result mixes back to its
  // input (docs/features/fx-graph.md, section 14).
  auto member = default_effect(type);
  member.mask.placement = MaskPlacement::contribution;
  const auto id = core::add_fx_graph_node(effects, graph, std::move(member), position);
  if (id.empty()) return {};
  definition->effects = std::move(effects);
  doc().mark_changed(doc().appearance.style_owners(definition->id), false);
  return id;
}

Uuid EffectFamily::add_graph_fx_node(const Uuid& owner, const Uuid& graph, EffectType type, Point position) {
  // Inside a Node Group (`owner` and `graph` both name its definition): only the member nodes a
  // group may hold. The member belongs to the definition, shared by every placement.
  if (const auto* definition = doc().find_node_group(owner)) {
    if (graph != owner || !graph_group_member_effect(type)) return {};
    if (!std::isfinite(position.x) || !std::isfinite(position.y)) return {};
    auto replacement = *definition;
    const auto id = core::add_graph_fx_node(replacement, default_effect(type), position);
    if (id.empty() || !doc().replace_graph({owner, owner}, std::move(replacement))) return {};
    return id;
  }
  const auto* object = doc().object_of(owner);
  if (!object || doc().effective_lock(owner, LockScope::hierarchy)) return {};
  if (!std::isfinite(position.x) || !std::isfinite(position.y)) return {};
  auto graphs = object->node_graphs;
  const auto found = std::ranges::find(graphs, graph, &NodeGraphTag::id);
  if (found == graphs.end() || !found->instance_tag.empty()) return {};
  // Same defaults as an FX Graph node: a Mask input mixes the result back to its input.
  // Rasterize and Object Image draw a source and have no Mask input.
  auto member = default_effect(type);
  if (!object_graph_only_effect(type)) member.mask.placement = MaskPlacement::contribution;
  const auto id = core::add_graph_fx_node(*found, std::move(member), position);
  if (id.empty() || !doc().replace_node_graphs(owner, std::move(graphs))) return {};
  return id;
}

bool EffectFamily::set_fx_graph(const Uuid& target, const Uuid& graph, NodeGraphTag replacement) {
  auto* definition = resolve_definition(doc(), target);
  if (!definition || !owners_editable(doc(), definition->id)) return false;
  auto effects = definition->effects;
  if (!apply_fx_graph(effects, graph, std::move(replacement))) return false;
  definition->effects = std::move(effects);
  // Tracks of deleted value nodes and controls go with them, as in attached graphs.
  const auto owner = definition->id;
  const auto prefix = std::string(kNodeGraphPrefix) + graph.text() + '.';
  const auto stale = [&](const AnimationTrack& track) {
    return track.owner == owner && track.property.starts_with(prefix) &&
           !animatable_property_type(doc(), owner, track.property);
  };
  if (std::ranges::any_of(doc().base_animation_tracks(), stale)) std::erase_if(doc().mutable_animation_tracks(), stale);
  doc().mark_changed(doc().appearance.style_owners(owner), false);
  return true;
}

std::vector<Uuid> EffectFamily::copy_fx_graph_nodes(const Document& snapshot, const Uuid& source, const Uuid& target,
                                                    const Uuid& graph, std::span<const PropertyGraphNode> nodes,
                                                    const Uuid& source_graph) {
  const auto* origin = resolve_definition(snapshot, source);
  const auto* destination = resolve_definition(doc(), target);
  if (!origin || !destination || !owners_editable(doc(), destination->id)) return {};
  const auto source_id = origin->id;
  const auto target_id = destination->id;
  const auto container = std::ranges::find(destination->effects, graph, &EffectEntry::id);
  if (container == destination->effects.end() || container->type != EffectType::fx_graph) return {};
  auto edited = *container->graph;
  // Copy the members first, so inputs between copied nodes can follow the copies.
  std::unordered_map<std::string, Uuid> copies;
  std::vector<PropertyGraphNode> added;
  std::vector<AnimationTrack> value_tracks;
  // A Repeat Begin or End is copied only with its partner (docs/features/fx-graph.md, section 17).
  const auto paired = [&](const PropertyGraphNode& node) {
    return node.loop_partner.empty() || std::ranges::any_of(nodes, [&](const PropertyGraphNode& other) {
      return other.id == node.loop_partner;
    });
  };
  for (const auto& node : nodes) {
    if (!paired(node)) continue;
    if (node.kind == PropertyGraphNodeKind::fx_repeat_begin) {
      copies.emplace(node.id.text(), make_uuid_v7());
      added.push_back(node);
      continue;
    }
    if (fx_graph_value_node(node.kind)) {
      // A value node is graph data: a new id, and the animation of its parameters.
      const auto id = make_uuid_v7();
      if (!source_graph.empty()) {
        const auto from = graph_parameter_property(source_graph, node.id, "");
        for (const auto& track : snapshot.base_animation_tracks()) {
          if (track.owner != source_id || !track.property.starts_with(from)) continue;
          auto copy = track;
          copy.id = make_uuid_v7();
          copy.owner = target_id;
          copy.property = graph_parameter_property(graph, id, track.property.substr(from.size()));
          for (auto& key : copy.keys) key.id = make_uuid_v7();
          value_tracks.push_back(std::move(copy));
        }
      }
      copies.emplace(node.id.text(), id);
      added.push_back(node);
      continue;
    }
    if (!fx_graph_member_node(node.kind)) continue;
    const auto& from = origin->effects;
    const auto member = std::ranges::find(from, node.id, &EffectEntry::id);
    if (member == from.end() || !fx_graph_container_of(from, *member)) return {};
    const auto copy = copy_effect(source_id, node.id, target_id, append_index, &snapshot);
    if (copy.empty()) return {};
    // The copy joins this graph's members, which follow their container.
    auto& effects = resolve_definition(doc(), target_id)->effects;
    const auto at = std::ranges::find(effects, copy, &EffectEntry::id);
    auto entry = std::move(*at);
    effects.erase(at);
    entry.group = graph;
    auto after = std::ranges::find(effects, graph, &EffectEntry::id) + 1;
    while (after != effects.end() && after->group == graph) ++after;
    effects.insert(after, std::move(entry));
    copies.emplace(node.id.text(), copy);
    added.push_back(node);
  }
  if (added.empty()) return {};
  std::vector<Uuid> created;
  for (auto& node : added) {
    node.id = copies.at(node.id.text());
    if (!node.loop_partner.empty()) node.loop_partner = copies.at(node.loop_partner.text());
    for (std::size_t port = 0; port < node.inputs.size(); ++port) {
      auto& input = node.inputs[port];
      if (!input) continue;
      if (const auto copied = copies.find(input->text()); copied != copies.end()) input = copied->second;
      else if (!graph_node(edited, *input)) input.reset();
      if (!input && port < node.input_outputs.size()) node.input_outputs[port].clear();
    }
    created.push_back(node.id);
    edited.nodes.push_back(std::move(node));
  }
  auto effects = resolve_definition(doc(), target_id)->effects;
  if (!apply_fx_graph(effects, graph, std::move(edited))) return {};
  resolve_definition(doc(), target_id)->effects = std::move(effects);
  if (!value_tracks.empty()) {
    auto& tracks = doc().mutable_animation_tracks();
    tracks.insert(tracks.end(), std::make_move_iterator(value_tracks.begin()), std::make_move_iterator(value_tracks.end()));
  }
  doc().mark_changed(doc().appearance.style_owners(target_id), false);
  return created;
}
