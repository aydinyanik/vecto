#include "product_canvas.hpp"
#include "color_key_sliders.hpp"
#include "../../renderer/canvas_view_presentation.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "hotkey_preferences.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include <QtCore/QCoreApplication>
#include <QtCore/QEvent>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <functional>
#include <utility>

namespace vecto::ui::windows {

void ProductCanvas::submit_scene_and_overlays(bool interaction) {
  update_overlays(nullptr, false);
  const double view_scale = applied_evaluation_view_scale_;
  submit_scene(nullptr, interaction);
  if (applied_evaluation_view_scale_ != view_scale) update_overlays();
}

void ProductCanvas::update_overlays(QJsonObject* section_timings, bool submit_if_changed) {
    if (freeform_gesture_ && (freeform_gesture_->session != editor_.session.document_session_generation() ||
        freeform_gesture_->selection_generation != editor_.session.selection_intent_generation() ||
        (freeform_gesture_->brush_color ? !brush_color_key_available()
                                        : !freeform_gesture_->selection_colors && !freeform_context())))
      finish_freeform_gesture({}, true, false);
    sync_camera_navigation_document();
    // A bound cel shows its rest pose while painted: publish the re-evaluated scene.
    if (sync_paint_rest_pose()) QTimer::singleShot(0, this, [this] { submit_scene_and_overlays(); changed_(); });
    QElapsedTimer section_timer;
    if (section_timings) section_timer.start();
    const auto section = [&](const char* name) {
      if (!section_timings) return;
      section_timings->insert(QString::fromLatin1(name), section_timer.nsecsElapsed() / 1e6);
      section_timer.restart();
    };
    canvas_group_ = canvas_group_scope();
    const bool isolation = editor_.evaluation.canvas_isolation().active();
    auto_key_border_->sync(isolation || editor_.drawing_layers.rig_setup_mode() || editor_.timeline.auto_key(),
                           editor_.drawing_layers.rig_setup_mode(), isolation);
    scale_notice_->sync_isolation(editor_, [this] { submit_scene_and_overlays(); changed_(); }, failed_);
    sync_liquify_snapshot_question();
    sync_primitive_node_question();
    sync_primitive_corner_preview();
    const auto* bend = editor_.session.selection().primary
        ? editor_.session.document().find_bend(*editor_.session.selection().primary) : nullptr;
    const auto* primitive = editor_.session.selection().primary
        ? editor_.session.displayed_document().find_primitive(*editor_.session.selection().primary) : nullptr;
    const auto* selected_generate = editor_.session.selection().primary
        ? editor_.session.document().find_generate_modifier(*editor_.session.selection().primary) : nullptr;
    const auto* cloner = selected_generate &&
        core::clones_child_sources(selected_generate->kind)
            ? selected_generate : nullptr;
    const auto* field = editor_.session.selection().primary
        ? editor_.session.displayed_document().find_field(*editor_.session.selection().primary) : nullptr;
    if (field && (field->kind == core::FieldKind::selection_set || field->kind == core::FieldKind::index || field->kind == core::FieldKind::time || field->kind == core::FieldKind::sound || field->kind == core::FieldKind::point || field->kind == core::FieldKind::object || field->kind == core::FieldKind::curvature || field->kind == core::FieldKind::particle_property || field->kind == core::FieldKind::data_source)) field = nullptr;
    const auto bend_world = bend ? editor_.session.document().world_matrix(bend->id)
                                 : std::optional<core::AffineTransform>{};
    const bool bend_parameters = bend && bend->kind == core::DeformerKind::bend;
    // The same first numeric surface also serves Live Corners. Release its old
    // controller before attaching the new one so callbacks never overlap.
    if (!bend_parameters || corner_tool_active_) for (auto*& binding : bend_canvas_animation_) {
      delete binding; binding = nullptr;
    }
    if (!corner_tool_active_ && corner_radius_animation_) {
      delete corner_radius_animation_; corner_radius_animation_ = nullptr;
    }
    if (corner_tool_active_ && !corner_radius_animation_) {
      corner_radius_animation_ = bind_authored_key(editor_, {
          .animatable = true, .label = QStringLiteral("Corner radius"),
          .addresses = [this] { return editor_.paths.path_point_animation_addresses(true); }, .compound = true},
          [this] { submit_scene_and_overlays(); changed_(); }, failed_, parameter_widgets_[0], this);
    }
    static constexpr std::array bend_properties{core::kBendStrength, core::kBendStart,
        core::kBendEnd, core::kBendAxis};
    if (bend_parameters && !corner_tool_active_) for (std::size_t i = 0; i < bend_properties.size(); ++i) {
      if (!bend_canvas_animation_[i]) {
        auto* field = i < 3 ? static_cast<QWidget*>(parameter_widgets_[i]) : bend_axis_widget_;
        bend_canvas_animation_[i] = authored_property_key(editor_, std::string(bend_properties[i]),
            [this] { submit_scene_and_overlays(); changed_(); }, failed_, field, this);
      }
      bend_canvas_animation_[i]->refresh();
    }
    if (corner_radius_animation_) corner_radius_animation_->refresh();
    const auto primitive_world = primitive ? editor_.session.displayed_document().world_matrix(primitive->id)
                                           : std::optional<core::AffineTransform>{};
    const auto cloner_world = cloner ? editor_.session.displayed_document().world_matrix(cloner->id)
                                     : std::optional<core::AffineTransform>{};
    const auto field_world = field ? editor_.session.displayed_document().world_matrix(field->id)
                                   : std::optional<core::AffineTransform>{};
    const auto* item = find_selected_item();
    const auto selected_geometry = find_selected_geometry();
    core::Rect collective{};
    bool has_collective = false;
    const auto roots = editor_.session.document().hierarchy_roots(editor_.session.selection().ordered);
    for (const auto& draw : editor_.frame.scene().items) {
      bool selected_subtree = std::ranges::find(roots, draw.owner) != roots.end();
      auto ancestor = editor_.session.document().parent_of(draw.owner);
      while (!selected_subtree && ancestor) {
        selected_subtree = std::ranges::find(roots, *ancestor) != roots.end();
        ancestor = editor_.session.document().parent_of(*ancestor);
      }
      if (!selected_subtree) {
        selected_subtree = std::ranges::any_of(draw.modifiers, [&](const core::Uuid& modifier) {
          return std::ranges::find(roots, modifier) != roots.end();
        });
      }
      if (!selected_subtree) continue;
      collective = has_collective ? core::united(collective, draw.transformed_bounds)
                                  : draw.transformed_bounds;
      has_collective = true;
    }
    // Source IDs are a fallback for nested procedural selections. They cannot
    // augment directly owned output: Instance draw items deliberately retain
    // their master as source.
    if (!has_collective) for (const auto& draw : editor_.frame.scene().items) {
      if (draw.source.text().empty() ||
          std::ranges::find(roots, draw.source) == roots.end()) continue;
      collective = has_collective ? core::united(collective, draw.transformed_bounds)
                                  : draw.transformed_bounds;
      has_collective = true;
    }
    include_empty_parent_selection_bounds(roots, collective, has_collective);
    section("canvas_bounds");
    const auto circle_origin = origin_circle();
    const bool visible = circle_origin || selected_geometry || has_collective || (bend && bend_world) ||
        (primitive && primitive_world) || (cloner && cloner_world) ||
        (field && field_world);
    const bool select_tool_active = !pixel_selection_tool_active_ && !fill_tool_active_ && !pixel_move_active() && !pixel_transform_active() && !node_tool_active_ && !corner_tool_active_ &&
        !pen_tool_active_ && !pencil_tool_active_ && !gradient_tool_active_ &&
        !stroke_width_tool_active_ && !shape_builder_tool_active_ &&
        !text_tool_active_ && !artistic_text_tool_active_ &&
        !blend_tool_active_ && !point_cloud_tool_active_ && !paint_field_tool_active_ && !primitive_tool_kind_;
    const bool box_applicable = visible && !editor_.session.selection().ordered.empty() &&
        std::ranges::all_of(editor_.session.selection().ordered, [this](const core::Uuid& id) {
          return editor_.session.document().transform_of(id) != nullptr;
        });
    const bool single_selection = editor_.session.selection().ordered.size() == 1;
    const auto* distribution = editor_.session.selection().primary
        ? point_distribution_intent(editor_.session.displayed_document(), *editor_.session.selection().primary) : nullptr;
    const bool distribution_handles = distribution &&
        point_distribution_handles(*distribution).count != 0;
    const bool extrude_handles = selected_generate &&
        selected_generate->kind == core::GenerateModifierKind::extrude &&
        !editor_.session.document().effective_lock(selected_generate->id, core::LockScope::transform) &&
        editor_.session.document().world_matrix(selected_generate->id).has_value();
    // Mode availability must use the same FX handles as drawing and hit-testing,
    // including while the selection is still in transform-box mode.
    const auto effect_layout = effect_handle_layout(false);
    const bool effect_handles = effect_layout.count != 0 || effect_layout.transform_box;
    const auto gradient = single_selection && selected_geometry
        ? selected_gradient_target() : std::optional<GradientTarget>{};
    const bool gradient_handles = gradient &&
        (gradient->type == core::FillMaterialType::linear_gradient ||
         gradient->type == core::FillMaterialType::radial_gradient ||
         gradient->type == core::FillMaterialType::conic_gradient ||
         gradient->type == core::FillMaterialType::diamond_gradient ||
         gradient->type == core::FillMaterialType::freeform_gradient ||
         gradient->type == core::FillMaterialType::noise ||
         gradient->type == core::FillMaterialType::perlin_fbm ||
         gradient->type == core::FillMaterialType::worley);
    const auto perspective_owner = perspective_handle_owner();
    const auto* perspective_group = perspective_owner
        ? editor_.session.displayed_document().find_group(*perspective_owner) : nullptr;
    const bool perspective_handles_available = perspective_group && perspective_group->perspective &&
        perspective_group->enabled && editor_.perspective.perspective_guides_visible() &&
        !editor_.session.document().effective_lock(perspective_group->id, core::LockScope::transform);
    const bool handles_applicable = selection_transform_.multiple() || (single_selection &&
        (primitive || bend || field || distribution_handles ||
         (editor_.session.selection().primary && core::layout_of(editor_.session.document(), *editor_.session.selection().primary)) ||
          extrude_handles || (selected_generate && selected_generate->kind == core::GenerateModifierKind::maze) ||
          effect_handles || gradient_handles || perspective_handles_available));
    const bool mask_selection = selected_masks_only(); mode_switch_->set_mask_selection(mask_selection);
    // Images, video and Paint Layers only have the Transform box: the switch shows only to reach Handles.
    const bool images_only = selected_raster_only(); mode_switch_->set_transform_only(images_only);
    // A multi-output object shows the Channel Picker in the switch's place (procedural-materials.md
    // 6.1); V still toggles Handles.
    const auto& selection = editor_.session.selection();
    const bool channel_picker_visible = select_tool_active && single_selection && selection.primary &&
        channel_picker_->set_object(selection.primary);
    if (!channel_picker_visible) (void)channel_picker_->set_object(std::nullopt);
    channel_picker_->setVisible(channel_picker_visible);
    if (channel_picker_visible) channel_picker_->raise();
    const bool mode_switch_visible = select_tool_active && !channel_picker_visible &&
        ((box_applicable && !images_only) || handles_applicable || mask_selection);
    const bool mode_switch_visibility_changed =
        mode_switch_->isHidden() == mode_switch_visible;
    mode_switch_->setVisible(mode_switch_visible);
    // A hidden switch still restores the box when Handles were the active mode.
    if (mode_switch_visible || images_only || channel_picker_visible)
      mode_switch_->set_mode_applicability(box_applicable, handles_applicable || mask_selection);
    if (mode_switch_visible) mode_switch_->raise();
    // Open projects keep their own tool state: follow the active one.
    keep_children_toggle_->setChecked(editor_.tools.keep_children_in_place());
    keep_children_toggle_->setVisible(select_tool_active && box_applicable);
    refresh_perspective_plane_control(); sync_spectral_refraction_ui();
    const bool editing_canvas = camera_navigation_mode_==CameraNavigationMode::edit;
    const bool transform_box = editing_canvas && visible && !spatial_move_layout() && !node_tool_active_ && !corner_tool_active_ &&
        !pen_tool_active_ && !pencil_tool_active_ && !gradient_tool_active_ &&
        !shape_builder_tool_active_ && !primitive_tool_kind_ &&
        !blend_tool_active_ && !artistic_text_tool_active_ &&
        (editor_.tools.widget_mode() == core::CanvasWidgetMode::transform_box || selection_transform_.multiple() || selected_masks_only());
    scale_notice_->sync(editor_.timeline.auto_key(), transform_box && !text_tool_active_ &&
        !stroke_width_tool_active_ && !point_cloud_tool_active_ && !paint_field_tool_active_ && !editor_.session.text_edit() &&
        editor_.tools.canvas_resize_mode() == core::CanvasResizeMode::transform && !images_only);
    scale_notice_->sync_keyframes(editor_);
    scale_notice_->sync_links(editor_);
    section("canvas_notices");
    selection_overlay_->set_overlay_visible(transform_box);
    const bool handles_visible = transform_box;
    const bool effect_parameters = editor_.session.selected_effect().has_value();
    const std::size_t primitive_field_count = !primitive ? 0 :
        core::artboard_frame_primitive(primitive->kind) ? 0 :
        primitive->kind == core::PrimitiveKind::circle ? 2 :
        (primitive->kind == core::PrimitiveKind::arc ||
         primitive->kind == core::PrimitiveKind::pie) ? 3 :
        primitive->kind == core::PrimitiveKind::star ? 5 :
        primitive->kind == core::PrimitiveKind::polygon ? 3 :
        primitive->kind == core::PrimitiveKind::line ? 1 :
        primitive->kind == core::PrimitiveKind::arrow ? 5 :
        (primitive->kind == core::PrimitiveKind::capsule ||
         primitive->kind == core::PrimitiveKind::rectangle) ? 3 :
        primitive->kind == core::PrimitiveKind::cross ? 4 :
        primitive->kind == core::PrimitiveKind::spiral ? 3 :
        primitive->kind == core::PrimitiveKind::gear ? 5 :
        primitive->kind == core::PrimitiveKind::speech_bubble ? 7 :
        primitive->kind == core::PrimitiveKind::heart ? 4 :
        primitive->kind == core::PrimitiveKind::cloud ? 6 :
        primitive->kind == core::PrimitiveKind::crescent ? 3 :
        primitive->kind == core::PrimitiveKind::teardrop ? 4 :
        primitive->kind == core::PrimitiveKind::grid ? 4 :
        primitive->kind == core::PrimitiveKind::rose ? 4 :
        primitive->kind == core::PrimitiveKind::maurer_rose ? 4 :
        primitive->kind == core::PrimitiveKind::lissajous ? 5 :
        primitive->kind == core::PrimitiveKind::hypocycloid ? 4 :
         primitive->kind == core::PrimitiveKind::fractal_curve ? 4 :
         primitive->kind == core::PrimitiveKind::pattern_grid ? 3 :
         primitive->kind == core::PrimitiveKind::qr_code ? 1 :
          primitive->kind == core::PrimitiveKind::barcode ? 0 :
        (primitive->kind == core::PrimitiveKind::trapezoid ||
         primitive->kind == core::PrimitiveKind::parallelogram) ? 4 : 2;
    std::optional<core::LiveCornerSelection> corner_selection;
    if (corner_tool_active_) {
      if (primitive_corner_preview_) {
        std::vector<core::Uuid> anchors;
        for (const auto& component : primitive_corner_preview_->selected)
          if (component.component == core::PathComponent::anchor)
            anchors.push_back(component.anchor);
        corner_selection = core::analyze_live_corners(
            primitive_corner_preview_->path, anchors,
            corner_shared_limit_enabled_);
      } else {
        corner_selection = editor_.paths.live_corner_selection(
            corner_shared_limit_enabled_);
      }
    }
    for (std::size_t index = 0; index < parameter_widgets_.size(); ++index) {
      parameter_widgets_[index]->setVisible(editing_canvas && !primitive_tool_kind_ && !effect_parameters && !pencil_tool_active_ &&
          !gradient_tool_active_ && !blend_tool_active_ &&
          ((corner_selection && index == 0) ||
           ((bend_parameters && index < 3) &&
            editor_.tools.widget_mode() == core::CanvasWidgetMode::parameter_widgets)) && visible);
    }
    corner_shared_limit_->setVisible(editing_canvas && corner_tool_active_);
    bend_axis_widget_->setVisible(editing_canvas && !primitive_tool_kind_ && !effect_parameters && !pencil_tool_active_ &&
        !gradient_tool_active_ && !blend_tool_active_ &&
        bend_parameters && visible &&
        editor_.tools.widget_mode() == core::CanvasWidgetMode::parameter_widgets);
    sync_text_overlay();
    section("canvas_visibility_text");
    if (!visible) {
      const bool changed = submit_if_changed && current_renderer_overlay() != last_submitted_overlay_;
      section("canvas_overlay_compare");
      if (changed) submit_overlay_change(section_timings);
      section("canvas_overlay_submit");
      return;
    }
    const auto projection = current_projection();
    const auto bounds = bend && bend_world
        ? core::transformed_bounds({0.0, 0.0, bend->width, bend->height}, *bend_world)
        : has_collective ? collective
        : selected_geometry ? core::transformed_bounds(selected_geometry->local_bounds,
                                                       selected_geometry->world_matrix)
        : field && field_world ? core::transformed_bounds(
              field_handle_layout().local_bounds, *field_world)
        : circle_origin ? core::Rect{circle_origin->x-0.5, circle_origin->y-0.5, 1.0, 1.0}
        : core::transformed_bounds({-0.5, -0.5, 1.0, 1.0}, *cloner_world);
    SelectionQuad selection_quad;
    // Screen top-left of the selection, where the parameter fields sit above it.
    core::Point top_left = projection.world_to_view({bounds.x, bounds.y});
    if (view_rotation_.identity()) {
      const auto bottom_right = projection.world_to_view(
          {bounds.x + bounds.width, bounds.y + bounds.height});
      const QRect selection_box = QRectF(QPointF(top_left.x, top_left.y),
          QPointF(bottom_right.x, bottom_right.y)).normalized().toAlignedRect();
      selection_quad = NativeSelectionOverlay::quad_from_rect(selection_box);
    } else {
      // A turned view shows the world box as a turned quad.
      const std::array<core::Point, 4> corners{{{bounds.x, bounds.y}, {bounds.x + bounds.width, bounds.y},
          {bounds.x + bounds.width, bounds.y + bounds.height}, {bounds.x, bounds.y + bounds.height}}};
      for (std::size_t index = 0; index < corners.size(); ++index) {
        const auto view = projection.world_to_view(corners[index]);
        selection_quad[index] = {view.x, view.y};
        top_left.x = std::min(top_left.x, view.x);
        top_left.y = std::min(top_left.y, view.y);
      }
    }
    bool modifier_mapping_applied = false;
    if (bend && bend_world) {
      const std::array<core::Point, 4> local_corners{{
          {0.0, 0.0}, {bend->width, 0.0},
          {bend->width, bend->height}, {0.0, bend->height}}};
      for (std::size_t index = 0; index < local_corners.size(); ++index) {
        const auto world = core::transform_point(*bend_world, local_corners[index]);
        const auto view = projection.world_to_view(world);
        selection_quad[index] = {view.x, view.y};
      }
      modifier_mapping_applied = true;
    }
    if (!modifier_mapping_applied && field && field_world) {
      const auto local = field_handle_layout().local_bounds;
      const std::array<core::Point, 4> local_corners{{
          {local.x, local.y}, {local.x + local.width, local.y},
          {local.x + local.width, local.y + local.height},
          {local.x, local.y + local.height}}};
      for (std::size_t index = 0; index < local_corners.size(); ++index) {
        const auto world = core::transform_point(*field_world, local_corners[index]);
        const auto view = projection.world_to_view(world);
        selection_quad[index] = {view.x, view.y};
      }
      modifier_mapping_applied = true;
    }
    if (!modifier_mapping_applied && single_selection && handles_visible && selected_geometry) {
      const auto& local = selected_geometry->local_bounds;
      const std::array<core::Point, 4> local_corners{{
          {local.x, local.y}, {local.x + local.width, local.y},
          {local.x + local.width, local.y + local.height},
          {local.x, local.y + local.height}}};
      for (std::size_t index = 0; index < local_corners.size(); ++index) {
        const auto world = selected_geometry->to_world(local_corners[index]);
        const auto view = projection.world_to_view(world);
        selection_quad[index] = {view.x, view.y};
      }
    }
    if (handles_visible) if (const auto origin = origin_circle()) {
      const auto center = projection.world_to_view(*origin);
      const double radius = renderer::kOriginCircleRadius;
      // The renderer draws the circle's handles along the working view's axes,
      // which a turned view turns on screen; the quad follows them.
      const auto orientation = core::make_view_orientation(view_rotation_, {});
      const std::array<core::Point, 4> offsets{{{-radius, -radius}, {radius, -radius}, {radius, radius}, {-radius, radius}}};
      for (std::size_t index = 0; index < offsets.size(); ++index) {
        const auto turned = orientation.vector_to_screen(offsets[index]);
        selection_quad[index] = {center.x + turned.x, center.y + turned.y};
      }
    }
    if (const auto quad = selection_transform_.quad()) for (std::size_t i=0; i<4; ++i) { const auto p = projection.world_to_view((*quad)[i]); selection_quad[i] = {p.x,p.y}; }
    selection_overlay_->set_selection(selection_quad, handles_visible);
    section("canvas_selection_quad");
    updating_overlays_ = true;
    if (corner_selection) {
      auto* field = static_cast<vecto::ui::ScrubbableDoubleSpinBox*>(parameter_widgets_[0]);
      field->setFieldLabel(QStringLiteral("Corner"));
      field->setAccessibleName(QStringLiteral("Live Corner radius"));
      field->setRange(0.0, corner_selection->maximum_radius);
      field->setDecimals(3);
      field->setSingleStep(1.0);
      field->setScrubStep(0.25);
      field->setDefaultValue(0.0);
      set_numeric_mixed(*field, !corner_selection->requested_radius.has_value(),
                        corner_selection->requested_radius.value_or(0.0));
    }
    // These fields are hidden while a primitive tool is active (see their visibility above).
    if (primitive && !corner_selection && !primitive_tool_kind_) configure_primitive_parameter_widgets(*primitive);
    if (bend_parameters) {
      parameter_widgets_[0]->setAccessibleName(QStringLiteral("bend.strength canvas parameter"));
      parameter_widgets_[1]->setAccessibleName(QStringLiteral("bend.start canvas parameter"));
      parameter_widgets_[2]->setAccessibleName(QStringLiteral("bend.end canvas parameter"));
      static_cast<vecto::ui::ScrubbableDoubleSpinBox*>(parameter_widgets_[0])->setFieldLabel(QStringLiteral("°"));
      parameter_widgets_[0]->setRange(-100000.0, 100000.0);
      static_cast<vecto::ui::ScrubbableDoubleSpinBox*>(parameter_widgets_[1])->setFieldLabel(QStringLiteral("S"));
      parameter_widgets_[1]->setRange(0.0, 1.0);
      static_cast<vecto::ui::ScrubbableDoubleSpinBox*>(parameter_widgets_[2])->setFieldLabel(QStringLiteral("E"));
      parameter_widgets_[2]->setRange(0.0, 1.0);
      static_cast<vecto::ui::ScrubbableDoubleSpinBox*>(parameter_widgets_[0])->setDefaultValue(0.0);
      static_cast<vecto::ui::ScrubbableDoubleSpinBox*>(parameter_widgets_[1])->setDefaultValue(0.0);
      static_cast<vecto::ui::ScrubbableDoubleSpinBox*>(parameter_widgets_[2])->setDefaultValue(1.0);
      for (std::size_t i = 0; i < 3; ++i) {
        std::vector<core::AnimationPropertyAddress> addresses;
        for (const auto& owner : editor_.properties.animation_property_targets(bend_properties[i]))
          addresses.push_back({owner, std::string(bend_properties[i])});
        show_component_numeric_mixed(*static_cast<ui::ScrubbableDoubleSpinBox*>(parameter_widgets_[i]),
            editor_.session.displayed_document(), addresses);
      }
      const std::array axis_prefix{core::kBendAxis};
      const auto axes = editor_.properties.common_properties({}, axis_prefix);
      const auto axis = std::ranges::find(axes, core::kBendAxis, &core::PropertyDescriptor::id);
      const auto* value = axis != axes.end() && axis->common_value
          ? std::get_if<std::string>(&*axis->common_value) : nullptr;
      bend_axis_widget_->setCurrentIndex(value ? bend_axis_widget_->findData(QString::fromStdString(*value)) : -1);
    }
    updating_overlays_ = false;
    section("canvas_parameter_config");
    const std::size_t parameter_field_count = corner_selection ? 1 :
        primitive ? primitive_field_count : 3;
    position_parameter_widgets(top_left, bend_parameters, parameter_field_count);
    if (corner_tool_active_) {
      corner_shared_limit_->move(12, corner_selection ? 52 : 12);
      corner_shared_limit_->raise();
    }
    section("canvas_parameter_position");
    // Child-widget visibility is not part of the renderer overlay. Repaint the
    // native canvas when the switch disappears, even if its overlay is unchanged.
    const bool changed = submit_if_changed && (mode_switch_visibility_changed ||
        current_renderer_overlay() != last_submitted_overlay_);
    section("canvas_overlay_compare");
    if (changed) submit_overlay_change(section_timings);
    section("canvas_overlay_submit");
  }

namespace {
// Runs a callback once, right after the watched window has painted and flushed its
// pending widget repaints, or after a short fallback when no repaint is pending.
class AfterWindowUpdate final : public QObject {
 public:
  AfterWindowUpdate(QWidget* window, QObject* owner, std::function<void()> call)
      : QObject(owner), window_(window), call_(std::move(call)) {
    window_->installEventFilter(this);
    QTimer::singleShot(50, this, [this] { run(); });
  }

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    // Seen before Qt paints and flushes; the posted call runs after that work.
    if (watched == window_ && event->type() == QEvent::UpdateRequest && !posted_) {
      posted_ = true;
      QCoreApplication::postEvent(this, new QEvent(QEvent::User));
    }
    return false;
  }
  bool event(QEvent* event) override {
    if (event->type() != QEvent::User) return QObject::event(event);
    run();
    return true;
  }

