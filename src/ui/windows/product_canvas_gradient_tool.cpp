#include "product_canvas.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/deformer_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

std::optional<core::AppearanceEntrySelection> ProductCanvas::appearance_entry_owner(
    const core::DrawItem& draw, const core::EvaluatedAppearanceEntry& entry,
    const core::Uuid& selection_owner) const {
  if (entry.tag) return core::AppearanceEntrySelection{
      {core::AppearanceOwnerKind::style_definition, entry.definition}, entry.entry};
  // A Rasterize node's fill lives in its object's graph.
  if (rasterize_member_selected()) {
    const auto target = core::appearance_target_holding(editor_.session.document(), draw.owner, entry.entry.text());
    if (target.kind != core::AppearanceOwnerKind::graph_node) return std::nullopt;
    return core::AppearanceEntrySelection{target, entry.entry};
  }
  for (const auto& owner : {selection_owner, draw.owner, draw.source}) {
    if (owner.text().empty()) continue;
    const core::AppearanceTarget target{core::AppearanceOwnerKind::base, owner};
    const auto* entries = editor_.session.document().appearance.appearance_entries(target);
    if (entries && std::ranges::find(*entries, entry.entry,
                                    &core::AppearanceEntry::id) != entries->end())
      return core::AppearanceEntrySelection{target, entry.entry};
  }
  return std::nullopt;
}

std::optional<ProductCanvas::GradientTarget> ProductCanvas::gradient_target_for(
    const core::DrawItem& draw, const core::Uuid& selection_owner) const {
  std::optional<GradientTarget> gradient, fallback;
  const auto consider = [&](const core::EvaluatedAppearanceEntry& entry)
      -> std::optional<GradientTarget> {
    if (entry.kind != core::AppearanceEntryKind::fill && entry.kind != core::AppearanceEntryKind::stroke)
      return std::nullopt;
    const auto selection = appearance_entry_owner(draw, entry, selection_owner);
    if (!selection) return std::nullopt;
    const auto source = draw.source.text().empty() ? draw.owner : draw.source;
    const auto plane = core::perspective_ancestor(editor_.session.displayed_document(), source, core::PerspectiveRole::plane);
    std::optional<core::ProjectiveTransform> plane_mapping;
    if (plane) if (const auto mapping = core::perspective_plane_mapping(editor_.session.displayed_document(), *plane))
      plane_mapping = core::compose(mapping->source_world_to_world, core::projective(entry.mapping_world));
    const GradientTarget target{*selection, draw.owner, entry.material.type,
        entry.material.mapping_space, entry.mapping_bounds, entry.mapping_world, plane_mapping,
        entry.kind==core::AppearanceEntryKind::stroke,entry.material.noise.mapping,draw.owner};
    // Explicit row selection wins even for Solid/SDF, which have no axis handles.
    if (selection == appearance_entry_selection_) return target;
    // An unselected Stroke must not replace the ordinary Fill tool fallback.
    if(target.stroke) return std::nullopt;
    if (!gradient && is_canvas_gradient_type(target.type)) gradient = target;
    if (!fallback) fallback = target;
    return std::nullopt;
  };
  for (const auto& entry : draw.appearance_program)
    if (auto target = consider(entry)) return target;
  for (const auto& style : draw.style_program)
    for (const auto& entry : style.entries)
      if (auto target = consider(entry)) return target;
  return gradient ? gradient : fallback;
}

bool ProductCanvas::rasterize_member_selected() const {
  const auto effect = editor_.session.selected_effect();
  return effect && editor_.session.selection().primary == effect->definition &&
      core::graph_appearance_member(editor_.session.document(), effect->definition, effect->effect);
}

const std::vector<core::DrawItem>& ProductCanvas::gradient_draw_items() const {
  if (!rasterize_member_selected()) return editor_.frame.scene().items.view();
  static const std::vector<core::DrawItem> none;
  const auto effect = *editor_.session.selected_effect();
  for (const auto& item : editor_.frame.scene().items) {
    if (item.owner != effect.definition) continue;
    for (const auto& style : item.style_program)
      for (const auto& member : style.effects)
        if (member.effect == effect.effect && member.image_source_scene) return member.image_source_scene->items.view();
  }
  return none;
}

