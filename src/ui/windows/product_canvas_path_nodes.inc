  const auto append_path_nodes = [this](renderer::CanvasOverlay& overlay) {
    const core::PathIntent* path = corner_tool_active_ ? corner_edit_path()
        : editor_.session.selection().primary
            ? core::find_curve(editor_.session.displayed_document(), *editor_.session.selection().primary) : nullptr;
    // A primitive under the Node tool shows its outline's points, read-only.
    const auto primitive_outline = path ? std::nullopt : node_tool_primitive_outline();
    if (primitive_outline) path = &*primitive_outline;
    if ((!node_tool_active_ && !corner_tool_active_ && !pen_tool_active_ &&
         !pencil_tool_active_ && !pattern_selection_preview_ && !editor_.point_tags.active_point_selection_tag()) || !path ||
        editor_.session.selection().ordered.size() != 1 || knife_tool_active_ || blob_brush_tool_active_ || twirl_tool_active_) return false;
    const auto world = editor_.session.displayed_document().world_matrix(path->id);
    if (!world) return true;
    overlay.show_path_nodes = true;
    if (pen_tool_active_) overlay.pen_preview = pen_preview_overlay(*path, *world);
    const auto* tag = editor_.point_tags.active_point_selection_tag();
    overlay.show_point_selection_tag = tag != nullptr;
    std::unordered_set<std::string> selected_ids;
    for (const auto& component : pattern_selection_preview_ ? *pattern_selection_preview_
        : corner_tool_active_ ? corner_selected_components()
                                                     : editor_.session.selected_path_components())
      selected_ids.insert(component.anchor.text());
    const auto& hover = node_tool_active_ || pen_tool_active_ ? hovered_path_component_
                                                              : std::optional<PathComponentHit>{};
    for (const auto& contour : path->contours) for (const auto& anchor : contour.anchors) {
      renderer::PathNodeOverlay node;
      // A 3D Spline's points sit at their own local Z; a Path's on its plane.
      const auto mapped_anchor = map_curve_point_to_world(path->id, anchor.position,
          curve_component_depth(path->id, anchor.id, core::PathComponent::anchor));
      if (!mapped_anchor) continue;
      node.anchor = *mapped_anchor;
      node.tag_member = tag && (pattern_selection_preview_ ? selected_ids.contains(anchor.id.text()) : tag->contains(anchor.id));
      node.selected = selected_ids.contains(anchor.id.text());
      if (hover && hover->anchor == anchor.id) {
        node.hovered = hover->component == core::PathComponent::anchor;
        node.incoming_hovered = hover->component == core::PathComponent::incoming_handle;
        node.outgoing_hovered = hover->component == core::PathComponent::outgoing_handle;
      }
      node.live_corner = anchor.corner_radius.has_value();
      const bool show_handles = node.selected && !corner_tool_active_;
      if (show_handles && curve_handle_present(path->id, anchor, core::PathComponent::incoming_handle))
        node.incoming = map_curve_point_to_world(path->id, curve_handle_end(anchor, core::PathComponent::incoming_handle),
            curve_component_depth(path->id, anchor.id, core::PathComponent::incoming_handle));
      if (show_handles && curve_handle_present(path->id, anchor, core::PathComponent::outgoing_handle))
        node.outgoing = map_curve_point_to_world(path->id, curve_handle_end(anchor, core::PathComponent::outgoing_handle),
            curve_component_depth(path->id, anchor.id, core::PathComponent::outgoing_handle));
      overlay.path_nodes.push_back(std::move(node));
    }
    return true;
  };