 private:
  void run() {
    if (!call_) return;
    if (window_) window_->removeEventFilter(this);
    std::exchange(call_, {})();
    deleteLater();
  }

  QPointer<QWidget> window_;
  std::function<void()> call_;
  bool posted_{};
};
}  // namespace

void ProductCanvas::submit_overlay_change(QJsonObject* section_timings) {
  if (!defer_overlay_submit_ || !window()) {
    submit_scene(section_timings);
    return;
  }
  if (overlay_submit_queued_) return;
  overlay_submit_queued_ = true;
  new AfterWindowUpdate(window(), this, [this] {
    overlay_submit_queued_ = false;
    submit_scene();
  });
}

std::optional<QRect> ProductCanvas::bend_strength_handle_geometry() const {
  const auto* deformer = editor_.session.selection().primary
      ? editor_.session.document().find_bend(*editor_.session.selection().primary) : nullptr;
  if (!deformer || deformer->kind != core::DeformerKind::bend ||
      editor_.tools.widget_mode() != core::CanvasWidgetMode::parameter_widgets) {
    return std::nullopt;
  }
  const auto& quad = selection_overlay_->selection_quad();
  const QPointF point = (quad[1] + quad[2]) * 0.5;
  return QRectF(point.x() - 9.0, point.y() - 9.0, 18.0, 18.0).toAlignedRect();
}