std::optional<QPointF> ProductCanvas::material_gradient_handle_view() const {
  const auto overlay = current_renderer_overlay();
  if (!overlay || !overlay->show_material_gradient) return std::nullopt;
  const auto origin = current_projection().world_to_view(overlay->material_gradient_origin);
  return QPointF(origin.x, origin.y);
}

std::optional<ProductCanvas::GradientTarget> ProductCanvas::selected_gradient_target() const {
  if (!editor_.session.selection().primary || editor_.session.selection().ordered.size() != 1U)
    return std::nullopt;
  const auto selected = *editor_.session.selection().primary;
  std::optional<GradientTarget> fallback;
  for (const auto& draw : gradient_draw_items()) {
    if (draw.owner != selected && draw.source != selected &&
        std::ranges::find(draw.modifiers, selected) == draw.modifiers.end()) continue;
    if (const auto target = gradient_target_for(draw, selected)) {
      if (target->selection == appearance_entry_selection_) return target;
      if (!fallback) fallback = target;
    }
  }
  return fallback;
}

const core::EvaluatedAppearanceEntry* ProductCanvas::material_gradient_entry(
    const core::DrawItem& draw) const {
  if (!editor_.session.selection().primary) return nullptr;
  bool found_selection{};
  const auto find = [&](const auto& entries, bool selected_only) -> const core::EvaluatedAppearanceEntry* {
    for (const auto& entry : entries) {
      if (selected_only) {
        if (!appearance_entry_selection_ || entry.entry != appearance_entry_selection_->entry ||
            appearance_entry_owner(draw, entry, *editor_.session.selection().primary) != appearance_entry_selection_) continue;
        found_selection = true;
      }
      const bool mapped = entry.kind == core::AppearanceEntryKind::fill ||
          (entry.kind == core::AppearanceEntryKind::stroke && entry.path_length_material);
      if (mapped && is_canvas_gradient_type(entry.material.type) &&
           entry.material.type != core::FillMaterialType::sdf_gradient) return &entry;
    }
    return nullptr;
  };
  for (const bool selected_only : {true, false}) {
    if (const auto* entry = find(draw.appearance_program, selected_only)) return entry;
    for (const auto& style : draw.style_program)
      if (const auto* entry = find(style.entries, selected_only)) return entry;
    if (found_selection) return nullptr;
  }
  return nullptr;
}

std::optional<ProductCanvas::GradientTarget> ProductCanvas::gradient_target_at(QPointF view) const {
  const auto projection = current_projection();
  const auto world = projection.view_to_world({view.x(), view.y()});
  for (const auto* item : editor_.frame.hit_order(world)) {
    if (!editor_.frame.hits(*item, world, 3.0 / projection.scale)) continue;
    const auto selection_owner = editor_.evaluation.canvas_selection_owner(*item);
    if (editor_.session.document().effective_lock(selection_owner, core::LockScope::selection))
      return std::nullopt;
    auto target = gradient_target_for(*item, selection_owner);
    if (target) target->draw_owner = selection_owner;
    return target;
  }
  return std::nullopt;
}

core::FillMaterialType ProductCanvas::gradient_tool_type() const {
  if (const auto target = selected_gradient_target();
      target && is_canvas_gradient_type(target->type)) return target->type;
  return gradient_tool_type_;
}

std::optional<core::AppearanceEntrySelection> ProductCanvas::gradient_tool_selection() const {
  if (const auto target = selected_gradient_target()) return target->selection;
  return std::nullopt;
}

std::optional<core::FillMaterialIntent> ProductCanvas::gradient_tool_material() const {
  const auto selection = gradient_tool_selection();
  if (!selection) return std::nullopt;
  const auto* entries = editor_.session.displayed_document().appearance.appearance_entries(selection->target);
  if (!entries) return std::nullopt;
  const auto found = std::ranges::find(*entries, selection->entry,
                                       &core::AppearanceEntry::id);
  if(found==entries->end()) return std::nullopt;
  if(found->kind==core::AppearanceEntryKind::stroke)
    return found->path_length_material?std::optional{core::path_gradient_paint(*found->path_length_material)}:std::nullopt;
  return found->material;
}

