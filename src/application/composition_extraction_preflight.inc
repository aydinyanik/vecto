ActionResult extraction_preflight(const Document& document, const std::vector<Uuid>& roots) {
  if (roots.empty()) return {false, "Select contiguous objects with the same parent"};
  const auto* board = document.owning_artboard(roots.front());
  const auto parent = document.parent_of(roots.front());
  if (!board) return {false, "The selection has no artboard"};
  const auto& siblings = parent ? *document.children_of(*parent) : board->children;
  std::vector<std::size_t> positions; std::unordered_set<std::string> moved;
  const auto collect = [&](auto&& self, const Uuid& id) -> void {
    moved.insert(id.text()); if (const auto* children = document.children_of(id)) for (const auto& child : *children) self(self, child);
  };
  for (const auto& root : roots) {
    if (document.owning_artboard(root) != board || document.parent_of(root) != parent || document.effective_lock(root, LockScope::hierarchy))
      return {false, "Extraction requires unlocked objects with the same parent and artboard"};
    positions.push_back(std::size_t(std::ranges::find(siblings, root) - siblings.begin())); collect(collect, root);
  }
  std::ranges::sort(positions);
  if (positions.back() - positions.front() + 1 != positions.size()) return {false, "Select a contiguous range to preserve paint order"};
  if (parent) {
    const auto* group = document.find_group(*parent);
    if (!group || group->layout || group->perspective || group->composition || group->recording || group->pattern)
      return {false, "Extract from an ordinary group or the artboard root"};
  }
  for (auto ancestor = parent; ancestor; ancestor = document.parent_of(*ancestor)) {
    const auto* object = document.object_of(*ancestor);
    const auto* group = document.find_group(*ancestor);
    const bool animated = std::ranges::any_of(document.composed_read_animation_tracks(), [&](const auto& track) { return track.enabled && track.owner == *ancestor; });
    if (!object || object->transform != TransformIntent{} || !object->node_graphs.empty() || animated ||
        (group && (group->layout || group->perspective || group->filter_layer || group->pattern)))
      return {false, "Select the enclosing transformed or animated group to preserve source framing and animation"};
  }
  const auto crosses = [&](const Uuid& a, const Uuid& b) { return document.contains_node(b) && moved.contains(a.text()) != moved.contains(b.text()); };
  bool crossing{};
  const auto optional = [&](const Uuid& owner, const std::optional<Uuid>& ref) { if (ref) crossing |= crosses(owner, *ref); };
  const auto fields = [&](const Uuid& owner, const auto& assignments) { for (const auto& a : assignments) crossing |= crosses(owner, a.field_id); };
  const auto points = [&](const auto& objects) { for (const auto& object : objects) {
    for (const auto& a : object.effectors) crossing |= crosses(object.id, a.effector_id);
  }};
  points(document.point_clouds()); points(document.point_generators()); points(document.texts()); points(document.blends());
  for (const auto& object : document.instances()) crossing |= crosses(object.id, object.source);
  for (const auto& object : document.bends()) fields(object.id, object.field_assignments);
  for (const auto& object : document.primitives()) fields(object.id, object.field_assignments);
  for (const auto& object : document.texts()) fields(object.id, object.field_assignments);
  for (const auto& object : document.raster.images()) fields(object.id, object.field_assignments);
  for (const auto& object : document.effectors()) fields(object.id, object.fields);
  for (const auto& object : document.groups()) fields(object.id, object.layout_fields);
  for (const auto& object : document.texts()) if (object.path_binding) crossing |= crosses(object.id, object.path_binding->path);
  for (const auto& field : document.fields()) fields(field.id, field.fields);
  for (const auto& object : document.generate_modifiers()) {
    fields(object.id, object.field_assignments);
    optional(object.id, object.cloner_area_reference); optional(object.id, object.cloner_path_reference); optional(object.id, object.cloner_point_cloud_reference);
    optional(object.id, object.halftone.source); optional(object.id, object.halftone.custom_shape);
    for (const auto& shape : object.halftone.shapes) crossing |= crosses(object.id, shape);
    optional(object.id, object.circle_packing.target); optional(object.id, object.maze.cutters); optional(object.id, object.maze.solution_source);
    optional(object.id, object.puzzle.outline_shape); optional(object.id, object.puzzle.cut_lines); optional(object.id, object.puzzle.tab_profile);
  }
  for (const auto& object : document.point_generators()) {
    optional(object.id, object.cloner_area_reference); optional(object.id, object.cloner_path_reference); optional(object.id, object.cloner_point_cloud_reference);
  }
  for (const auto& object : document.physics.physics_constraints()) { optional(object.id, object.a.owner); optional(object.id, object.b.owner); }
  for (const auto& track : document.base_animation_tracks()) if (track.value_type == AnimationValueType::reference)
    for (const auto& key : track.keys) if (const auto* id = std::get_if<std::string>(&key.value))
      for (const auto& owner : animation_affected_owners(document, track.owner)) crossing |= crosses(owner, Uuid{*id});
  const auto visit = [&](auto&& self, const Uuid& id, bool isolated) -> bool {
    const auto* object = document.object_of(id);
    if (!object) return false;
    if (moved.contains(id.text())) {
      if (document.physics.rigid_body(id) || document.physics.rope(id) || document.attachments.attachment_tag(id)) return false;
      if (!isolated && object->blend_mode != BlendMode::normal && object->blend_mode != BlendMode::pass_through) return false;
      if (const auto* g = document.find_group(id); g && g->filter_layer && !isolated) return false;
    }
    for (const auto& graph : object->node_graphs) for (const auto& node : graph.nodes)
      if (node.reference.absolute) crossing |= crosses(id, node.reference.target);
    if (const auto* appearance = document.appearance.appearance_of(id)) {
      for (const auto& entry : appearance->base_entries) { optional(id, entry.material.sdf_source); optional(id, entry.material.pattern_source); }
      for (const auto& tag_id : appearance->style_tags) {
        const auto* tag = document.appearance.find_style_tag(tag_id);
        const auto* style = tag ? document.appearance.find_style_definition(tag->definition) : nullptr;
        if (style) {
          for (const auto& entry : style->entries) { optional(id, entry.material.sdf_source); optional(id, entry.material.pattern_source); }
          for (const auto& effect : style->effects) { optional(id, effect.mask_source); optional(id, effect.path_blur_source); optional(id, effect.lens_source); optional(id,effect.keyer_clean_plate);optional(id,effect.keyer_solid_source);optional(id,effect.keyer_garbage_source);
            optional(id,effect.fx_reference_source);optional(id,effect.light_wrap_source);optional(id,effect.light_wrap_point);
            optional(id,effect.tone_matte_source);optional(id,effect.tone_light_point);
            optional(id,effect.refine_matte_keep);optional(id,effect.refine_matte_remove);
            optional(id,effect.speed_lines_center);optional(id,effect.speed_lines_path);optional(id,effect.lens_flare_light);optional(id,effect.lens_flare_dirt_image);optional(id,effect.vignette_source);
            for (const auto& occluder : effect.lens_flare_occluders) optional(id, occluder.object);
            for (const auto& shape : effect.halftone_shapes) optional(id, shape); }
        }
      }
    }
    const bool isolates = object->opacity != 1 || (document.find_group(id) && object->blend_mode == BlendMode::normal);
    for (const auto& child : object->children) if (!self(self, child, isolated || (moved.contains(id.text()) && isolates))) return false;
    return true;
  };
  for (const auto& artboard : document.artboards()) for (const auto& root : artboard.children)
    if (!visit(visit, root, false)) return {false, "Extraction would change backdrop blending, physics or attachment dependencies"};
  if (crossing) return {false, "Include both ends of crossing masks, references, effectors or joints before extracting"};
  return {true, {}};
}