std::optional<QRect> ProductCanvas::field_parameter_handle_geometry(
    std::size_t index) const {
  if (!editor_.node_graphs.graph_viewport_field() && (editor_.tools.widget_mode() != core::CanvasWidgetMode::parameter_widgets ||
      editor_.session.selection().ordered.size() != 1 || !editor_.session.selection().primary ||
      !editor_.session.document().find_field(*editor_.session.selection().primary))) return std::nullopt;
  const auto layout = field_handle_layout();
  if (index >= layout.count) return std::nullopt;
  const auto point = current_projection().world_to_view(layout.controls[index]);
  return QRectF(point.x - 9.0, point.y - 9.0, 18.0, 18.0).toAlignedRect();
}

void ProductCanvas::position_parameter_widgets(core::Point top_left, bool bend,
                                                       std::size_t field_count) {
  const int available = std::max(162, width() - 4);
  const bool compact = bend && available < 404;
  const int count = static_cast<int>(std::max<std::size_t>(1, field_count));
  const int field_width = std::clamp((available - (count - 1) * 4) / count, 52, 92);
  const int fields_width = field_width * count + (count - 1) * 4;
  const int total_width = compact || !bend ? fields_width : fields_width + 112;
  const int x = std::clamp(static_cast<int>(top_left.x), 2,
                           std::max(2, width() - total_width - 2));
  const int rows_height = compact ? 72 : 34;
  const int y = std::clamp(static_cast<int>(top_left.y) - rows_height - 6, 2,
                           std::max(2, height() - rows_height - 2));
  for (std::size_t index = 0; index < parameter_widgets_.size(); ++index) {
    // update_overlays sets explicit visibility before positioning. Hidden fields
    // need neither geometry nor stacking work; a hidden parent alone must not
    // prevent layout of fields that will appear when the canvas is shown.
    if (parameter_widgets_[index]->isHidden()) continue;
    parameter_widgets_[index]->setGeometry(
        x + static_cast<int>(index) * (field_width + 4), y, field_width, 34);
    parameter_widgets_[index]->raise();
  }
  if (!bend_axis_widget_->isHidden()) {
    bend_axis_widget_->setGeometry(compact ? x : x + fields_width + 4,
        compact ? y + 38 : y, compact ? std::min(fields_width, available) : 108, 34);
    bend_axis_widget_->raise();
  }
}