bool ProductCanvas::gradient_tool_targets_stroke() const {
  const auto target=selected_gradient_target();
  return target && target->stroke;
}

core::ActionResult ProductCanvas::set_gradient_tool_properties(
    const core::MaterialProperties& properties,std::string label) {
  const auto target=selected_gradient_target();
  if(!target) return {false,"Select a Fill or Stroke gradient"};
  return target->stroke?editor_.appearance.set_path_gradient_properties({target->selection},properties):
      editor_.appearance.set_material_properties({target->selection},properties,std::move(label));
}

core::ActionResult ProductCanvas::edit_gradient_tool_type(
    const core::AppearanceEntrySelection& selection,core::FillMaterialType type) {
  const auto* entries=editor_.session.document().appearance.appearance_entries(selection.target);
  if(!entries) return {false,"Gradient appearance is missing"};
  const auto found=std::ranges::find(*entries,selection.entry,&core::AppearanceEntry::id);
  if(found==entries->end()) return {false,"Gradient appearance is missing"};
  if(found->kind!=core::AppearanceEntryKind::stroke) return editor_.appearance.set_fill_material_type({selection},type);
  std::optional<core::PathGradientMode> mode;
  for(const auto candidate:{core::PathGradientMode::linear,core::PathGradientMode::radial,
      core::PathGradientMode::conic,core::PathGradientMode::diamond,core::PathGradientMode::noise,
      core::PathGradientMode::along_curve,core::PathGradientMode::index})
    if(core::path_gradient_material_type(candidate)==type) mode=candidate;
  if(!mode) return {false,"This gradient type is unavailable for Stroke"};
  if(!found->path_length_material) return editor_.appearance.set_path_gradient_mode({selection},*mode,true);
  core::MaterialProperties properties; properties.path_mode=*mode; properties.path_enabled=true;
  return editor_.appearance.set_path_gradient_properties({selection},properties);
}

bool ProductCanvas::set_appearance_tool_selection(
    std::optional<core::AppearanceEntrySelection> selection) {
  if (selection == appearance_entry_selection_) return false;
  retire_freeform_editing();
  if (gradient_type_preview_) cancel_gradient_tool_type_preview();
  appearance_entry_selection_ = std::move(selection);
  selected_stroke_width_knot_.reset();
  if (const auto target = selected_gradient_target();
      target && is_canvas_gradient_type(target->type)) gradient_tool_type_ = target->type;
  if(gradient_tool_targets_stroke() && (gradient_tool_type_==core::FillMaterialType::sdf_gradient || gradient_tool_type_==core::FillMaterialType::freeform_gradient))
    gradient_tool_type_=core::FillMaterialType::linear_gradient;
  hovered_material_gradient_handle_.reset();
  return true;
}

void ProductCanvas::set_gradient_tool_type(core::FillMaterialType type) {
  if (type == core::FillMaterialType::unknown) return;
  if(gradient_tool_targets_stroke() && (type==core::FillMaterialType::sdf_gradient || type==core::FillMaterialType::freeform_gradient)) return;
  if (gradient_type_preview_) cancel_gradient_tool_type_preview();
  gradient_tool_type_ = type;
  const auto target = selected_gradient_target();
  if (target && target->type != type) {
    const auto result = edit_gradient_tool_type(target->selection,type);
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else submit_scene();
  }
  update_overlays();
  changed_();
}

