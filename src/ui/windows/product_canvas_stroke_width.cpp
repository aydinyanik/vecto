#include "product_canvas.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/corner_pin.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "../system_cursor.hpp"

namespace vecto::ui::windows {

std::optional<core::AppearanceEntrySelection> ProductCanvas::stroke_width_target_for(
    const core::DrawItem& draw, const core::Uuid& owner) const {
  std::optional<core::AppearanceEntrySelection> fallback;
  const auto consider = [&](const core::AppearanceEntrySelection& selection) {
    const auto* entries = editor_.session.displayed_document().appearance.appearance_entries(selection.target);
    if (!entries) return false;
    const auto entry = std::ranges::find(*entries, selection.entry, &core::AppearanceEntry::id);
    if (entry == entries->end() || entry->kind != core::AppearanceEntryKind::stroke || !entry->enabled)
      return false;
    if (!fallback) fallback = selection;
    return selection == appearance_entry_selection_;
  };
  // Keep the ordinary base Stroke fallback, while honoring an explicitly selected Style row.
  const core::AppearanceTarget base{core::AppearanceOwnerKind::base, owner};
  if (const auto* entries = editor_.session.displayed_document().appearance.appearance_entries(base))
    for (const auto& entry : *entries)
      if (consider({base, entry.id})) return core::AppearanceEntrySelection{base, entry.id};
  const auto evaluated = [&](const core::EvaluatedAppearanceEntry& entry) {
    const auto selection = appearance_entry_owner(draw, entry, owner);
    return selection && consider(*selection) ? selection : std::nullopt;
  };
  for (const auto& entry : draw.appearance_program)
    if (const auto selected = evaluated(entry)) return selected;
  for (const auto& style : draw.style_program)
    for (const auto& entry : style.entries)
      if (const auto selected = evaluated(entry)) return selected;
  return fallback;
}

void ProductCanvas::activate_stroke_width_tool() {
  deactivate_primitive_tool();
  (void)editor_.point_tags.set_point_tag_editing(false);
  artistic_text_tool_active_ = false;
  point_cloud_tool_active_ = false; paint_field_tool_active_ = false;
  cancel_pencil_tool_state();
  blend_tool_active_ = false;
  blend_spine_pick_.reset();
  blend_sources_.clear();
  gradient_tool_active_ = false;
  shape_builder_tool_active_ = false;
  shape_builder_plan_.reset();
  shape_builder_selected_.clear();
  shape_builder_hovered_.reset();
  shape_builder_gesture_active_ = false;
  pen_tool_active_ = false;
  pen_hover_view_.reset();
  (void)editor_.paths.deactivate_pen();
  text_tool_active_ = false;
  node_tool_active_ = false;
  corner_tool_active_ = false;
  selected_path_component_.reset();
  stroke_width_tool_active_ = true;
  setCursor(system_cursor(Qt::CrossCursor));
  setFocus(Qt::ShortcutFocusReason);
  setAccessibleDescription(QStringLiteral(
      "Stroke Width tool active; drag a curve to add or edit a universal variable-width Stroke point. Alt edits one side and Shift locks its position."));
  status_changed_(QStringLiteral(
      "Stroke Width · drag any curve · Alt edits one side · Shift locks position"));
  update_overlays();
  changed_();
}

bool ProductCanvas::begin_stroke_width_drag(
    QPointF view, Qt::KeyboardModifiers modifiers) {
  const auto clicked = current_projection().view_to_world({view.x(), view.y()});
  const core::DrawItem* hit{};
  std::optional<core::Point> picked;  // the click with the hit's Corner Pins undone
  const auto cutters = knife_edit_items();
  for (const auto& item : cutters)
    if ((picked = core::pick_draw_item(item, clicked,
        8.0 / std::max(1.0e-9, current_projection().scale)))) { hit = &item; break; }
  if (!hit) for (const auto* item : editor_.frame.hit_order(clicked)) {
    if (!item->path || !item->paint_visible ||
        !(picked = editor_.frame.hit_test(*item, clicked,
            8.0 / std::max(1.0e-9, current_projection().scale)))) continue;
    hit = item;
    break;
  }
  if (!hit || !hit->path || !picked) {
    status_changed_(QStringLiteral("Stroke Width · no curve under pointer"));
    return false;
  }
  core::Uuid owner = hit->owner;
  if (hit->perspective_source_path && !hit->source.text().empty()) owner = hit->source;
  if (!editor_.session.displayed_document().appearance.appearance_of(owner) && !hit->source.text().empty())
    owner = hit->source;
  if (!editor_.session.displayed_document().appearance.appearance_of(owner)) {
    status_changed_(QStringLiteral("Stroke Width · selected output has no editable appearance"));
    return false;
  }
  // Pinned artwork is edited where it is drawn: the curve point under the pick, and so is each drag sample.
  const auto world = *picked;
  auto pins = world.x != clicked.x || world.y != clicked.y ? editor_.frame.pins_of(*hit) : core::CornerPinChain{};
  const auto hit_world = hit->world_matrix;
  const auto inverse_world = core::inverse(hit_world);
  if (!inverse_world) return false;
  const auto plane_mapping = hit->perspective_source_to_world;
  const auto source_inverse = plane_mapping ? plane_mapping->inverted() : std::nullopt;
  const auto source_point = source_inverse ? source_inverse->map(world) :
      std::optional{core::transform_point(*inverse_world, world)};
  if (!source_point) return false;
  const auto local = *source_point;
  auto table = geometry::build_arc_length_table(
      *(hit->perspective_source_path ? hit->perspective_source_path : hit->path), core::EvaluationQuality::preview);
  auto location = nearest_width_location(table, local);
  if (location.distance_squared == std::numeric_limits<double>::max()) return false;

  auto selected = stroke_width_target_for(*hit, owner);
  std::vector<core::PathPressureKnot> pressure_profile;
  if (selected) if (const auto* pressure = stroke_width_pressure_profile(*hit, *selected))
    pressure_profile = *pressure;
  (void)editor_.session.set_selection(owner);
  if (!editor_.session.begin_transaction("Edit Stroke Width").ok) return false;
  if (!selected) {
    const core::AppearanceTarget target{core::AppearanceOwnerKind::base, owner};
    const auto added = editor_.appearance.add_appearance_entry(
        target, core::AppearanceEntryKind::stroke);
    if (!added.ok) {
      (void)editor_.session.cancel_transaction();
      return false;
    }
    // add_appearance_entry reports success without returning the ID. The
    // transaction appends when no explicit index is supplied.
    selected = core::AppearanceEntrySelection{
        target, editor_.session.displayed_document().appearance.appearance_entries(target)->back().id};
    if (const auto* path = editor_.session.displayed_document().find_path(owner))
      pressure_profile = path->pressure_profile;
  }
  const auto selection = *selected;
  const auto* entries = editor_.session.displayed_document().appearance.appearance_entries(selection.target);
  const auto stroke = std::ranges::find(*entries, selection.entry, &core::AppearanceEntry::id);
  auto profile = stroke->stroke_width_profile;
  const auto source_contour = table.contours[location.contour].source_contour;
  // Match the rendered scope. Copying a shared sampled knot into a contour-local
  // knot here would bake its sample and detach the handle from its retained tracks.
  // Without shared knots, a multi-contour base Stroke starts a profile for only the
  // contour under the pointer (drawing-tools.md); linked Styles stay shared.
  const bool first_contour_profile = !source_contour.empty() && table.contours.size() > 1 &&
      selection.target.kind == core::AppearanceOwnerKind::base &&
      std::ranges::none_of(profile, [](const auto& point) { return point.contour.empty(); });
  const auto contour = core::has_contour_width_profile(profile, source_contour) || first_contour_profile
      ? source_contour : core::Uuid{};
  bool profile_changed = false;
  std::optional<core::Uuid> knot;
  int side = 0;
  double nearest_handle_squared = 10.0 * 10.0;
  const auto projection = current_projection();
  const auto picked_view = projection.world_to_view(world);
  for (const auto& candidate : profile) {
    if (candidate.contour != contour) continue;
    const auto coordinate = geometry::path_coordinate_at(
        table, location.contour, candidate.position);
    auto tangent = geometry::path_tangent_at(
        table, location.contour, candidate.position);
    double length = std::hypot(tangent.x, tangent.y);
    if (length <= 1.0e-12) { tangent = {1.0, 0.0}; length = 1.0; }
    const core::Point normal{-tangent.y / length, tangent.x / length};
    const double pressure = 1.0 + (pressure_at(pressure_profile, candidate.position) - 1.0) *
        stroke->stroke_pressure_influence;
    const double left = stroke->stroke_width * 0.5 * candidate.left * pressure;
    const double right = stroke->stroke_width * 0.5 * candidate.right * pressure;
    const std::array<std::pair<core::Point, int>, 3> handles{{
        {coordinate.point, 2},
        {{coordinate.point.x + normal.x * left,
          coordinate.point.y + normal.y * left}, 1},
        {{coordinate.point.x - normal.x * right,
          coordinate.point.y - normal.y * right}, -1}}};
    for (const auto& [handle, handle_side] : handles) {
      const auto handle_view = projection.world_to_view(
          plane_mapping ? plane_mapping->map(handle).value_or(world) : core::transform_point(hit_world, handle));
      const double dx = handle_view.x - picked_view.x;
      const double dy = handle_view.y - picked_view.y;
      const double distance_squared = dx * dx + dy * dy;
      if (distance_squared >= nearest_handle_squared) continue;
      nearest_handle_squared = distance_squared;
      knot = candidate.id;
      side = handle_side;
    }
  }
  if (!knot) {
    knot = core::make_uuid_v7();
    profile.push_back({*knot, location.u, 1.0, 1.0, contour});
    profile_changed = true;
  }
  if (profile_changed) {
    std::ranges::sort(profile, [](const auto& a, const auto& b) {
      return a.position != b.position ? a.position < b.position
                                      : a.id.text() < b.id.text();
    });
    core::AppearanceProperties properties;
    properties.stroke_width_profile = profile;
    const auto changed = editor_.appearance.set_appearance_properties(
        {selection}, properties, "Edit Stroke Width");
    if (!changed.ok) {
      (void)editor_.session.cancel_transaction();
      return false;
    }
  }
  snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
  active_snap_.reset();
  stroke_width_drag_ = StrokeWidthDrag{
      owner, selection, *knot, location.contour, hit_world,
      std::move(table), side, plane_mapping, std::move(pressure_profile), std::move(pins)};
  selected_stroke_width_knot_ = knot;
  update_overlays();
  changed_();
  grabMouse();
  return true;
}

void ProductCanvas::update_stroke_width_drag(
    QPointF view, Qt::KeyboardModifiers modifiers) {
  if (!stroke_width_drag_) return;
  const auto inverse = core::inverse(stroke_width_drag_->world);
  if (!inverse) return;
  // On pinned artwork the sample goes through the pins as pressed (the edit changes the pinned bounds),
  // before snapping, which then meets the unpinned geometry it targets.
  const auto pointer = stroke_width_drag_->pins.unpin(current_projection().view_to_world({view.x(), view.y()}));
  if (!pointer) return;
  const auto world = snap_handle_world(*pointer, modifiers & ~Qt::AltModifier, stroke_width_drag_->owner);
  const auto source_inverse = stroke_width_drag_->plane_mapping ? stroke_width_drag_->plane_mapping->inverted() : std::nullopt;
  const auto source_point = source_inverse ? source_inverse->map(world) : std::optional{core::transform_point(*inverse, world)};
  if (!source_point) return;
  const auto local = *source_point;
  auto location = nearest_width_location(
      stroke_width_drag_->table, local, stroke_width_drag_->contour);
  if (location.distance_squared == std::numeric_limits<double>::max()) return;
  const auto* entries = editor_.session.displayed_document().appearance.appearance_entries(
      stroke_width_drag_->selection.target);
  const auto entry = entries ? std::ranges::find(
      *entries, stroke_width_drag_->selection.entry, &core::AppearanceEntry::id)
      : std::vector<core::AppearanceEntry>::const_iterator{};
  if (!entries || entry == entries->end() || entry->stroke_width <= 1.0e-9) return;
  auto profile = entry->stroke_width_profile;
  const auto knot = std::ranges::find(
      profile, stroke_width_drag_->knot, &core::StrokeWidthKnot::id);
  if (knot == profile.end()) return;
  if (!modifiers.testFlag(Qt::ShiftModifier)) knot->position = location.u;
  else {
    location.point = geometry::path_coordinate_at(stroke_width_drag_->table,
        stroke_width_drag_->contour, knot->position).point;
    location.tangent = geometry::path_tangent_at(stroke_width_drag_->table,
        stroke_width_drag_->contour, knot->position);
  }
  auto tangent = location.tangent;
  double tangent_length = std::hypot(tangent.x, tangent.y);
  if (tangent_length <= 1.0e-12) { tangent = {1.0, 0.0}; tangent_length = 1.0; }
  const core::Point normal{-tangent.y / tangent_length,
                           tangent.x / tangent_length};
  const core::Point delta{local.x - location.point.x,
                          local.y - location.point.y};
  const double signed_distance = delta.x * normal.x + delta.y * normal.y;
  const double pressure = 1.0 + (pressure_at(stroke_width_drag_->pressure_profile, knot->position) - 1.0) *
      entry->stroke_pressure_influence;
  if (stroke_width_drag_->side != 2 && pressure > 1.0e-9) {
    const double multiplier = std::clamp(
        2.0 * std::abs(signed_distance) / (entry->stroke_width * pressure),
        0.0, 1000000.0);
    if (stroke_width_drag_->side > 0) {
      knot->left = multiplier;
    } else if (stroke_width_drag_->side < 0) {
      knot->right = multiplier;
    } else if (modifiers.testFlag(Qt::AltModifier)) {
      if (signed_distance >= 0.0) knot->left = multiplier;
      else knot->right = multiplier;
    } else {
      knot->left = multiplier;
      knot->right = multiplier;
    }
  }
  std::ranges::sort(profile, [](const auto& a, const auto& b) {
    return a.position != b.position ? a.position < b.position
                                    : a.id.text() < b.id.text();
  });
  core::AppearanceProperties properties;
  properties.stroke_width_profile = std::move(profile);
  if (editor_.appearance.set_appearance_properties(
          {stroke_width_drag_->selection}, properties,
          "Edit Stroke Width").ok) {
    notify_value_preview();
  }
}

void ProductCanvas::finish_stroke_width_drag(QPointF view, Qt::KeyboardModifiers modifiers) {
  if (!stroke_width_drag_) return;
  update_stroke_width_drag(view, modifiers);
  active_snap_.reset();
  stroke_width_drag_.reset();
  releaseMouse();
  (void)editor_.session.commit_transaction();
  submit_scene_and_overlays();
  changed_();
}

void ProductCanvas::cancel_stroke_width_drag() {
  if (!stroke_width_drag_) return;
  active_snap_.reset();
  stroke_width_drag_.reset();
  releaseMouse();
  (void)editor_.session.cancel_transaction();
  submit_scene_and_overlays();
  changed_();
}

bool ProductCanvas::append_stroke_width_overlay(
    renderer::CanvasOverlay& overlay) const {
  if (!stroke_width_tool_active_ || !editor_.session.selection().primary) return false;
  const auto cutters = knife_edit_items();
  std::vector<const core::DrawItem*> draws;
  for (const auto& cutter : cutters) draws.push_back(&cutter);
  if (draws.empty()) {
    const auto owner = *editor_.session.selection().primary;
    for (const auto& item : editor_.frame.scene().items)
      if (item.path && (item.owner == owner || item.source == owner)) { draws.push_back(&item); break; }
  }
  for (const auto* draw : draws) {
  const auto owner = cutters.empty() ? *editor_.session.selection().primary : draw->source;
  const auto selection = stroke_width_target_for(*draw, owner);
  if (!selection) continue;
  const auto* entries = editor_.session.displayed_document().appearance.appearance_entries(selection->target);
  if (!entries) continue;
  const auto stroke = std::ranges::find(*entries, selection->entry, &core::AppearanceEntry::id);
  if (stroke == entries->end()) continue;
  auto table = geometry::build_arc_length_table(
      *(draw->perspective_source_path ? draw->perspective_source_path : draw->path), core::EvaluationQuality::interactive);
  if (table.contours.empty()) continue;
  const auto* pressure_profile = stroke_width_pressure_profile(*draw, *selection);
  for (std::size_t contour = 0; contour < table.contours.size(); ++contour) {
    if (table.contours[contour].length <= 1.0e-9) continue;
    const auto source = table.contours[contour].source_contour;
    const auto scope = core::has_contour_width_profile(stroke->stroke_width_profile, source) ? source : core::Uuid{};
    for (const auto& knot : stroke->stroke_width_profile) {
      if (knot.contour != scope) continue;
      const auto coordinate = geometry::path_coordinate_at(
          table, contour, knot.position);
      auto tangent = geometry::path_tangent_at(table, contour, knot.position);
      double length = std::hypot(tangent.x, tangent.y);
      if (length <= 1.0e-12) { tangent = {1.0, 0.0}; length = 1.0; }
      const core::Point normal{-tangent.y / length, tangent.x / length};
      const double pressure = pressure_profile
          ? 1.0 + (pressure_at(*pressure_profile, knot.position) - 1.0) *
                stroke->stroke_pressure_influence
          : 1.0;
      const double left = stroke->stroke_width * 0.5 * knot.left * pressure;
      const double right = stroke->stroke_width * 0.5 * knot.right * pressure;
      const core::Point left_local{coordinate.point.x + normal.x * left,
                                   coordinate.point.y + normal.y * left};
      const core::Point right_local{coordinate.point.x - normal.x * right,
                                    coordinate.point.y - normal.y * right};
      const auto map = [&](core::Point p) { return draw->perspective_source_to_world
          ? draw->perspective_source_to_world->map(p) : std::optional{core::transform_point(draw->world_matrix, p)}; };
      const auto center_world = map(coordinate.point), left_world = map(left_local), right_world = map(right_local);
      if (!center_world || !left_world || !right_world) continue;
      overlay.stroke_width_points.push_back({
          *center_world, *left_world, *right_world,
          selected_stroke_width_knot_ == knot.id});
    }
  }
  }
  overlay.show_stroke_width = !overlay.stroke_width_points.empty();
  return overlay.show_stroke_width;
}

bool ProductCanvas::delete_selected_stroke_width_knot() {
  if (!selected_stroke_width_knot_ || !editor_.session.selection().primary) return false;
  const auto owner = *editor_.session.selection().primary;
  const auto& items = editor_.frame.scene().items;
  const auto draw = std::ranges::find_if(items, [&](const auto& item) {
    return item.path && (item.owner == owner || item.source == owner);
  });
  if (draw == items.end()) return false;
  const auto selection = stroke_width_target_for(*draw, owner);
  if (!selection) return false;
  const auto* entries = editor_.session.displayed_document().appearance.appearance_entries(selection->target);
  if (!entries) return false;
  const auto stroke = std::ranges::find(*entries, selection->entry, &core::AppearanceEntry::id);
  if (stroke == entries->end()) return false;
  auto profile = stroke->stroke_width_profile;
  const auto old_size = profile.size();
  std::erase_if(profile, [&](const auto& knot) {
    return knot.id == *selected_stroke_width_knot_;
  });
  if (profile.size() == old_size) return false;
  core::AppearanceProperties properties;
  properties.stroke_width_profile = std::move(profile);
  const auto result = editor_.appearance.set_appearance_properties(
      {*selection}, properties, "Delete Stroke Width Point");
  if (result.ok) {
    selected_stroke_width_knot_.reset();
    submit_scene_and_overlays(); changed_();
  } else status_changed_(QString::fromStdString(result.message));
  return result.ok;
}

bool ProductCanvas::show_text_geometry_animation_menu(QPointF view, QPoint global) {
  if (editor_.session.selection().ordered.size() != 1 || !editor_.session.selection().primary) return false;
  const auto owner = *editor_.session.selection().primary;
  const auto* text = editor_.session.displayed_document().find_text(owner);
  if (!text) return false;
  const bool frame = !text->path_binding && text->layout_mode == core::TextLayoutMode::area;
  bool start = false;
  std::vector<core::AnimationPropertyAddress> addresses;
  if (frame) {
    if (editor_.tools.canvas_resize_mode() != core::CanvasResizeMode::shape ||
        !shape_resize_warning(editor_.session.displayed_document()).isEmpty()) return false;
    const auto points = transform_handle_points();
    std::size_t nearest = 8; double distance = 9.0;
    for (std::size_t i = 0; i < 8; ++i) if (const auto d = QLineF(view, points[i]).length(); d <= distance) {
      nearest = i; distance = d;
    }
    if (nearest == 8) return false;
    if (nearest != 1 && nearest != 5) addresses.push_back({owner, std::string(core::kTextFrameWidth)});
    if (nearest != 3 && nearest != 7) addresses.push_back({owner, std::string(core::kTextFrameHeight)});
  } else {
    if (!artistic_text_tool_active_ || !text->path_binding) return false;
    const auto layout = artistic_text_handle_layout();
    if (!layout.valid) return false;
    const auto projection = current_projection();
    const auto distance = [&](core::Point point) {
      const auto p = projection.world_to_view(point);
      return QLineF(view, QPointF{p.x, p.y}).length();
    };
    const double first = distance(layout.start), last = distance(layout.end);
    if (std::min(first, last) > 22.0) return false;
    start = (first <= last) != text->path_binding->flip_direction;
    addresses.push_back({owner, std::string(start ? core::kTextPathStart : core::kTextPathEnd)});
  }
  const bool enabled = std::ranges::all_of(addresses, [this](const auto& address) {
    return core::animation_component_editable(editor_.session.document(), address);
  });
  QMenu menu(this); menu.setObjectName(frame ? QStringLiteral("areaTextFrameMenu") : QStringLiteral("artisticTextRangeMenu"));
  auto* status = new QLabel(frame ? QStringLiteral("Text Frame") :
      start ? QStringLiteral("Curve Start") : QStringLiteral("Curve End"), &menu);
  status->setObjectName(frame ? QStringLiteral("areaTextFrameAnimationState") : QStringLiteral("artisticTextRangeAnimationState"));
  auto* row = new QWidgetAction(&menu); row->setDefaultWidget(status); menu.addAction(row);
  const auto changed = [this] { submit_scene_and_overlays(); changed_(); };
  auto* binding = bind_authored_key(editor_, {.animatable = true,
      .label = status->text(), .addresses = [addresses] { return addresses; }},
      changed, failed_, status, &menu);
  binding->refresh();
  append_path_point_animation_menu(menu, this, enabled,
      [this, addresses] { return editor_.timeline.component_animation_command(addresses, core::ComponentKeyCommand::set); },
      changed, failed_);
  if (frame) menu.findChild<QAction*>(QStringLiteral("pathPointSetKey"))->setText(QStringLiteral("Set Key on Frame"));
  const auto command = [&](QString label, core::ComponentKeyCommand kind) {
    auto* action = menu.addAction(label); action->setEnabled(enabled);
    connect(action, &QAction::triggered, this, [this, addresses, kind, changed] {
      ui::run_field_menu_command(this, this, [this, addresses, kind, changed] {
        const auto result = editor_.timeline.component_animation_command(addresses, kind);
        if (result.ok) changed(); else failed_(QString::fromStdString(result.message));
      });
    });
  };
  command(frame ? QStringLiteral("Remove Frame Key") : QStringLiteral("Remove Range Key"), core::ComponentKeyCommand::clear_key);
  command(frame ? QStringLiteral("Remove Frame Animation") : QStringLiteral("Remove Range Animation"), core::ComponentKeyCommand::clear_track);
  // A drawn area has no universal default size. Restore its authored dimensions
  // through ordinary edits, retaining enabled tracks and unrelated channels.
  auto* reset = menu.addAction(frame ? QStringLiteral("Restore Authored Frame") : QStringLiteral("Reset to Default"));
  reset->setObjectName(frame ? QStringLiteral("areaTextFrameReset") : QStringLiteral("artisticTextRangeReset")); reset->setEnabled(enabled);
  connect(reset, &QAction::triggered, this, [this, owner, start, frame, addresses, changed] {
    ui::run_field_menu_command(this, this, [this, owner, start, frame, addresses, changed] {
      if (editor_.session.selection().ordered != std::vector<core::Uuid>{owner}) return;
      std::vector<core::PropertyEdit> edits;
      for (const auto& address : addresses) {
        if (frame) {
          const auto base = core::animation_base_value(editor_.session.document(), owner, address.property);
          if (!base || !std::holds_alternative<double>(*base)) return;
          edits.push_back({address.property, std::get<double>(*base)});
        } else edits.push_back({address.property, start ? 0.0 : 1.0});
      }
      const auto result = editor_.properties.set_properties(edits, frame ? "Restore Authored Text Frame" : "Reset Artistic Text Range");
      if (result.ok) changed(); else failed_(QString::fromStdString(result.message));
    });
  });
  menu.exec(global);
  return true;
}

}  // namespace vecto::ui::windows