core::CanvasProjection ProductCanvas::current_projection() const noexcept {
  auto projection = core::make_canvas_projection(editor_.frame.scene().artboard_bounds,
                                                 width(), height(), devicePixelRatioF(), camera_);
  // The screen mapping includes the view rotation; the renderer's stays unrotated.
  projection.orientation = core::make_view_orientation(view_rotation_, {width() * 0.5, height() * 0.5});
  return projection;
}

core::CanvasProjection ProductCanvas::working_projection() const noexcept {
  if (view_rotation_.identity()) return current_projection();
  const auto extent = physical_extent();
  const auto working = renderer::working_canvas_view(view_rotation_, camera_, width(), height(),
      devicePixelRatioF(), extent.width, extent.height);
  return core::make_canvas_projection(editor_.frame.scene().artboard_bounds, working.logical_width,
      working.logical_height, devicePixelRatioF(), working.camera);
}

core::Rect ProductCanvas::visible_world_bounds() const noexcept {
  const auto projection = current_projection();
  double left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
  for (const core::Point corner : {core::Point{0.0, 0.0}, core::Point{double(width()), 0.0},
           core::Point{double(width()), double(height())}, core::Point{0.0, double(height())}}) {
    const auto world = projection.view_to_world(corner);
    left = std::min(left, world.x); right = std::max(right, world.x);
    top = std::min(top, world.y); bottom = std::max(bottom, world.y);
  }
  return {left, top, right - left, bottom - top};
}

