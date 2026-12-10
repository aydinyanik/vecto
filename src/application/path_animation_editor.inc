bool replace_animated_path(Document& document, const Document& displayed,
    PathIntent edited, bool auto_key, std::int32_t frame,
    std::int32_t playback_start, AnimationInterpolation interpolation) {
  // A selected layer cannot hold path points. path_edit_failure says why.
  if (!selected_layer_base_write_refusal(document).empty()) return false;
  const auto* base = find_curve(document, edited.id);
  const auto* shown = find_curve(displayed, edited.id);
  if (!base || !shown) return false;
  const auto index_anchors = [](const PathIntent& path) {
    std::unordered_map<std::string_view, const PathAnchorIntent*> result;
    std::size_t count{};
    for (const auto& contour : path.contours) count += contour.anchors.size();
    result.reserve(count);
    for (const auto& contour : path.contours) for (const auto& anchor : contour.anchors)
      result.emplace(anchor.id.text(), &anchor);
    return result;
  };
  const auto base_anchors = index_anchors(*base);
  const auto shown_anchors = index_anchors(*shown);
  // These tools edit contours only. In particular, do not bake sampled object
  // transforms or appearance when a path point is moved at an animated frame.
  auto staged = *base;
  staged.contours = std::move(edited.contours);
  struct PendingKey {
    std::string property;
    double frame{}, value{};
  };
  std::vector<PendingKey> keys;
  for (auto& contour : staged.contours) for (auto& anchor : contour.anchors) {
    const auto old_entry = base_anchors.find(anchor.id.text());
    const auto shown_entry = shown_anchors.find(anchor.id.text());
    if (old_entry == base_anchors.end() || shown_entry == shown_anchors.end())
      continue;  // Newly authored topology has no sampled base.
    const auto* old = old_entry->second;
    const auto* visible = shown_entry->second;
    PathAnchorIntent unbound_visible;
    anchor.binding = old->binding;
    if (old->binding) {
      const auto unbind = inverse(path_point_binding_matrix(displayed, staged.id, *old->binding));
      if (!unbind) return false;
      unbound_visible = *visible;
      transform_path_anchor(unbound_visible, *unbind);
      transform_path_anchor(anchor, *unbind);
      visible = &unbound_visible;
    }
    bool searched_prior_pose{};
    std::optional<double> prior_pose_frame;
    const auto earlier_point_key = [&] {
      if (!searched_prior_pose) {
        searched_prior_pose = true;
        const auto prefix = path_point_animation_property(anchor.id, {});
        for (const auto& track : document.container_animation_tracks()) {
          if (track.owner != staged.id || !track.enabled ||
              !track.property.starts_with(prefix) || track.property == prefix + "corner_radius") continue;
          for (const auto& key : track.keys)
            if (key.frame < frame && (!prior_pose_frame || key.frame > *prior_pose_frame))
              prior_pose_frame = key.frame;
        }
      }
      return prior_pose_frame;
    };
    const auto stage = [&](double& next, double before, double displayed_value,
                            std::string_view field) {
      if (next == displayed_value) { next = before; return; }
      const auto property = path_point_animation_property(anchor.id, field);
      const auto* track = document.find_container_animation_track(staged.id, property);
      const bool new_handle = !track && (field.starts_with("incoming.") || field.starts_with("outgoing."));
      const auto earlier = new_handle ? earlier_point_key() : std::nullopt;
      if (track ? track->enabled : (auto_key || earlier.has_value())) {
        // A new handle channel must retain the pre-bend pose: one key at the
        // edited frame alone would hold the bent value across all earlier frames.
        if (new_handle) {
          const double initial_frame = earlier.value_or(playback_start);
          if (initial_frame < frame) keys.push_back({property, initial_frame, before});
        }
        keys.push_back({property, static_cast<double>(frame), next});
        next = before;
      }
    };
    stage(anchor.position.x, old->position.x, visible->position.x, "position.x");
    stage(anchor.position.y, old->position.y, visible->position.y, "position.y");
    const auto handles = [&](std::optional<Point>& next, const std::optional<Point>& before,
                              const std::optional<Point>& displayed_value, bool incoming) {
      if (next == displayed_value) { next = before; return; }
      auto vector = next.value_or(Point{});
      const auto base_vector = before.value_or(Point{});
      const auto shown_vector = displayed_value.value_or(Point{});
      stage(vector.x, base_vector.x, shown_vector.x, incoming ? "incoming.x" : "outgoing.x");
      stage(vector.y, base_vector.y, shown_vector.y, incoming ? "incoming.y" : "outgoing.y");
      // Removing an explicit zero handle changes only presence (cubic -> line); keep it.
      if (vector == base_vector) { if (next || before != std::optional{Point{}}) next = before; }
      else if (next || vector != Point{}) next = vector;
    };
    handles(anchor.incoming, old->incoming, visible->incoming, true);
    handles(anchor.outgoing, old->outgoing, visible->outgoing, false);
    double radius = anchor.corner_radius.value_or(0.0);
    stage(radius, old->corner_radius.value_or(0.0), visible->corner_radius.value_or(0.0),
          "corner_radius");
    anchor.corner_radius = radius > 0.0 ? std::optional{radius} : std::nullopt;
  }
  const auto owner = staged.id;
  Document candidate = document;
  if (!candidate.replace_path(owner, std::move(staged))) return false;
  for (const auto& key : keys)
    if (!animation_component_editable(candidate, {owner, key.property}) ||
        !candidate.upsert_animation_key(owner, key.property, key.frame, key.value, interpolation))
      return false;
  publish_component_edit(document, std::move(candidate), {owner});
  return true;
}

std::vector<AnimationPropertyAddress> PathCommands::path_point_animation_addresses(bool corners_only) const {
  std::vector<AnimationPropertyAddress> result;
  for (const auto& component : editor_.session_.path_components) {
    const auto* path = find_curve(editor_.session.evaluated_document(), component.owner);
    if (!path || editor_.session_.document.effective_lock(component.owner, LockScope::transform)) continue;
    const std::array anchors{component.anchor};
    if (corners_only && (component.component != PathComponent::anchor ||
        !analyze_live_corners(*path, anchors, false))) continue;
    for (const auto field : kPathPointAnimationFields) {
      if ((field == "corner_radius") != corners_only) continue;
      AnimationPropertyAddress address{component.owner, path_point_animation_property(component.anchor, field)};
      if (animation_component_editable(editor_.session_.document, address) &&
          std::ranges::find(result, address) == result.end()) result.push_back(std::move(address));
    }
    // A 3D Spline point also keys its local Z, alongside X and Y.
    if (corners_only || !editor_.session_.document.splines_3d.find(component.owner)) continue;
    for (const auto field : kSpline3DPointAnimationFields) {
      AnimationPropertyAddress address{component.owner, path_point_animation_property(component.anchor, field)};
      if (animation_component_editable(editor_.session_.document, address) &&
          std::ranges::find(result, address) == result.end()) result.push_back(std::move(address));
    }
  }
  return result;
}
