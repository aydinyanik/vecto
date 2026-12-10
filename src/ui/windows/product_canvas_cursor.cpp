#include "product_canvas.hpp"
#include "character_edit_state.hpp"
#include "attribute_help.hpp"
#include "material_texture_overlay.hpp"
#include "attribute_tooltips.hpp"
#include "spectral_refraction_handles.hpp"
#include "lens_flare_canvas.hpp"
#include "spectral_light_selection.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"

#include <QtWidgets/QApplication>
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "../system_cursor.hpp"
#include "vecto/core/graph_field.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/shadow_space.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

QCursor ProductCanvas::cursor_for_handle(TransformHandle handle) const {
if (!layer_handle_refusal(handle).isEmpty()) return QCursor(Qt::ForbiddenCursor);
if (handle >= TransformHandle::perspective_0 && handle <= TransformHandle::perspective_8) {
const auto handles = perspective_handles();
const auto index = static_cast<unsigned>(handle) - static_cast<unsigned>(TransformHandle::perspective_0);
if (index < handles.size() && handles[index].properties == std::vector<std::string>{"perspective.horizon"})
return QCursor(Qt::SizeVerCursor);
return QCursor(Qt::SizeAllCursor);
}
if (handle == TransformHandle::pivot) return QCursor(Qt::SizeAllCursor);
if (handle == TransformHandle::maze_start || handle == TransformHandle::maze_end)
return QCursor(Qt::SizeAllCursor);
if (handle == TransformHandle::projected_light || handle == TransformHandle::projected_anchor)
return QCursor(Qt::SizeAllCursor);
if (handle == TransformHandle::east && origin_circle()) return QCursor(Qt::SizeHorCursor);
if (handle == TransformHandle::rotate) {
static QCursor rotate;
static SystemCursorRaster cached{0, 0.0};
// Native-resolution raster matching the theme cursors (Wayland buffer scale).
const auto raster = system_cursor_raster();
const int size = raster.pixels;
if (cached.pixels != size || cached.device_pixel_ratio != raster.device_pixel_ratio) {
QPixmap pixels(size, size);
pixels.fill(Qt::transparent);
QPainter painter(&pixels);
painter.setRenderHint(QPainter::Antialiasing);
painter.scale(size / 32.0, size / 32.0);
// Black with a white outline, like the system Move/Scale cursors.
const QPolygonF arrow{{25.5, 5.0}, {27.5, 12.0}, {20.5, 9.5}};
painter.setPen(QPen(Qt::white, 4.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
painter.setBrush(Qt::white);
painter.drawArc(QRectF(5.5, 5.5, 21.0, 21.0), 35 * 16, 270 * 16);
painter.drawPolygon(arrow);
painter.setPen(QPen(Qt::black, 2.0, Qt::SolidLine, Qt::RoundCap));
painter.drawArc(QRectF(5.5, 5.5, 21.0, 21.0), 35 * 16, 270 * 16);
painter.setPen(Qt::NoPen);
painter.setBrush(Qt::black);
painter.drawPolygon(arrow);
painter.end();
pixels.setDevicePixelRatio(raster.device_pixel_ratio);
const int hotspot = qRound(size * 0.5 / raster.device_pixel_ratio);
rotate = QCursor(pixels, hotspot, hotspot);
cached = raster;
}
return rotate;
}
if (handle == TransformHandle::bend_strength ||
handle == TransformHandle::deformer_secondary) return QCursor(Qt::CrossCursor);
if (handle == TransformHandle::effect_offset ||
handle == TransformHandle::field_position) return QCursor(Qt::SizeAllCursor);
if (handle == TransformHandle::effect_radius ||
handle == TransformHandle::field_width ||
handle == TransformHandle::field_radius) return QCursor(Qt::SizeHorCursor);
if (handle == TransformHandle::field_height || handle == TransformHandle::field_depth) return QCursor(Qt::SizeVerCursor);
if (handle == TransformHandle::field_size) return QCursor(Qt::SizeBDiagCursor);
if (handle == TransformHandle::field_rotation || handle == TransformHandle::effect_strength)
return cursor_for_handle(TransformHandle::rotate);
std::array<QPointF, 10> points{};
QPointF center;
if (is_transform_box_handle(handle)) {
const auto part = static_cast<TransformBoxPart>(transform_box_part_index(handle));
if (part == TransformBoxPart::rotate) return cursor_for_handle(TransformHandle::rotate);
const auto layout = transform_box_layout();
if (!layout || !transform_box_resizes(part)) return QCursor(Qt::SizeAllCursor);
points = transform_box_view_points(*layout);
center = (points[0] + points[2] + points[4] + points[6]) * 0.25;
handle = static_cast<TransformHandle>(transform_box_part_index(handle));
} else {
if (handle >= TransformHandle::primitive_parameter_0) return QCursor(Qt::CrossCursor);
points = transform_handle_points();
const auto& quad = selection_overlay_->selection_quad();
center = (quad[0] + quad[1] + quad[2] + quad[3]) * 0.25;
}
const QPointF direction = points[static_cast<std::size_t>(handle)] - center;
double degrees = std::atan2(direction.y(), direction.x()) * 180.0 / std::numbers::pi;
if (degrees < 0.0) degrees += 180.0;
const int orientation = static_cast<int>(std::lround(degrees / 45.0)) % 4;
if (orientation == 0) return QCursor(Qt::SizeHorCursor);
if (orientation == 1) return QCursor(Qt::SizeFDiagCursor);
if (orientation == 2) return QCursor(Qt::SizeVerCursor);
return QCursor(Qt::SizeBDiagCursor);
}

void ProductCanvas::update_handle_hover(QPointF point) {
  if(property("materialBoundsHelp").toBool()) {
    clear_attribute_help(this);setProperty("materialBoundsHelp",false);
  }
  const auto gradient = material_gradient_drag_
      ? std::optional<MaterialGradientHandle>{material_gradient_drag_->handle}
      : hit_material_gradient_handle(point);
  const auto next = gradient ? std::optional<TransformHandle>{}
                             : active_handle_ ? active_handle_ : hit_transform_handle(point);
  const bool changed = next != hovered_handle_ || gradient != hovered_material_gradient_handle_;
  hovered_handle_ = next; hovered_material_gradient_handle_ = gradient;
  if (changed || motion_hover_active_) {
    motion_hover_active_ = false;
    // Resize and rotate handles show no hover tooltip (owner request); the
    // remaining handle labels below are the only canvas-handle tooltips.
    QString tooltip;
    if (next == TransformHandle::maze_start) tooltip=QStringLiteral("Maze Start · drag to place manually, including inside a hole");
    if (next == TransformHandle::maze_end) tooltip=QStringLiteral("Maze End · drag to place manually, including inside a hole");
    if (next && *next >= TransformHandle::layout_width && *next <= TransformHandle::layout_line_gap)
      tooltip = layout_handles()[static_cast<unsigned>(*next) - static_cast<unsigned>(TransformHandle::layout_width)].label;
    if (next && *next >= TransformHandle::perspective_0 && *next <= TransformHandle::perspective_8) {
      const auto handles = perspective_handles();
      const auto index = static_cast<unsigned>(*next) - static_cast<unsigned>(TransformHandle::perspective_0);
      if (index < handles.size()) tooltip = QString::fromStdString(handles[index].label) +
          (handles[index].guide_parameter != PerspectiveGuideParameter::none ? QStringLiteral(" · guides only · Shift for precision")
              : QStringLiteral(" · Shift for precision · Alt-click to key · Right-click for animation/reset"));
    }
    setToolTip(tooltip);
  }
  if(!next && !gradient) {
    bool bounds_hover=false;
    const auto projection=current_projection();
    for(const auto& line:material_texture_bounds(editor_)) {
      const auto a=projection.world_to_view(line.first),b=projection.world_to_view(line.second);
      const double dx=b.x-a.x,dy=b.y-a.y,length=dx*dx+dy*dy;
      const double t=length>0?std::clamp(((point.x()-a.x)*dx+(point.y()-a.y)*dy)/length,0.,1.):0.;
      if(std::hypot(point.x()-a.x-t*dx,point.y()-a.y-t*dy)<=5.) {bounds_hover=true;break;}
    }
    if(bounds_hover) {
      bind_attribute_help(this,QStringLiteral("surface_material.texture.bounds_overlay"));
      setProperty("materialBoundsHelp",true);
    }
  }
  // A rig point (joint, free tip or free base) highlights under the pointer; of the
  // selection's handles only the move handle, which sits on a joint, yields to it.
  const bool pivot = hovered_handle_ == TransformHandle::pivot && origin_circle();
  const bool bone_tip = update_rig_point_hover(
      gradient || active_handle_ || (hovered_handle_ && !pivot) ? std::nullopt : std::optional{point});
  if (bone_tip) hovered_handle_.reset();
  if (gradient) setCursor(system_cursor(*gradient == MaterialGradientHandle::center
                              ? Qt::SizeAllCursor : Qt::CrossCursor));
  else if (hovered_handle_) setCursor(system_cursor(cursor_for_handle(*hovered_handle_)));
  else if (bone_tip) {}
  else if (text_tool_active_ || artistic_text_tool_active_ ||
           corner_tool_active_ || pen_tool_active_ || pencil_tool_active_ ||
           gradient_tool_active_ || blend_tool_active_ || blend_spine_pick_ || rig_chain_pick_ ||
           canvas_part_picking() ||
           !cryptomatte_pick_masks().empty())  // Cryptomatte picking in Mask mode
    setCursor(system_cursor(Qt::CrossCursor));
  else setCursor(system_cursor(Qt::ArrowCursor));
  if (changed && current_renderer_overlay() != last_submitted_overlay_) submit_scene();
}

void ProductCanvas::update_handle_drag(QPointF point) {
  if (active_handle_ && editor_.session.transaction_active()) gesture_updates_.offer(point);
}

void ProductCanvas::finish_handle_drag(QPointF point) {
  if (!active_handle_) return;
  gesture_updates_.flush(point);
  finish_perspective_handle(false);
  selection_transform_.clear_drag();
  handle_start_distribution_.reset();
  active_handle_.reset();
  handle_copy_drag_ = false;
  active_snap_.reset();
  handle_start_primitive_.reset();
  handle_start_generate_.reset();
  handle_start_deformer_.reset();
  handle_start_field_.reset();
  handle_start_effect_.reset();
  handle_start_effect_selection_.reset();
  graph_node_drag_.reset();
  transform_box_drag_.reset();
  (void)editor_.session.commit_transaction();
  submit_settled_gesture();
  update_handle_hover(point);
}

void ProductCanvas::submit_settled_gesture() {
  // The release goes straight from Interactive to Final, with no Preview picture or rest in
  // between: the Final frame yields to the next press, so starting it at once costs no latency.
  // Objects nothing reads keep their quality, which may already be Final.
  if (!has_material_parameter_mesh() &&
      editor_.frame.scene().quality != core::EvaluationQuality::final)
    (void)editor_.evaluation.request_evaluation_quality(
        core::EvaluationQuality::final, editor_.session.document().mutation_revision());
  presenter_.note_refinement();  // input may interrupt this frame (retry_final_refinement)
  submit_scene_and_overlays();
  changed_();
}

void ProductCanvas::schedule_final_quality() {
  const auto released_generation = editor_.session.document().mutation_revision();
  QTimer::singleShot(500, this, [this, released_generation] {
    if (editor_.session.document().mutation_revision() != released_generation ||
        has_material_parameter_mesh()) return;
    // A gesture on objects nothing reads leaves the Final picture on screen (a kept cached
    // frame or the kept quality): evaluating at Final again would only draw it once more.
    if (editor_.frame.scene().quality == core::EvaluationQuality::final) return;
    if (editor_.evaluation.request_evaluation_quality(
            core::EvaluationQuality::final, released_generation).ok) {
      presenter_.note_refinement();  // input may interrupt this frame (retry_final_refinement)
      submit_scene(); changed_();
    }
  });
}

void ProductCanvas::retry_final_refinement() {
  if (refinement_retry_pending_) return;
  refinement_retry_pending_ = true;
  const auto generation = editor_.session.document().mutation_revision();
  // A short rest: a new press abandons the retried frame again, so waiting longer only delays it.
  QTimer::singleShot(100, this, [this, generation] {
    refinement_retry_pending_ = false;
    // An edit since then schedules its own Final picture; a held button is a gesture in progress.
    if (editor_.session.document().mutation_revision() != generation ||
        editor_.frame.scene().quality != core::EvaluationQuality::final) return;
    if (QApplication::mouseButtons() != Qt::NoButton) {
      retry_final_refinement();
      return;
    }
    presenter_.note_refinement();
    submit_scene();
  });
}

void ProductCanvas::cancel_handle_drag() {
  if (!active_handle_) return;
  gesture_updates_.discard();
  finish_perspective_handle(true);
  selection_transform_.clear_drag();
  handle_start_distribution_.reset();
  active_handle_.reset();
  handle_copy_drag_ = false;
  active_snap_.reset();
  handle_start_primitive_.reset();
  handle_start_generate_.reset();
  handle_start_deformer_.reset();
  handle_start_field_.reset();
  handle_start_effect_.reset();
  handle_start_effect_selection_.reset();
  graph_node_drag_.reset();
  transform_box_drag_.reset();
  (void)editor_.session.cancel_transaction();
  submit_scene_and_overlays(); changed_();
}

ProductCanvas::EffectHandleLayout ProductCanvas::effect_handle_layout(bool require_parameter_mode) const {
  EffectHandleLayout layout;
  if ((require_parameter_mode && editor_.tools.widget_mode() != core::CanvasWidgetMode::parameter_widgets) ||
      editor_.session.selection().ordered.size() != 1 || !editor_.session.selected_effect()) return layout;
  const auto selection = *editor_.session.selected_effect();
  const auto* effects = editor_.session.displayed_document().effects.effect_entries(selection.definition, selection.effect);
  const auto found = effects ? std::ranges::find(*effects, selection.effect,
                                                  &core::EffectEntry::id)
                             : std::vector<core::EffectEntry>::const_iterator{};
  if (!effects || found == effects->end()) return layout;
  const bool two_pole = found->type == core::EffectType::recursive_repeat &&
      found->recursive_repeat.mode == core::RecursiveRepeatMode::two_pole;
  const bool center_effect = two_pole || found->type == core::EffectType::kaleidoscope ||
      found->type == core::EffectType::radial_blur || found->type == core::EffectType::transform ||
      found->type == core::EffectType::lens_distortion || found->type == core::EffectType::swirl ||
      found->type == core::EffectType::speed_lines || found->type == core::EffectType::lens_flare;
  const bool corner_pin = found->type == core::EffectType::corner_pin;
  const bool spectral = found->type == core::EffectType::spectral_refraction;
  auto geometry = find_selected_geometry();
  if (spectral && editor_.session.selection().primary) {
    const auto owner = *editor_.session.selection().primary;
    if (!geometry) geometry = SelectedGeometry{{}, editor_.session.displayed_document().world_matrix(owner).value_or(core::AffineTransform{})};
    // Match the effect's evaluated frame (including constraints), never its changing bounds.
    for (const auto& item : editor_.frame.scene().items) if (item.owner == owner)
      for (const auto& style : item.style_program) for (const auto& effect : style.effects)
        if (effect.effect == found->id) geometry->world_matrix = item.world_matrix;
    for (const auto& scope : editor_.frame.scene().paint_scopes)
      if (scope.owner == owner) for (const auto& style : scope.filters) for (const auto& effect : style.effects)
        if (effect.effect == found->id) geometry->world_matrix = {};
  }
  // An FX Layer has no artwork of its own: every FX on it works on what it reaches.
  if (editor_.session.selection().primary)
    for (const auto& scope : editor_.frame.scene().paint_scopes)
      if (scope.owner == *editor_.session.selection().primary &&
          (scope.filter_layer || center_effect || corner_pin)) {
        geometry = SelectedGeometry{scope.input_bounds,{}}; break;
      }
  if (!geometry || core::light_effect_without_shadow(found->type) ||
      (found->type != core::EffectType::gaussian_blur &&
       found->type != core::EffectType::transition &&
        !center_effect && !corner_pin && !spectral &&
       core::effect_category(found->type) !=
           core::EffectCategory::light_and_shadow)) return layout;

  // A Corner Pin's handles sit on its evaluated corners (graph writes included, so a pinned
  // artwork's handles lie on the surface), not on the hidden authored quad.
  std::optional<core::CornerPinSettings> evaluated_pin;
  if ((found->type == core::EffectType::transform || found->type == core::EffectType::lens_distortion || found->type == core::EffectType::swirl || corner_pin) && editor_.session.selection().primary) {
    const auto use_source=[&](const auto& styles,core::AffineTransform matrix) {
      for (const auto& style:styles) for (const auto& fx:style.effects)
        if (fx.effect==found->id) {
          const auto source = corner_pin ? fx.corner_pin_source_bounds : found->type == core::EffectType::lens_distortion
              ? fx.lens_reference_bounds : found->type == core::EffectType::swirl ? fx.swirl_source_bounds : fx.transform_source_bounds;
          if (!source.empty()) { geometry=SelectedGeometry{source,matrix}; if (corner_pin) evaluated_pin = fx.corner_pin; }
        }
    };
    for (const auto& item:editor_.frame.scene().items)
      if (item.owner==*editor_.session.selection().primary) use_source(item.style_program,item.world_matrix);
    for (const auto& scope:editor_.frame.scene().paint_scopes)
      if (scope.owner==*editor_.session.selection().primary) use_source(scope.filters,{});
  }
  const auto& bounds = geometry->local_bounds;
  const core::Point center{bounds.x + bounds.width * 0.5,
                           bounds.y + bounds.height * 0.5};
  layout.effect = *found;
  layout.selection = selection;
  layout.owner_to_world = geometry->world_matrix;
  if (spectral) {
    if (!spectral_effect_editable(editor_, selection)) return layout;
    if (const auto index = spectral_light_index(*this, editor_, *found)) {
      const auto handles = spectral_refraction_handles(found->spectral_refraction.lights[*index],
          layout.owner_to_world, current_projection().scale);
      layout.center = true; layout.count = handles.points.size(); layout.world_anchor = handles.points[0];
      std::copy(handles.points.begin(), handles.points.end(), layout.world_points.begin());
      std::copy(handles.handles.begin(), handles.handles.end(), layout.handles.begin());
    }
    return layout;
  }
  if (corner_pin) {
    if (bounds.empty() || (editor_.session.selection().primary && editor_.session.document().effective_lock(
        *editor_.session.selection().primary, core::LockScope::transform))) return layout;
    layout.corner_pin = true; layout.source_bounds = bounds; layout.count = 8;
    if (evaluated_pin) layout.effect.corner_pin = *evaluated_pin;
    layout.corner_pin_graph = corner_pin_graph_written(layout.selection);
    const auto pins = core::corner_pin_quad(layout.effect.corner_pin, bounds);
    for (unsigned i = 0; i < 4; ++i) {
      layout.world_quad[i] = layout.world_points[i] = core::transform_point(layout.owner_to_world, pins[i]);
      const auto next = pins[(i+1)%4];
      layout.world_points[4+i] = core::transform_point(layout.owner_to_world, {(pins[i].x+next.x)*.5, (pins[i].y+next.y)*.5});
    }
    layout.world_anchor = core::transform_point(layout.owner_to_world, center); return layout;
  }
  if (two_pole) {
    if (editor_.session.selection().primary && editor_.session.document().effective_lock(
        *editor_.session.selection().primary, core::LockScope::transform)) return layout;
    const auto& repeat = found->recursive_repeat;
    layout.center = true; layout.source_bounds = bounds; layout.count = 2;
    layout.world_points[0] = core::transform_point(layout.owner_to_world,
        {center.x + repeat.pole_a_x, center.y + repeat.pole_a_y});
    layout.world_points[1] = core::transform_point(layout.owner_to_world,
        {center.x + repeat.pole_b_x, center.y + repeat.pole_b_y});
    layout.world_anchor = layout.world_points[0];
    return layout;
  }
  if (found->type == core::EffectType::lens_flare) {
    // Light, outer ring and Lens Center from the evaluated flare (artboard units).
    if (const auto* flare = selected_lens_flare(found->id)) {
      const auto guide = lens_flare_canvas_layout(*flare, found->lens_flare);
      layout.center = true;
      layout.source_bounds = bounds;
      layout.count = 3;
      layout.world_points[0] = guide.light;
      layout.world_points[1] = guide.ring;
      layout.world_points[2] = guide.center;
      layout.world_anchor = guide.light;
    }
    return layout;
  }
  if (found->type == core::EffectType::speed_lines) {
    // Center (relative to the owner or its Center Object) and the clear-zone corner.
    const auto& s = found->speed_lines;
    layout.center = true; layout.source_bounds = bounds; layout.count = 2;
    core::Point origin = center;
    if (found->speed_lines_center)
      if (const auto object = editor_.session.displayed_document().world_matrix(*found->speed_lines_center))
        if (const auto to_owner = core::inverse(layout.owner_to_world))
          origin = core::transform_point(*to_owner, core::transform_point(*object, {}));
    const core::Point middle{origin.x + s.center_x, origin.y + s.center_y};
    const double angle = s.clear_rotation * std::numbers::pi / 180.;
    const double w = s.clear_width * .5, h = s.clear_height * .5;
    layout.world_points[0] = core::transform_point(layout.owner_to_world, middle);
    layout.world_points[1] = core::transform_point(layout.owner_to_world,
        {middle.x + std::cos(angle) * w - std::sin(angle) * h, middle.y + std::sin(angle) * w + std::cos(angle) * h});
    layout.world_anchor = layout.world_points[0];
    return layout;
  }
  if(found->type==core::EffectType::light_rays) {
    layout.center=true;layout.count=1;layout.source_bounds=bounds;
    if(const auto* item=find_selected_item()) for(const auto& style:item->style_program) for(const auto& fx:style.effects)
      if(fx.effect==found->id && !fx.projected_source_bounds.empty()) layout.source_bounds=fx.projected_source_bounds;
    const core::Point origin{layout.source_bounds.x+layout.source_bounds.width*.5,layout.source_bounds.y+layout.source_bounds.height*.5};
    layout.world_anchor=core::transform_point(layout.owner_to_world,origin);
    layout.world_points[0]=core::transform_point(layout.owner_to_world,{origin.x+found->projected_light_x,origin.y+found->projected_light_y});return layout;
  }
  if (found->type == core::EffectType::transform) {
    // The Move tool's box around the transformed artwork (product_canvas_transform_box.cpp).
    layout.transform_box = !bounds.empty();
    layout.source_bounds = bounds;
    layout.world_anchor = core::transform_point(layout.owner_to_world, center);
    return layout;
  }
  if (center_effect) {
    layout.center = true; layout.source_bounds = bounds; layout.count = 1;
    const core::Point offset = found->type == core::EffectType::radial_blur
        ? core::Point{found->radial_blur_center_x, found->radial_blur_center_y}
        : found->type == core::EffectType::lens_distortion ? core::Point{found->lens_distortion.center_x,found->lens_distortion.center_y}
        : found->type == core::EffectType::swirl ? core::Point{found->swirl.center_x,found->swirl.center_y}
        : core::Point{found->kaleidoscope.center_x, found->kaleidoscope.center_y};
    layout.world_anchor = core::transform_point(layout.owner_to_world, center);
    layout.world_points[0] = core::transform_point(layout.owner_to_world,
        {center.x + offset.x, center.y + offset.y});
    if (found->type == core::EffectType::swirl) {
      layout.count = 3; layout.world_anchor = layout.world_points[0];
      layout.world_points[1] = core::transform_point(layout.owner_to_world,
          {center.x + offset.x + found->swirl.distance, center.y + offset.y});
      const double angle = (std::remainder(found->swirl.strength, 360.) - 90.) * std::numbers::pi / 180.;
      const auto tip = core::transform_point(layout.owner_to_world,
          {center.x + offset.x + std::cos(angle), center.y + offset.y + std::sin(angle)});
      const core::Point direction{tip.x-layout.world_anchor.x, tip.y-layout.world_anchor.y};
      // Keep the angular handle outside the radius outline, including at small distances or zoom levels.
      const double reach = found->swirl.distance + 36. / std::max(1.e-9,
          std::hypot(direction.x, direction.y) * current_projection().scale);
      layout.world_points[2] = {layout.world_anchor.x + reach*direction.x, layout.world_anchor.y + reach*direction.y};
    }
    return layout;
  }
  if (found->type == core::EffectType::transition) {
    if (bounds.width <= 0 || bounds.height <= 0) return layout;
    const auto handles = core::transition_handle_layout(found->transition,bounds);
    layout.transition = true; layout.source_bounds = bounds; layout.count = handles.count;
    layout.world_anchor = core::transform_point(layout.owner_to_world,handles.anchor);
    for (std::size_t i=0;i<handles.count;++i) {
      layout.world_points[i] = core::transform_point(layout.owner_to_world,handles.points[i]);
      layout.handles[i] = static_cast<TransformHandle>(static_cast<unsigned>(TransformHandle::transition_progress)+static_cast<unsigned>(handles.roles[i]));
    }
    return layout;
  }
  if (found->type == core::EffectType::projected_shadow) {
#include "product_canvas_projected_shadow_layout.inc"
    return layout;
  }
  layout.shadow = found->type == core::EffectType::drop_shadow ||
      found->type == core::EffectType::inner_shadow;
  if (layout.shadow) {
    const auto delta = core::transform_point(
        core::shadow_offset_basis(found->shadow_space, geometry->world_matrix), found->shadow_offset);
    const core::Point offset{center.x + delta.x, center.y + delta.y};
    layout.world_anchor = core::transform_point(geometry->world_matrix, center);
    layout.world_points[0] = core::transform_point(geometry->world_matrix, offset);
    layout.world_points[1] = core::transform_point(geometry->world_matrix,
        {bounds.x + bounds.width + delta.x + found->blur_radius,
         offset.y});
    layout.count = 2;
  } else {
    const core::Point edge{bounds.x + bounds.width, center.y};
    layout.world_anchor = core::transform_point(geometry->world_matrix, edge);
    layout.world_points[0] = core::transform_point(geometry->world_matrix,
        {edge.x + found->blur_radius, edge.y});
    layout.count = 1;
  }
  return layout;
}

std::optional<TransformHandle> ProductCanvas::hit_effect_handle(
    QPointF point) const {
  const auto layout = effect_handle_layout();
  const auto projection = current_projection();
  for (std::size_t index = layout.count; index-- > 0;) {
    if (layout.projected && layout.effect.projected_silhouette && index == 1) continue;
    const auto projected = projection.world_to_view(layout.world_points[index]);
    if (!QRectF(projected.x - 12.0, projected.y - 12.0, 24.0, 24.0).contains(point))
      continue;
    if (layout.projected) return static_cast<TransformHandle>(
        static_cast<unsigned>(TransformHandle::projected_light) + index);
    if (layout.transition || layout.effect.type == core::EffectType::spectral_refraction) return layout.handles[index];
    if (layout.corner_pin) return static_cast<TransformHandle>(static_cast<unsigned>(TransformHandle::corner_pin_0) + index);
    if (layout.effect.type == core::EffectType::swirl && index == 2) return TransformHandle::effect_strength;
    if (layout.effect.type == core::EffectType::lens_flare)
      return index == 0 ? TransformHandle::effect_offset : index == 1 ? TransformHandle::effect_radius : TransformHandle::effect_strength;
    if (layout.effect.type == core::EffectType::recursive_repeat || layout.effect.type == core::EffectType::swirl ||
        layout.effect.type == core::EffectType::speed_lines)
      return index == 0 ? TransformHandle::effect_offset : TransformHandle::effect_radius;
    return (layout.center || (layout.shadow && index == 0)) ? TransformHandle::effect_offset
                                       : TransformHandle::effect_radius;
  }
  return std::nullopt;
}

std::optional<QRect> ProductCanvas::effect_parameter_handle_geometry(
    std::size_t index) const {
  const auto layout = effect_handle_layout();
  if (index >= layout.count) return std::nullopt;
  if (layout.projected && layout.effect.projected_silhouette && index == 1) return std::nullopt;
  const auto point = current_projection().world_to_view(layout.world_points[index]);
  return QRectF(point.x - 12.0, point.y - 12.0, 24.0, 24.0).toAlignedRect();
}

core::Point ProductCanvas::SelectedGeometry::to_world(core::Point point) const {
return projection ? projection->map(point).value_or(core::Point{})
      : core::transform_point(world_matrix, point);
}

bool ProductCanvas::begin_extrude_handle_drag(
    TransformHandle handle, QPointF point) {
  if (handle != TransformHandle::extrude_vector) return false;
  const auto layout = extrude_handle_layout();
  const auto id = editor_.session.selection().primary;
  const auto* generate = id ? editor_.session.document().find_generate_modifier(*id) : nullptr;
  if (!layout.visible || !generate ||
      editor_.session.document().effective_lock(*id, core::LockScope::transform) ||
      !editor_.session.begin_transaction("Extrude Vector Drag").ok) return true;
  active_handle_ = handle;
  gesture_updates_.begin_gesture();
  handle_start_view_ = point;
  handle_start_projection_ = current_projection();
  handle_start_world_inverse_ = layout.world_inverse;
  handle_start_pointer_local_ = layout.local_handle;
  handle_start_generate_ = *generate;
  return true;
}

bool ProductCanvas::apply_extrude_handle_sample(QPointF point) {
  if (!active_handle_ || *active_handle_ != TransformHandle::extrude_vector ||
      !handle_start_generate_) return false;
  const auto sample_world = handle_start_projection_.view_to_world({point.x(), point.y()});
  const auto sample = core::transform_point(handle_start_world_inverse_, sample_world);
  const auto& generate = *handle_start_generate_;
  const double start_radians = generate.direction * std::numbers::pi / 180.0;
  const core::Point center{
      handle_start_pointer_local_.x - std::cos(start_radians) * generate.distance,
      handle_start_pointer_local_.y - std::sin(start_radians) * generate.distance};
  core::Point vector{sample.x - center.x, sample.y - center.y};
  const double raw_distance = std::hypot(vector.x, vector.y);
  double direction = raw_distance > 1.0e-9
      ? std::atan2(vector.y, vector.x) * 180.0 / std::numbers::pi
      : generate.direction;
  const bool control = handle_modifiers_.testFlag(Qt::ControlModifier);
  const bool shift = handle_modifiers_.testFlag(Qt::ShiftModifier);
  const bool angle_snapping = control || shift ||
      (snap_preferences_.enabled && snap_preferences_.angles);
  if (angle_snapping) {
    direction = core::snapped_rotation_delta_degrees(
        direction, snap_preferences_, control, shift);
    const double radians = direction * std::numbers::pi / 180.0;
    vector = {std::cos(radians) * raw_distance, std::sin(radians) * raw_distance};
    if (const auto world = editor_.session.document().world_matrix(generate.id)) {
      active_snap_ = core::SnapResult{};
      active_snap_->target_class = core::SnapClass::angle_constraint;
      active_snap_->snapped_world = core::transform_point(
          *world, {center.x + vector.x, center.y + vector.y});
      active_snap_->overlays.push_back({core::SnapOverlayPrimitive::Kind::line,
          core::transform_point(*world, center), active_snap_->snapped_world, "ANG"});
    }
  } else active_snap_.reset();
  const auto result = editor_.properties.stream_properties({
      {std::string(core::kGenerateDistance), std::max(0.000001, raw_distance)},
      {std::string(core::kExtrudeDirection), direction}});
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else { submit_scene_and_overlays(); }
  return true;
}

auto ProductCanvas::extrude_handle_layout() const -> ExtrudeHandleLayout {
ExtrudeHandleLayout layout;
if (!editor_.session.selection().primary ||
editor_.tools.widget_mode() != core::CanvasWidgetMode::parameter_widgets) return layout;
const auto id = *editor_.session.selection().primary;
const auto* generate = editor_.session.document().find_generate_modifier(id);
const auto world = generate ? editor_.session.document().world_matrix(id)
                : std::optional<core::AffineTransform>{};
const auto inverse = world ? core::inverse(*world)
               : std::optional<core::AffineTransform>{};
if (!generate || generate->kind != core::GenerateModifierKind::extrude ||
!world || !inverse) return layout;

core::Rect source_bounds{};
bool has_source_bounds{};
const auto belongs_to_source = [&](core::Uuid owner) {
while (const auto parent = editor_.session.document().parent_of(owner)) {
if (*parent == id) return true;
owner = *parent;
}
return false;
};
for (const auto& item : editor_.frame.scene().items) {
if (!belongs_to_source(item.owner) || item.local_bounds.empty()) continue;
const auto local_bounds = core::transformed_bounds(
item.local_bounds, core::compose(*inverse, item.world_matrix));
source_bounds = has_source_bounds ? core::united(source_bounds, local_bounds)
                        : local_bounds;
has_source_bounds = true;
}
if (!has_source_bounds) {
for (const auto& proxy : editor_.frame.scene().manipulation_proxies) {
if (!belongs_to_source(proxy.owner) || proxy.local_bounds.empty()) continue;
const auto local_bounds = core::transformed_bounds(
proxy.local_bounds, core::compose(*inverse, proxy.world_matrix));
source_bounds = has_source_bounds ? core::united(source_bounds, local_bounds)
                          : local_bounds;
has_source_bounds = true;
}
}
if (has_source_bounds) {
layout.local_center = {source_bounds.x + source_bounds.width * 0.5,
             source_bounds.y + source_bounds.height * 0.5};
}
const double radians = generate->direction * std::numbers::pi / 180.0;
layout.local_handle = {
layout.local_center.x + std::cos(radians) * generate->distance,
layout.local_center.y + std::sin(radians) * generate->distance};
layout.world_center = core::transform_point(*world, layout.local_center);
layout.world_handle = core::transform_point(*world, layout.local_handle);
layout.world_matrix = *world;
layout.world_inverse = *inverse;
layout.visible = true;
return layout;
}

void ProductCanvas::configure_field_heat_map_timer() {
  field_heat_map_timer_.setInterval(16);
  connect(&field_heat_map_timer_, &QTimer::timeout, this, [this] {
    (void)field_heat_map_job_.poll();
    // Any overlay build can collect the finished map, and most never submit (hover, hit tests,
    // key events). So deliver what has not reached a frame, whoever collected it. A submit
    // whose overlay has no heat map must not repeat forever, so this attempt counts as delivered.
    if (field_heat_map_job_.map() != field_heat_map_pixels_ || field_heat_map_overlay_ != field_heat_map_delivered_) {
      if (field_heat_map_job_.map() == field_heat_map_pixels_) field_heat_map_delivered_ = field_heat_map_overlay_;
      submit_scene();
    }
    if (!field_heat_map_job_.busy() && field_heat_map_job_.map() == field_heat_map_pixels_ &&
        field_heat_map_overlay_ == field_heat_map_delivered_) field_heat_map_timer_.stop();
  });
}

void ProductCanvas::set_field_heat_map_visible(bool value) {
  if (show_field_heat_map_ == value) return;
  show_field_heat_map_ = value;
  if (!value) {
    field_heat_map_timer_.stop();
    field_heat_map_job_.clear();
    field_heat_map_capture_key_.reset();
    field_heat_map_pixels_.reset();
    field_heat_map_overlay_.reset();
    field_heat_map_delivered_.reset();
  }
  submit_scene();
}

void ProductCanvas::append_field_heat_map(renderer::CanvasOverlay& overlay) const {
  // A selected Paint Field always previews its values, in its overlay color.
  const bool paint_preview = selected_paint_field() != nullptr;
  const auto graph_field = editor_.node_graphs.graph_viewport_field();
  if (!show_field_heat_map_ && !paint_preview && !graph_field) return;
  if (paint_preview)
    overlay.field_heat_map_color = kPaintFieldOverlayColors[paint_field_overlay_color() % kPaintFieldOverlayColors.size()].second;
  (void)field_heat_map_job_.poll();
  const auto visible = visible_world_bounds();
  const FieldHeatMapCaptureKey key{editor_.session.document_session_generation(),
      editor_.session.displayed_document().mutation_revision(), editor_.frame.scene().generation,
      graph_field ? editor_.node_graphs.graph_viewport_preview()->generation : editor_.session.selection_intent_generation(),
      visible,
      double(editor_.timeline.current_frame()),
      overlay.interaction_active || editor_.timeline.playing() ? 128u : 256u};
  if (field_heat_map_capture_key_ != key) {
    if (field_heat_map_capture_key_ && field_heat_map_capture_key_->session != key.session)
      field_heat_map_job_.clear();
    const auto selection = graph_field ? std::vector{graph_field->target} : editor_.session.selection().ordered;
    auto request = core::capture_field_heat_map(graph_field ? *graph_field->document : editor_.session.displayed_document(),
        selection, key.visible_world, editor_.frame.image_resolver(), key.resolution,
        [this](const auto& document, const auto& source, double frame, core::Rect& bounds) {
          return editor_.frame.drawing_field_pixels(document, source, frame, bounds);
        }, key.frame,
        core::FieldHeatMapGrowthInputs{graph_field ? nullptr : &editor_.session.document(), editor_.frame.quality(),
            [this](const core::Document& document, const core::RenderedSourceRequest& request, std::string& error) {
              return editor_.frame.rendered_field_source(document, request, error);
            }});
    if (graph_field && !graph_field->identity.text().empty())
      for (auto& source : request.sources) source.field.id = graph_field->identity;
    field_heat_map_job_.request(std::move(request));
    field_heat_map_capture_key_ = key;
  }
  const auto& pixels = field_heat_map_job_.map();
  if (field_heat_map_pixels_ != pixels) {
    field_heat_map_pixels_ = pixels;
    field_heat_map_overlay_ = pixels
        ? std::make_shared<const renderer::FieldHeatMapOverlay>(*pixels) : nullptr;
  }
  overlay.field_heat_map = field_heat_map_overlay_;
  if (field_heat_map_job_.busy() || field_heat_map_overlay_ != field_heat_map_delivered_) {
    if (!field_heat_map_timer_.isActive()) field_heat_map_timer_.start();
  } else {
    field_heat_map_timer_.stop();
  }
}

void ProductCanvas::begin_gradient_sampling(
    const core::AppearanceEntrySelection& selection, int spacing) {
  cancel_gradient_sampling();
  pen_tool_active_ = false; node_tool_active_ = false; corner_tool_active_ = false;
  cancel_pencil_tool_state();
  text_tool_active_ = false;
  pen_hover_view_.reset(); (void)editor_.paths.deactivate_pen();
  if (editor_.session.text_edit()) (void)editor_.text.commit_text_edit();
  text_editor_->hide();
  gradient_sampling_.emplace(GradientSampling{});
  gradient_sampling_->selection = selection;
  gradient_sampling_->document_revision = editor_.session.document().mutation_revision();
  gradient_sampling_->owner_selection = editor_.session.selection();
  gradient_sampling_->spacing = std::clamp(spacing, 1, 128);
  gradient_sampling_->until_next = gradient_sampling_->spacing;
  setFocus(Qt::ShortcutFocusReason); setCursor(system_cursor(Qt::CrossCursor));
}

void ProductCanvas::begin_gradient_sample_stroke(QPointF view) {
  if (!gradient_sampling_ || gradient_sampling_->drawing || gradient_sample_readback_.busy()) return;
  auto& sampling = *gradient_sampling_;
  sampling.screen_dc = acquire_screen_capture();
  if (!sampling.screen_dc || !screen_cursor_position(&sampling.last_screen)) {
    cancel_gradient_sampling(); return;
  }
  sampling.drawing = true; sampling.distance = 0.0;
  sampling.until_next = sampling.spacing; sampling.samples.clear();
  sampling.world_points.clear();
  const auto pixel = sample_screen_color(sampling.screen_dc, sampling.last_screen);
  sampling.samples.push_back({0.0, pixel});
  sampling.world_points.push_back(current_projection().view_to_world(
      {view.x(), view.y()}));
  grabMouse(system_cursor(Qt::CrossCursor)); grabKeyboard(); submit_scene();
}

void ProductCanvas::update_gradient_sample_stroke(QPointF view) {
  if (!gradient_sampling_ || !gradient_sampling_->drawing) return;
  auto& sampling = *gradient_sampling_;
  ScreenPoint current{}; if (!screen_cursor_position(&current)) return;
  const double dx = current.x - sampling.last_screen.x;
  const double dy = current.y - sampling.last_screen.y;
  const double segment = std::hypot(dx, dy);
  if (segment > 1.0e-9) {
    double consumed{};
    while (segment - consumed + 1.0e-9 >= sampling.until_next &&
           sampling.samples.size() < 1023U) {
      consumed += sampling.until_next;
      const double amount = consumed / segment;
      const int x = static_cast<int>(std::lround(sampling.last_screen.x + dx * amount));
      const int y = static_cast<int>(std::lround(sampling.last_screen.y + dy * amount));
      const auto pixel = sample_screen_color(sampling.screen_dc, {x,y});
      sampling.samples.push_back({sampling.distance + consumed, pixel});
      sampling.until_next = sampling.spacing;
    }
    sampling.until_next -= segment - consumed;
    sampling.distance += segment;
    sampling.last_screen = current;
  }
  const auto world = current_projection().view_to_world({view.x(), view.y()});
  if (sampling.world_points.empty() ||
      std::hypot(world.x - sampling.world_points.back().x,
                 world.y - sampling.world_points.back().y) > 0.25)
    sampling.world_points.push_back(world);
  submit_scene();
}

void ProductCanvas::finish_gradient_sample_stroke(QPointF view) {
  if (!gradient_sampling_ || !gradient_sampling_->drawing) return;
  update_gradient_sample_stroke(view);
  auto& active = *gradient_sampling_;
  if (active.screen_dc && active.distance > 1.0e-9 &&
      (active.samples.empty() || active.samples.back().distance < active.distance)) {
    const auto pixel = sample_screen_color(active.screen_dc, active.last_screen);
    active.samples.push_back({active.distance, pixel});
  }
  active.drawing = false;
  if (mouseGrabber() == this) releaseMouse();
  std::vector<CanvasColorSample> sources;
  for (const auto& sample : active.samples) sources.push_back(sample.source);
  gradient_sample_readback_.start(sources, [this](auto colors) {
    if (!gradient_sampling_) return;
    auto sampling = std::move(*gradient_sampling_);
    gradient_sampling_.reset();
    if (sampling.screen_dc) release_screen_capture(sampling.screen_dc);
    if (keyboardGrabber() == this) releaseKeyboard();
    unsetCursor();
    if (colors && colors->size() >= 2 && sampling.distance > 1.0e-9 &&
        editor_.session.document().mutation_revision() == sampling.document_revision &&
        editor_.session.selection() == sampling.owner_selection && !editor_.session.transaction_active()) {
      std::vector<core::GradientSample> stops;
      for (std::size_t i=0; i<colors->size(); ++i)
        stops.push_back({std::clamp(sampling.samples[i].distance/sampling.distance,0.0,1.0),(*colors)[i]});
      stops.front().offset=0; stops.back().offset=1;
      const auto result = editor_.appearance.set_sampled_gradient(
          sampling.selection,stops,std::min<std::size_t>(256,stops.size()));
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else changed_();
    }
    submit_scene_and_overlays();
  });
}

void ProductCanvas::cancel_gradient_sampling() {
  gradient_sample_readback_.cancel();
  if (!gradient_sampling_) return;
  if (gradient_sampling_->screen_dc)
    release_screen_capture( gradient_sampling_->screen_dc);
  gradient_sampling_.reset();
  if (mouseGrabber() == this) releaseMouse();
  if (keyboardGrabber() == this) releaseKeyboard();
  unsetCursor(); submit_scene_and_overlays();
}

}  // namespace vecto::ui::windows