std::optional<core::Uuid> ProductCanvas::object_reference_at_global(QPoint global) const {
  const QPoint view = mapFromGlobal(global);
  if (!rect().contains(view)) return std::nullopt;
  const auto projection = current_projection();
  const auto world = projection.view_to_world(
      {static_cast<double>(view.x()), static_cast<double>(view.y())});
  for (const auto* item : editor_.frame.hit_order(world)) {
    if (!editor_.frame.hits(*item, world, 3.0 / projection.scale)) continue;
    const auto target = editor_.evaluation.canvas_selection_owner(*item);
    // Artwork its artboard clips away at this point is not under the pointer.
    if (editor_.session.document().contains_node(target) && shown_on_artboard(target, world))
      return target;
  }
  return std::nullopt;
}

std::optional<CanvasImageRegion> ProductCanvas::image_region_at_global(QPoint global, int size) const {
  const QPoint view = mapFromGlobal(global);
  if (!rect().contains(view)) return std::nullopt;
  const auto projection = current_projection();
  const auto world = projection.view_to_world({double(view.x()), double(view.y())});
  for (const auto* item : editor_.frame.hit_order(world)) {
    if (!item->image_pixels || item->perspective_source_item || item->raster_warp) continue;
    const auto picked = editor_.frame.hit_test(*item, world, 0);
    if (!picked) continue;
    const auto& pixels = item->image_pixels;
    const auto inverse = core::inverse(item->world_matrix);
    const auto& rect = item->local_bounds;
    if (!inverse || !(rect.width > 0) || !(rect.height > 0) || !pixels->width || !pixels->height) return std::nullopt;
    // A pinned image is read where it is drawn: view points go through its Corner Pins like the pick.
    const bool pinned = picked->x != world.x || picked->y != world.y;
    const auto image_point = [&](double x, double y) {
      const auto at = projection.view_to_world({x, y});
      const auto local = core::transform_point(*inverse, pinned ? editor_.frame.unpin(*item, at).value_or(*picked) : at);
      return core::Point{(local.x - rect.x) * pixels->width / rect.width, (local.y - rect.y) * pixels->height / rect.height};
    };
    // Image pixels per view pixel, from the mapped unit square (rotation-safe).
    const auto centre = image_point(view.x(), view.y());
    const auto dx = image_point(view.x() + 1.0, view.y()), dy = image_point(view.x(), view.y() + 1.0);
    const double density = std::sqrt(std::abs((dx.x - centre.x) * (dy.y - centre.y) - (dx.y - centre.y) * (dy.x - centre.x)));
    const int width = std::min(size, int(pixels->width)), height = std::min(size, int(pixels->height));
    const int x = std::clamp(int(std::lround(centre.x - width / 2.0)), 0, int(pixels->width) - width);
    const int y = std::clamp(int(std::lround(centre.y - height / 2.0)), 0, int(pixels->height) - height);
    return CanvasImageRegion{pixels, item->owner, x, y, width, height, density > 0 ? size / density : 0.0};
  }
  return std::nullopt;
}