void ProductCanvas::preview_gradient_tool_type(core::FillMaterialType type) {
  if (type == core::FillMaterialType::unknown) return;
  if(gradient_tool_targets_stroke() && (type==core::FillMaterialType::sdf_gradient || type==core::FillMaterialType::freeform_gradient)) return;
  if (!gradient_type_preview_) {
    const auto target = selected_gradient_target();
    // Along Curve maps to Solid paint, but choosing it on a solid Stroke must
    // still create its path material instead of looking like an unchanged mode.
    const auto applied_type = target && target->stroke && !gradient_tool_material()
        ? core::FillMaterialType::unknown
        : target ? target->type : core::FillMaterialType::solid;
    gradient_type_preview_ = GradientTypePreview{
        gradient_tool_type_, applied_type,
        target ? applied_type : gradient_tool_type_,
        target ? std::optional{target->selection} : std::nullopt, false};
  }
  auto& preview = *gradient_type_preview_;
  if (preview.preview_type == type &&
      (preview.owns_transaction || preview.applied_type == type)) return;
  if (preview.owns_transaction) {
    (void)editor_.session.cancel_transaction();
    preview.owns_transaction = false;
  }
  preview.preview_type = preview.applied_type;
  gradient_tool_type_ = preview.original_tool_type;
  if (preview.target && type != preview.applied_type) {
    const auto begin = editor_.session.begin_transaction("Preview Gradient Type");
    if (!begin.ok) {
      failed_(QString::fromStdString(begin.message));
      return;
    }
    preview.owns_transaction = true;
    const auto result = edit_gradient_tool_type(*preview.target,type);
    if (!result.ok) {
      (void)editor_.session.cancel_transaction();
      preview.owns_transaction = false;
      failed_(QString::fromStdString(result.message));
      return;
    }
  }
  preview.preview_type = type;
  gradient_tool_type_ = type;
  submit_scene_and_overlays();
}

void ProductCanvas::revert_gradient_tool_type_preview() {
  if (!gradient_type_preview_) return;
  auto& preview = *gradient_type_preview_;
  if (preview.owns_transaction) {
    (void)editor_.session.cancel_transaction();
    preview.owns_transaction = false;
  }
  preview.preview_type = preview.applied_type;
  gradient_tool_type_ = preview.original_tool_type;
  submit_scene_and_overlays();
}

void ProductCanvas::commit_gradient_tool_type_preview(
    core::FillMaterialType type) {
  if (type == core::FillMaterialType::unknown) return;
  preview_gradient_tool_type(type);
  if (!gradient_type_preview_ || gradient_type_preview_->preview_type != type) return;
  if (gradient_type_preview_->owns_transaction)
    (void)editor_.session.commit_transaction();
  gradient_tool_type_ = type;
  gradient_type_preview_.reset();
  submit_scene_and_overlays();
  changed_();
}

void ProductCanvas::cancel_gradient_tool_type_preview() {
  if (!gradient_type_preview_) return;
  const auto original_tool = gradient_type_preview_->original_tool_type;
  if (gradient_type_preview_->owns_transaction)
    (void)editor_.session.cancel_transaction();
  gradient_type_preview_.reset();
  gradient_tool_type_ = original_tool;
  submit_scene_and_overlays();
  changed_();
}

bool ProductCanvas::begin_gradient_tool_draw(QPointF view) {
  if (!gradient_tool_active_) return false;
  auto target = selected_gradient_target();
  if(!target || !target->stroke) target=gradient_target_at(view);
  if (!target) return false;
  (void)editor_.session.select(target->draw_owner, core::SelectionGesture::replace);
  if (gradient_tool_type_ == core::FillMaterialType::sdf_gradient ||
      gradient_tool_type_ == core::FillMaterialType::freeform_gradient) {
    // SDF has no draw gesture. Apply it on click without manufacturing an
    // axis; an existing axis remains dormant in the material intent.
    if (target->type != gradient_tool_type_) {
      const auto result = editor_.appearance.set_fill_material_type(
          {target->selection}, gradient_tool_type_);
      if (!result.ok) failed_(QString::fromStdString(result.message));
    }
    submit_scene_and_overlays(); changed_();
    return true;
  }
  if (!editor_.session.begin_transaction(target->stroke?"Apply Stroke Gradient":"Apply Fill Gradient").ok) return false;
  // On pinned artwork the axis starts where the pick lands in the unpinned artwork (and ends likewise).
  auto pins = editor_.frame.pins_of(target->drawn);
  const auto world = pins.unpin(current_projection().view_to_world({view.x(), view.y()}));
  if (!world) { (void)editor_.session.cancel_transaction(); return false; }
  gradient_tool_draw_ = GradientToolDraw{*target, *world, false, std::move(pins)};
  grabMouse();
  submit_scene_and_overlays();
  return true;
}

