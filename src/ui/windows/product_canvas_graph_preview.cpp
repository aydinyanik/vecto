#include "product_canvas.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/graph_field.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/published_frame.hpp"
#include "node_fx_controls.hpp"

namespace vecto::ui::windows {
bool ProductCanvas::graph_field_handle_editable(TransformHandle handle) const {
  const auto addresses = graph_field_handle_addresses(handle);
  return !addresses.empty() && std::ranges::all_of(addresses, [this](const auto& address) {
    return core::animation_component_editable(editor_.session.document(), address);
  });
}
std::vector<core::AnimationPropertyAddress> ProductCanvas::graph_field_handle_addresses(TransformHandle handle) const {
  using namespace core;
  const auto value = editor_.node_graphs.graph_viewport_field();
  const auto* field = value ? value->document->find_field(value->target) : nullptr;
  if (!field) return {};
  std::vector<std::string_view> properties;
  switch (handle) {
    case TransformHandle::field_position: properties = {kTransformPositionX, kTransformPositionY}; break;
    case TransformHandle::field_rotation: properties = {kTransformRotation}; break;
    case TransformHandle::field_height: properties = {kFieldSizeY}; break;
    case TransformHandle::field_width: case TransformHandle::field_radius: properties = {kFieldSizeX}; break;
    case TransformHandle::field_size:
      properties = {kFieldSizeX}; if (field->kind != FieldKind::radial) properties.push_back(kFieldSizeY); break;
    default: return {};
  }
  std::vector<AnimationPropertyAddress> addresses;
  for (const auto property : properties) {
    const auto address = editor_.node_graphs.graph_viewport_property_address(property);
    if (!address) return {};
    addresses.push_back(*address);
  }
  return addresses;
}
std::optional<renderer::CanvasOverlay> ProductCanvas::graph_canvas_overlay() const {
  const auto& preview = editor_.node_graphs.graph_viewport_preview();
  // A viewed FX or Rasterize member shows its FX or gradient handles in the ordinary overlay.
  if (!preview || graph_member_selected()) { graph_preview_path_.reset(); return {}; }
  // A geometry or value node shows its descriptor handles over its outline (section 6.3).
  std::optional<renderer::CanvasOverlay> handles;
  if (graph_node_handle_layout()) {
    handles = base_canvas_overlay();
    if (!append_graph_node_handles(*handles)) handles.reset();
  }
  if (!preview->value) { graph_preview_path_.reset(); return handles; }
  if (editor_.node_graphs.graph_viewport_field()) {
    auto overlay = base_canvas_overlay(); const auto layout = field_handle_layout();
    overlay.show_field_handles = layout.count != 0;
    overlay.field_origin = layout.origin; overlay.field_rotation_anchor = layout.rotation_anchor;
    overlay.field_guides = layout.guides; overlay.field_handle_count = static_cast<std::uint8_t>(layout.count);
    constexpr std::array symbols{HandleSymbol::none, HandleSymbol::rotation,
        HandleSymbol::width, HandleSymbol::height, HandleSymbol::radius, HandleSymbol::size_xy, HandleSymbol::height};
    for (std::size_t i = 0; i < layout.count; ++i) {
      overlay.field_handles[i] = layout.controls[i];
      overlay.field_symbols[i] = symbols[static_cast<std::size_t>(layout.kinds[i])];
      overlay.field_handle_square[i] = layout.square[i];
      const auto handle = layout.kinds[i] == FieldCanvasHandle::size ? TransformHandle::field_size :
          static_cast<TransformHandle>(unsigned(TransformHandle::field_position) + unsigned(layout.kinds[i]));
      if (hovered_handle_ == handle) overlay.field_hovered_handle = static_cast<std::uint8_t>(i + 1);
    }
    return overlay;
  }
  const auto* value = std::get_if<core::GraphGeometryPtr>(&*preview->value);
  if (!value || !*value) return handles;
  if (graph_preview_generation_ != preview->generation) {
    auto path = std::make_shared<core::CanonicalPath>();
    const auto owner_world = editor_.session.displayed_document().world_matrix(preview->node.graph.owner).value_or(core::AffineTransform{});
    for (const auto& member : (*value)->members) if (member.path) {
      if (path->elements.size() + member.path->elements.size() > 200000) break;
      const auto world = core::transform_canonical_path(member.path, core::compose(owner_world, member.local_matrix));
      path->elements.insert(path->elements.end(), world->elements.begin(), world->elements.end());
    }
    graph_preview_path_ = std::move(path); graph_preview_generation_ = preview->generation;
  }
  auto overlay = handles ? std::move(*handles) : base_canvas_overlay();
  overlay.graph_preview = graph_preview_path_;
  return overlay;
}

void ProductCanvas::select_graph_appearance_node_at(QPointF view, const core::Uuid& object) {
  const auto& document = editor_.session.document();
  const auto projection = current_projection();
  const auto world = projection.view_to_world({view.x(), view.y()});
  // The topmost shape of `object` under the click, and the node it takes its look from.
  core::Uuid node;
  for (const auto* item : editor_.frame.hit_order(world)) {
    const auto& carrier = item->source.empty() ? item->owner : item->source;
    if (carrier != object || !editor_.frame.hits(*item, world, 3.0 / projection.scale)) continue;
    node = item->graph_fill_appearance.empty() ? item->graph_stroke_appearance : item->graph_fill_appearance;
    break;
  }
  const auto selected = editor_.session.selected_effect();
  const auto* member = node.empty() ? nullptr : core::graph_appearance_member(document, object, node);
  if (!member) {
    // A shape with the object's own look: a Set Appearance node of this object lets go.
    // The node is the object's own, or sits inside a Node Group the object's graph places.
    const auto* held = selected && core::graph_member_holder_shows_on(document, selected->definition, object)
        ? core::graph_appearance_member(document, selected->definition, selected->effect) : nullptr;
    if (!held || held->type != core::EffectType::set_appearance) return;
    (void)editor_.session.select_effect(std::nullopt);
    changed_();
    return;
  }
  // A node inside a Node Group: its fills and strokes belong to the group's definition, and the
  // Node Graph panel opens the group at the placement the shape came through.
  const auto holder = core::graph_member_holder(document, object, node);
  const core::EffectSelection target{holder.owner, holder.node};
  if (selected == target || !editor_.session.select_effect(target).ok) return;
  if (!holder.placement.tag.empty() && node_graph_selection()) node_graph_selection()(holder.placement, holder.node);
  changed_();
}

std::optional<core::AppearanceTarget> ProductCanvas::graph_appearance_target(
    const core::DrawItem& item, core::AppearanceEntryKind kind) const {
  const auto& node = kind == core::AppearanceEntryKind::fill ? item.graph_fill_appearance : item.graph_stroke_appearance;
  const auto& carrier = item.source.empty() ? item.owner : item.source;
  if (node.empty()) return std::nullopt;
  if (!core::graph_appearance_member(editor_.session.document(), carrier, node)) {
    // Geometry read with Source Look draws with the look of the object the mark names.
    if (node == carrier || !editor_.session.document().appearance.appearance_of(node)) return std::nullopt;
    return core::AppearanceTarget{core::AppearanceOwnerKind::base, node};
  }
  const auto holder = core::graph_member_holder(editor_.session.document(), carrier, node);
  return core::AppearanceTarget{core::AppearanceOwnerKind::graph_node, holder.owner, holder.node};
}

std::optional<core::AppearanceTarget> ProductCanvas::appearance_drop_entries_at(
    QPointF point, core::AppearanceEntryKind kind) const {
  const auto projection = current_projection();
  const auto world = projection.view_to_world({point.x(), point.y()});
  for (const auto* item : editor_.frame.hit_order(world)) {
    if (!editor_.frame.hits(*item, world, 3.0 / projection.scale)) continue;
    if (auto styled = graph_appearance_target(*item, kind)) return styled;
    // DrawItem::owner is the authoritative drawable that produced the pixels (see
    // appearance_drop_target_at).
    if (editor_.session.document().appearance.appearance_of(item->owner))
      return core::AppearanceTarget{core::AppearanceOwnerKind::base, item->owner};
  }
  return std::nullopt;
}
} // namespace vecto::ui::windows