std::optional<core::Point> ProductCanvas::document_point_at_global(QPoint global) const {
  const QPoint view = mapFromGlobal(global);
  if (!rect().contains(view)) return std::nullopt;
  return current_projection().view_to_world({double(view.x()), double(view.y())});
}

void ProductCanvas::set_probe_label(std::optional<core::Point> at, const QString& text) {
  std::optional<std::pair<core::Point, QString>> next;
  if (at && !text.isEmpty()) next.emplace(*at, text);
  if (next == probe_label_) return;
  // The label text follows the pointer: keep only the current image.
  if (!next || !probe_label_ || next->second != probe_label_->second) probe_label_image_ = {};
  probe_label_ = std::move(next);
  if (current_renderer_overlay() != last_submitted_overlay_) submit_scene();
}

std::optional<core::Uuid> ProductCanvas::constraint_target_at_global(QPoint global) const {
  const QPoint view = mapFromGlobal(global);
  if (!rect().contains(view)) return std::nullopt;
  // The selected objects own the tag being edited; sample what lies under or behind them.
  const auto& selected = editor_.session.selection().ordered;
  const auto eligible = [&](const core::Uuid& id) {
    return editor_.session.document().contains_node(id) && std::ranges::find(selected, id) == selected.end();
  };
  const auto projection = current_projection();
  // Empty Groups and Nulls have no drawn geometry; their canvas markers pick them first.
  for (const auto& marker : empty_parent_markers()) {
    const auto point = projection.world_to_view(marker.world);
    if (QRectF(point.x - 7, point.y - 7, 14, 14).contains(view) && eligible(marker.owner)) return marker.owner;
  }
  const auto world = projection.view_to_world({static_cast<double>(view.x()), static_cast<double>(view.y())});
  for (const auto* item : editor_.frame.hit_order(world)) {
    if (!editor_.frame.hits(*item, world, 3.0 / projection.scale)) continue;
    if (const auto target = editor_.evaluation.canvas_selection_owner(*item); eligible(target)) return target;
  }
  return std::nullopt;
}

const core::DrawItem* ProductCanvas::find_selected_item() const noexcept {
  if (!editor_.session.selection().primary) return nullptr;
  const auto selected = *editor_.session.selection().primary;
  const auto& items = editor_.frame.scene().items;
  // Prefer output owned by the selected object. Instance replays retain their
  // master's source ID and must not steal the master's transform bounds.
  const auto owned = std::ranges::find(items, selected, &core::DrawItem::owner);
  if (owned != items.end()) return &*owned;
  const auto modified = std::ranges::find_if(items, [&](const auto& item) {
    return std::ranges::find(item.modifiers, selected) != item.modifiers.end();
  });
  if (modified != items.end()) return &*modified;
  const auto sourced = std::ranges::find(items, selected, &core::DrawItem::source);
  return sourced == items.end() ? nullptr : &*sourced;
}

std::optional<ProductCanvas::SelectedGeometry> ProductCanvas::find_selected_geometry() const noexcept {
  if (!editor_.session.selection().primary) return std::nullopt;
  return find_selected_geometry(*editor_.session.selection().primary);
}

std::optional<ProductCanvas::SelectedGeometry> ProductCanvas::find_selected_geometry(const core::Uuid& selected) const noexcept {
  if (!editor_.evaluation.canvas_isolation().contains(editor_.session.displayed_document(), selected)) return std::nullopt;
  std::optional<SelectedGeometry> result;
  const auto& document = editor_.session.displayed_document();
  if (const auto plane = core::perspective_ancestor(document, selected, core::PerspectiveRole::plane);
      plane && editor_.perspective.perspective_plane_available(*plane)) {
    const auto matrix = document.world_matrix(selected);
    const auto inverse = matrix ? core::inverse(*matrix) : std::nullopt;
    const auto mapping = core::perspective_object_mapping(document, selected);
    if (inverse && mapping) for (const auto& item : editor_.frame.scene().items) {
      auto source = std::optional{item.source.text().empty() ? item.owner : item.source};
      while (source && *source != selected) source = document.parent_of(*source);
      if (!source || !item.perspective_source_item) continue;
      const auto& flat = *item.perspective_source_item;
      const auto bounds = core::transformed_bounds(flat.local_bounds,
          core::compose(*inverse, flat.world_matrix));
      if (!result) result = SelectedGeometry{bounds, *matrix, *mapping};
      else result->local_bounds = core::united(result->local_bounds, bounds);
    }
    if (result) return result;
  }
  const auto include = [&result](core::Rect local_bounds,
                                 core::AffineTransform world_matrix) {
    if (!result) {
      result = SelectedGeometry{local_bounds, world_matrix};
    } else if (result->world_matrix == world_matrix) {
      result->local_bounds = core::united(result->local_bounds, local_bounds);
    } else {
      result = SelectedGeometry{
          core::united(core::transformed_bounds(result->local_bounds,
                                                result->world_matrix),
                       core::transformed_bounds(local_bounds, world_matrix)),
          {}};
    }
  };
  for (const auto& proxy : editor_.frame.scene().manipulation_proxies)
    if (proxy.owner == selected && !document.motion_tracking.find(selected)) { // trackers have no transform gizmo
      const auto geometry = proxy.empty_parent ? empty_parent_geometry(proxy)
          : SelectedGeometry{proxy.local_bounds, proxy.world_matrix};
      include(geometry.local_bounds, geometry.world_matrix);
    }
  if (result) return result;

  // Generated objects and modifier nodes use their evaluated output. Prefer
  // direct ownership/modification; source matching is only a fallback for a
  // nested source that has no independently owned output. Otherwise selecting
  // an Instance master would union every linked replay into its bounds.
  const auto& items = editor_.frame.scene().items;
  for (const auto& item : items) {
    if (item.owner == selected ||
        std::ranges::find(item.modifiers, selected) != item.modifiers.end())
      include(item.local_bounds, item.world_matrix);
  }
  if (result) return result;
  for (const auto& item : items) {
    if (item.source == selected) include(item.local_bounds, item.world_matrix);
    for (const auto& layer : item.appearance_layers) {
      if (layer.source != selected || !layer.path) continue;
      const auto layer_world = core::compose(item.world_matrix, layer.replay_transform);
      include(layer.path->bounds, layer_world);
    }
  }
  return result;
}