void ProductCanvas::update_gradient_tool_draw(QPointF view) {
  if (!gradient_tool_draw_) return;
  const auto& target = gradient_tool_draw_->target;
  const auto unpinned = gradient_tool_draw_->pins.unpin(current_projection().view_to_world({view.x(), view.y()}));
  if (!unpinned) return;
  const auto end_world = *unpinned;
  const auto source_point = [&](core::Point world) -> std::optional<core::Point> {
    const bool noise=gradient_tool_type_==core::FillMaterialType::noise;
    if (!noise && target.mapping_space == core::MappingSpace::world)
      return core::Point{world.x, -world.y};
    const auto inverse_world = core::inverse(target.mapping_world);
    if (!inverse_world || (!noise && (std::abs(target.mapping_bounds.width) <= 1.0e-12 ||
        std::abs(target.mapping_bounds.height) <= 1.0e-12))) return std::nullopt;
    const auto inverse_plane = target.plane_mapping ? target.plane_mapping->inverted() : std::nullopt;
    const auto mapped = inverse_plane ? inverse_plane->map(world) : std::optional{core::transform_point(*inverse_world, world)};
    if (!mapped) return std::nullopt;
    const auto local = *mapped;
    if(noise) return core::transform_point(core::scalar_noise_mapping_transform(
        target.noise_mapping,target.mapping_bounds,target.mapping_world),local);
    return core::Point{
        (local.x - target.mapping_bounds.x) / target.mapping_bounds.width,
        1.0 - (local.y - target.mapping_bounds.y) / target.mapping_bounds.height};
  };
  const auto start = source_point(gradient_tool_draw_->start_world);
  const auto end = source_point(end_world);
  if (!start || !end) return;
  const core::Point delta{end->x - start->x, end->y - start->y};
  const double length_squared = delta.x * delta.x + delta.y * delta.y;
  if (length_squared <= 1.0e-12) return;
  core::AffineTransform mapping{delta.x / length_squared,
                                -delta.y / length_squared,
                                delta.y / length_squared,
                                delta.x / length_squared};
  mapping.tx = -(mapping.a * start->x + mapping.c * start->y);
  mapping.ty = -(mapping.b * start->x + mapping.d * start->y);
  if (target.type != gradient_tool_type_) {
    const auto type_result = edit_gradient_tool_type(target.selection,gradient_tool_type_);
    if (!type_result.ok) {
      failed_(QString::fromStdString(type_result.message));
      return;
    }
    gradient_tool_draw_->target.type = gradient_tool_type_;
  }
  core::MaterialProperties properties;
  properties.mapping_transform = mapping;
  const auto result = target.stroke?editor_.appearance.set_path_gradient_properties({target.selection},properties):
      editor_.appearance.set_material_properties({target.selection}, properties,"Draw Fill Gradient");
  if (result.ok) {
    gradient_tool_draw_->changed = true;
    submit_scene_and_overlays();
  }
}

void ProductCanvas::finish_gradient_tool_draw(QPointF view) {
  if (!gradient_tool_draw_) return;
  update_gradient_tool_draw(view);
  gradient_tool_draw_.reset();
  (void)editor_.session.commit_transaction();
  submit_scene_and_overlays(); update_handle_hover(view); changed_();
}

void ProductCanvas::cancel_gradient_tool_draw() {
  if (!gradient_tool_draw_) return;
  gradient_tool_draw_.reset();
  (void)editor_.session.cancel_transaction();
  submit_scene_and_overlays(); changed_();
}