std::optional<core::Point> ProductCanvas::pointer_in_parent(
    core::Point world) const {
  return pointer_in_parent(world, editor_.session.document());
}

std::optional<core::Point> ProductCanvas::pointer_in_parent(
    core::Point world, const core::Document& document) const {
  if (!editor_.session.selection().primary) return std::nullopt;
  if (const auto parent = document.parent_of(*editor_.session.selection().primary)) {
    const auto matrix = document.world_matrix(*parent);
    const auto inverse = matrix ? core::inverse(*matrix) : std::nullopt;
    return inverse ? std::optional<core::Point>{core::transform_point(*inverse, world)}
                   : std::nullopt;
  }
  // Fields and other non-rendering nodes still have an authored artboard space.
  // A DrawItem may be absent, or may carry a generated instance's transform.
  const auto* board = document.owning_artboard(*editor_.session.selection().primary);
  return board ? core::inverse_transformed_point(world, board->transform) : std::nullopt;
}

application::PhysicalSize ProductCanvas::physical_extent() const noexcept {
  const double ratio = devicePixelRatioF();
  return {static_cast<std::uint32_t>(std::max(0.0, std::round(width() * ratio))),
          static_cast<std::uint32_t>(std::max(0.0, std::round(height() * ratio)))};
}

std::uint64_t ProductCanvas::next_epoch() noexcept {
  static std::uint64_t epoch{};
  return ++epoch;
}

void ProductCanvas::initialize() {
  if (!isVisible() || physical_extent().empty()) return;
  scale_notice_->watch_particle_preparation([this] { return presenter_.metrics().particle_pipelines_preparing; });
  QWidget* overlay_host = window();
  if (text_overlay_host_ != overlay_host) {
    if (text_overlay_host_) text_overlay_host_->removeEventFilter(this);
    text_overlay_host_ = overlay_host;
    if (text_overlay_host_) text_overlay_host_->installEventFilter(this);
  }
  if (overlay_host && QGuiApplication::platformName().startsWith(QLatin1String("wayland")) &&
      text_editor_->parentWidget() != overlay_host) {
    // Wayland ignores top-level positions, so a tool window would edit away from the
    // text. Edit inside the window instead, as a native layer raised above the canvas.
    text_editor_->setParent(overlay_host, Qt::Widget);
    text_editor_->setAttribute(Qt::WA_DontCreateNativeAncestors);
    text_editor_->setAttribute(Qt::WA_NativeWindow);
    text_editor_->hide();
  }
  if (text_editor_->isWindow() && text_editor_->windowHandle() && overlay_host && overlay_host->windowHandle()) {
    text_editor_->windowHandle()->setTransientParent(overlay_host->windowHandle());
  }
  (void)presenter_.shutdown();
  (void)presenter_.submit(editor_.frame.scene(), camera_, width(), height(),
                          devicePixelRatioF(), current_renderer_overlay());
  sync_hdr_peak_override();  // The first swapchain already honours the monitor's override.
  if (!presenter_.initialize(native_canvas_target(*this), physical_extent(), next_epoch())) {
    report_failure();
  } else {
    // Wayland and Windows report the canvas monitor's HDR state; X11 never has HDR.
    const auto platform = QGuiApplication::platformName();
    if (platform.startsWith(QStringLiteral("wayland")) || platform == QStringLiteral("windows"))
      display_output_timer_.start();
    register_canvas_color_source({this,screen_window_handle(winId()),
        [this](const auto& points) { return presenter_.request_working_samples(points); },
        [this] { presenter_.poll_working_samples(); },
        [this] { return presenter_.working_color_revision(); }, {},
        [this] { return presenter_.begin_color_sample_snapshot(); },
        [this] { presenter_.end_color_sample_snapshot(); },
        [this](application::ColorSamplePoint p) {
          return current_projection().view_to_world({p.x/devicePixelRatioF(),p.y/devicePixelRatioF()});
        }, [this](const auto& effects) { return presenter_.begin_color_sample_snapshot(effects); }});
    update_overlays();
  }
}

bool ProductCanvas::event(QEvent* event) {
  if (event->type() == QEvent::DevicePixelRatioChange) (void)preview_physical_extent();
  // The resting color sliders go away when the canvas is clicked, scrolled or keyed (also through
  // application shortcuts), or loses focus. C and the modifiers keep them.
  switch (event->type()) {
    case QEvent::MouseButtonPress: case QEvent::TabletPress: case QEvent::Wheel:
    case QEvent::FocusOut: case QEvent::WindowDeactivate: case QEvent::Hide:
      dismiss_color_key_sliders();
      break;
    case QEvent::MouseMove: case QEvent::TabletMove: case QEvent::Enter:
      // The pointer is back over the canvas, so it no longer points at the sliders.
      if (freeform_hud_ && freeform_hud_->isVisible()) freeform_hud_->set_hovered(false);
      break;
    case QEvent::KeyPress: case QEvent::ShortcutOverride: {
      const int key = static_cast<QKeyEvent*>(event)->key();
      if (key != Qt::Key_C && key != Qt::Key_Shift && key != Qt::Key_Alt && key != Qt::Key_Control &&
          key != Qt::Key_Meta)
        dismiss_color_key_sliders();
      break;
    }
    default:
      break;
  }
  if (event->type() == QEvent::PaletteChange && presenter_.healthy() && !theme_refresh_pending_) {
    theme_refresh_pending_ = true;
    QTimer::singleShot(0, this, [this] {
      theme_refresh_pending_ = false;
      if (presenter_.healthy() && current_renderer_overlay() != last_submitted_overlay_) submit_scene();
    });
  }
  if (event->type() == QEvent::ShortcutOverride) {
    const auto* key = static_cast<QKeyEvent*>(event);
    if ((freeform_gesture_ && (key->key() == Qt::Key_Escape || key->key() == Qt::Key_C)) ||
        (key->key() == Qt::Key_C && !(key->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)) &&
         (freeform_context() ||
          (color_key_available() &&
           (paint_field_tool_active_ ? brush_color_key_available() : !object_color_slots().empty()))))) {
      event->accept(); return true;
    }
  }
  if (freeform_gesture_ && (event->type() == QEvent::FocusOut || event->type() == QEvent::Hide ||
      event->type() == QEvent::WindowDeactivate || event->type() == QEvent::UngrabMouse))
    finish_freeform_gesture({}, true);
  // A pen stroke whose release never arrives must not keep the canvas grabbed.
  if (pencil_tablet_gesture_ && (event->type() == QEvent::Hide || event->type() == QEvent::WindowDeactivate ||
      event->type() == QEvent::UngrabMouse)) {
    pencil_tablet_gesture_ = false;
    if (pencil_gesture_active_) cancel_pencil_stroke();
    if (mouseGrabber() == this) releaseMouse();
  }
  if ((spatial_view_drag_ || spatial_move_drag_) && (event->type()==QEvent::FocusOut || event->type()==QEvent::Hide ||
      event->type()==QEvent::WindowDeactivate || event->type()==QEvent::UngrabMouse)) end_spatial_viewport_gesture({},true);
  if (camera_navigation_mode_!=CameraNavigationMode::edit && event->type()==QEvent::ShortcutOverride) {
    const auto* key=static_cast<QKeyEvent*>(event);
    if (hotkeys().matches("CameraForward", *key) || hotkeys().matches("CameraBackward", *key) ||
        hotkeys().matches("CameraLeft", *key) || hotkeys().matches("CameraRight", *key)) {
      event->accept(); return true;
    }
  }
  if (event->type()==QEvent::FocusOut || event->type()==QEvent::Hide || event->type()==QEvent::WindowDeactivate)
    stop_camera_flight();
  if (spatial_drag_ && (event->type()==QEvent::Hide || event->type()==QEvent::WindowDeactivate ||
      event->type()==QEvent::UngrabMouse)) end_spatial_navigation({},true);
  if (motion_key_drag_ && (event->type() == QEvent::Hide || event->type() == QEvent::WindowDeactivate ||
      event->type() == QEvent::UngrabMouse)) cancel_motion_keys();
  if (event->type() == QEvent::FocusOut || event->type() == QEvent::WindowDeactivate ||
      (event->type() == QEvent::UngrabMouse && move_shortcut_drag_))
    cancel_move_shortcut();
  selection_transform_.event(event);
  zoom_gesture_.event(event);
  rotate_gesture_.event(event);
  if (event->type() == QEvent::FocusOut || event->type() == QEvent::WindowDeactivate || event->type() == QEvent::Hide)
    navigation_held_keys_.clear();
  if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::WindowDeactivate) {
    panning_ = false;
    cancel_primitive_draw();
  }
  return QWidget::event(event);
}

void ProductCanvas::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  QTimer::singleShot(0, this, [this] { initialize(); });
}

void ProductCanvas::hideEvent(QHideEvent* event) {
  QWidget::hideEvent(event);
  display_output_timer_.stop();
  // Native Wayland destroys the canvas surface on hide; release the swapchain
  // first. showEvent initializes a new one.
  if (QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) (void)presenter_.shutdown();
}

void ProductCanvas::paintEvent(QPaintEvent*) {
  // Native Skia presentation owns these pixels. Qt exposes the area underneath
  // hidden child controls (for example Pencil cleanup) without a tool gesture.
  // An expose at the settled view re-presents the retained frame; resizes and
  // views without one still submit the scene.
  if (!presenter_.healthy() || resize_commit_timer_.isActive()) return;
  NativeCanvasGeometry::synchronize(*this);
  if (pending_resize_extent_.empty() && !resize_settle_timer_.isActive() &&
      presenter_.present_last_frame(width(), height(), devicePixelRatioF())) return;
  if (!presenter_.healthy()) { report_failure(); return; }
  resize_commit_timer_.start();
}

void ProductCanvas::resizeEvent(QResizeEvent* event) {
  if (!fit_canvas_view_ && event->oldSize().width() > 0 && event->oldSize().height() > 0) {
    const auto old = core::make_canvas_projection(editor_.frame.scene().artboard_bounds,
        event->oldSize().width(), event->oldSize().height(), devicePixelRatioF(), camera_);
    camera_ = canvas_camera_at(editor_.frame.scene().artboard_bounds, width(), height(),
        old.view_to_world({event->oldSize().width() * 0.5, event->oldSize().height() * 0.5}), old.scale);
    camera_pan_ = {camera_.pan.x, camera_.pan.y};
  }
  if (zoomChanged) zoomChanged(zoom_scale());
  if (freeform_hud_ && freeform_hud_->isVisible()) freeform_hud_->dock();
  QWidget::resizeEvent(event);
  if (preview_physical_extent()) {
    const QSize old_size = event->oldSize();
    if (old_size.width() > 0 && old_size.height() > 0 &&
        selection_overlay_->overlay_visible()) {
      const double sx = static_cast<double>(event->size().width()) / old_size.width();
      const double sy = static_cast<double>(event->size().height()) / old_size.height();
      SelectionQuad scaled = selection_overlay_->selection_quad();
      for (QPointF& point : scaled) {
        point = {point.x() * sx, point.y() * sy};
      }
      selection_overlay_->set_selection(scaled, editor_.session.selection().ordered.size() == 1);
    }
    if (text_editor_->isVisible()) text_editor_->hide();
  }
}

// Resizes the presenter to the current physical extent. A device pixel ratio
// change alters it without a resize: Wayland reports the integer buffer scale
// before the fractional one, so a swapchain sized first would stay at 2x.
bool ProductCanvas::preview_physical_extent() {
  const auto extent = physical_extent();
  if (extent.empty()) {
    pending_resize_extent_ = {};
    resize_commit_timer_.stop(); resize_settle_timer_.stop();
    presenter_.suspend_zero_extent();
    return false;
  }
  if (!presenter_.healthy()) return false;
  if (!presenter_.preview_resize(extent)) { report_failure(); return false; }
  pending_resize_extent_ = extent;
  if (!resize_commit_timer_.isActive()) resize_commit_timer_.start();
  resize_settle_timer_.start();
  return true;
}

}  // namespace vecto::ui::windows