bool ProductCanvas::show_grid_warp_animation_menu(QPointF view, QPoint global) {
  if (!editor_.session.selection().primary) return false;
  const auto owner = *editor_.session.selection().primary;
  const auto* bend = editor_.session.displayed_document().find_bend(owner);
  if (!bend || bend->kind != core::DeformerKind::grid_warp) return false;
  const auto layout = deformer_handle_layout();
  std::size_t hit = layout.count;
  double distance = 9.0;
  for (std::size_t i = 0; i < layout.count; ++i) {
    const double next = std::hypot(view.x() - layout.points[i].x(), view.y() - layout.points[i].y());
    if (next < distance) { distance = next; hit = i; }
  }
  if (hit == layout.count) return false;
  const auto index = hit < bend->grid_knots.size() ? hit : active_deformer_handle_index_;
  if (index >= bend->grid_knots.size()) return false;
  active_deformer_handle_index_ = index;
  const auto point = bend->grid_knots[index].id;
  std::vector<core::AnimationPropertyAddress> addresses;
  for (const auto field : core::kGridWarpAnimationFields)
    addresses.push_back({owner, core::grid_warp_animation_property(point, field)});
  const bool editable = std::ranges::all_of(addresses, [&](const auto& address) {
    return core::animation_component_editable(editor_.session.document(), address);
  });
  const auto changed = [this] { submit_scene_and_overlays(); changed_(); };
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("gridWarpKnotMenu"));
  // Use the same authored-field feedback as numeric/profile controls, including
  // mixed, disabled and between-key states. The binding lives only for this menu.
  auto* status = new QLabel(QStringLiteral("Grid Warp knot"), &menu);
  status->setObjectName(QStringLiteral("gridWarpKnotAnimationState"));
  auto* row = new QWidgetAction(&menu); row->setDefaultWidget(status); menu.addAction(row);
  auto* binding = bind_authored_key(editor_, {.animatable = true, .label = QStringLiteral("Grid Warp knot"),
      .addresses = [addresses] { return addresses; }}, changed, failed_, status, &menu);
  binding->hide();
  status->setText(QStringLiteral("Grid Warp knot · ") + status->property("animationState").toString());
  append_path_point_animation_menu(menu, this, editable,
      [this, addresses] { return editor_.timeline.component_animation_command(addresses, core::ComponentKeyCommand::set); },
      changed, failed_);
  const auto command = [&](QString label, core::ComponentKeyCommand key_command) {
    auto* action = menu.addAction(label); action->setEnabled(editable);
    connect(action, &QAction::triggered, this, [this, addresses, key_command, changed] {
      ui::run_field_menu_command(this, this, [this, addresses, key_command, changed] {
        const auto result = editor_.timeline.component_animation_command(addresses, key_command);
        if (result.ok) changed(); else failed_(QString::fromStdString(result.message));
      });
    });
  };
  command(QStringLiteral("Remove Knot Key"), core::ComponentKeyCommand::clear_key);
  command(QStringLiteral("Remove Knot Animation"), core::ComponentKeyCommand::clear_track);
  auto* reset = menu.addAction(QStringLiteral("Reset Knot to Default"));
  reset->setObjectName(QStringLiteral("gridWarpResetKnot")); reset->setEnabled(editable);
  connect(reset, &QAction::triggered, this, [this, owner, point, changed] {
    ui::run_field_menu_command(this, this, [this, owner, point, changed] {
      const auto* current = editor_.session.displayed_document().find_bend(owner);
      if (!current) return;
      auto knots = current->grid_knots;
      const auto found = std::ranges::find(knots, point, &core::GridWarpKnot::id);
      if (found == knots.end()) return;
      const auto index = static_cast<std::size_t>(found - knots.begin());
      *found = core::make_identity_grid_warp(current->grid_columns, current->grid_rows)[index];
      found->id = point;
      const auto result = editor_.deformers.set_grid_warp_knots(owner, std::move(knots));
      if (result.ok) changed(); else failed_(QString::fromStdString(result.message));
    });
  });
  menu.exec(global);
  return true;
}

}  // namespace vecto::ui::windows
