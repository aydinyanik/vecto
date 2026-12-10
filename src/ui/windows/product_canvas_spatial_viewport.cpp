#include "vecto/core/particle_output.hpp"
#include "vecto/core/parametric_3d.hpp"
#include "vecto/core/camera_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/alembic_markers.hpp"
#include "vecto/core/catcher_outline.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "product_canvas.hpp"
#include "../../renderer/canvas_view_presentation.hpp"
#include "solved_camera_field.hpp"
#include "camera_gizmo_overlay.hpp"
#include "product_canvas_path_tracer.hpp"
#include "path_tracer_views.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "hotkey_preferences.hpp"
#include "../system_cursor.hpp"
#include "../tablet_input.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
bool has_native_gltf(const core::Document& document) {
  return std::ranges::any_of(document.raster.images(),[&](const auto& image) {
    return image.gltf && core::enclosing_layer_3d(document,image.id).has_value();
  });
}
}
bool ProductCanvas::native_layers_ready(bool settled) const {
  return path_tracer_ && path_tracer_->ready(editor_.frame.scene(),settled);
}
std::string ProductCanvas::native_layers_readiness() const {
  return path_tracer_ ? path_tracer_->readiness(editor_.frame.scene()) : "No native renderer";
}
bool ProductCanvas::source_transform_gizmo_visible() const {return spatial_move_layout().has_value();}

std::optional<core::CameraView> ProductCanvas::spatial_editor_view(const core::Uuid& id) const {
  const auto* board=editor_.session.displayed_document().find_artboard(id);
  if (!board) return {};
  if (const auto* view=editor_.frame.editor_camera(); view && view->artboard==id) return view->camera;
  // The camera the frame was rendered with: a graph-driven output camera (a Solved Camera, TRACK-003)
  // has its published pose only there (the displayed document shows its authored channels).
  for (const auto& item:editor_.frame.scene().items.view())
    if (item.spatial_card && item.artboard_owner==id) return item.spatial_card->camera;
  // Without a card on the board (a 3-D Layer of catchers, lights or traced content only), the camera its
  // 3-D Layers are traced through, as evaluated (TRACK-004 WRAP-B fix).
  if (const auto& layers=editor_.frame.scene().layers_3d)
    for (const auto& layer:layers->layers) if (layer.key.artboard==id && layer.camera) return *layer.camera;
  return core::output_camera_view(editor_.session.displayed_document(),*board);
}
std::optional<core::Uuid> ProductCanvas::spatial_scene_board() const {
  const auto& scene=editor_.frame.scene();
  const auto active=editor_.session.active_artboard_id();
  // Camera-only reprojection retains generation. Ordinary hover and orbit never
  // rescan the document or allocate a second scene for this fixed-size overlay.
  if (spatial_visibility_generation_!=scene.generation || spatial_visibility_session_!=editor_.session.document_session_generation() ||
      spatial_visibility_active_!=active) {
    spatial_visibility_generation_=scene.generation;
    spatial_visibility_session_=editor_.session.document_session_generation();
    spatial_visibility_active_=active;
    spatial_visibility_board_.reset();
    for (const auto& item:scene.items) if (item.spatial_card || core::spatial_particle_batch(item)) {
      spatial_visibility_board_=item.artboard_owner;
      if (item.artboard_owner==active) break;
    }
    // 3-D particle systems draw from paint commands and have no DrawItems.
    if (!spatial_visibility_board_ && scene.layers_3d) {
      const auto find_particles=[&](const auto& program) {
        for (const auto& command:program) if (command.operation==core::Layer3DPaintOperation::draw_particles && command.particles) {
          spatial_visibility_board_=command.particles->artboard;
          if (spatial_visibility_board_==active) return true;
        }
        return false;
      };
      if (!find_particles(scene.layers_3d->outer_program))
        for (const auto& layer:scene.layers_3d->layers) if (find_particles(layer.body_program)) break;
    }
    if (!spatial_visibility_board_ && scene.layers_3d) for (const auto& layer:scene.layers_3d->layers) {
      if (layer.participants.empty()) continue;
      spatial_visibility_board_=layer.key.artboard;
      if (layer.key.artboard==active) break;
    }
    // A 3D Spline that is a card draws no item of its own; it still makes its board a 3D view.
    if (!spatial_visibility_board_) for (const auto& spline:editor_.session.displayed_document().splines_3d.all()) {
      const auto* owner=editor_.session.displayed_document().owning_artboard(spline.id);
      if (!owner || !core::spatial_inherited(editor_.session.displayed_document(),spline.id)) continue;
      spatial_visibility_board_=owner->id;
      if (owner->id==active) break;
    }
    if (!spatial_visibility_board_) for (const auto& group:editor_.session.displayed_document().groups())
      if (group.alembic_proxy) {
        spatial_visibility_board_=editor_.session.displayed_document().owning_artboard(group.id)->id;
        if (spatial_visibility_board_==active) break;
      }
  }
  return spatial_visibility_board_;
}
std::optional<core::ViewOrientationGizmo> ProductCanvas::view_orientation_layout() const {
  if (width()<160 || height()<160) return {};
  const auto board=spatial_scene_board();
  const auto view=board?spatial_editor_view(*board):std::nullopt;
  if (!view) return {};
  auto gizmo=core::make_view_orientation_gizmo(*view,{width()-(height()<270?96.:66.),70.});
  const auto* owner=editor_.session.displayed_document().find_artboard(*board);
  gizmo.camera_available=owner && owner->output_camera.has_value();
  gizmo.camera_locked=camera_navigation_locked_ && gizmo.camera_available;
  gizmo.path_tracer_available=path_tracer_available();
  gizmo.path_tracer_on=path_tracer_ && path_tracer_->enabled();
  gizmo.gizmo_local=spatial_gizmo_local_;
  if (height()<270)
    for (unsigned i=0;i<gizmo.controls.size();++i) gizmo.controls[i]={width()-24.,24.+36*i};
  return gizmo;
}
std::optional<ProductCanvas::SpatialMoveContext> ProductCanvas::spatial_move_context(bool for_move) const {
  if (camera_navigation_mode_!=CameraNavigationMode::edit || !editor_.session.selection().primary) return {};
  // Node tool on a 3D Spline: the gizmo moves the selected points instead of the object.
  if (auto points=spline_3d_point_move_context()) return points;
  if (!for_move && !move_shortcut_held_ && !spatial_move_drag_ && (
      editor_.tools.widget_mode()!=core::CanvasWidgetMode::transform_box || node_tool_active_ || corner_tool_active_ ||
      pen_tool_active_ || pencil_tool_active_ || gradient_tool_active_ || primitive_tool_kind_ ||
      text_tool_active_ || artistic_text_tool_active_ || shape_builder_tool_active_ || point_cloud_tool_active_ ||
      paint_field_tool_active_ || blend_tool_active_ || stroke_width_tool_active_ || editor_.session.text_edit())) return {};
  const auto& doc=editor_.session.displayed_document();
  const auto id=*editor_.session.selection().primary;
  if (!core::spatial_inherited(doc,id) || doc.effective_lock(id,core::LockScope::transform)) return {};
  const auto* board=doc.owning_artboard(id);
  const auto* transform=doc.transform_of(id);
  const auto world=core::spatial_world(doc,id);
  const auto view=board?spatial_editor_view(board->id):std::nullopt;
  if (!world || !view || !transform) return {};
  for (const auto& selected:editor_.session.selection().ordered) {
    const auto* other=doc.owning_artboard(selected);
    const auto* group=doc.find_group(selected);
    if (!other || other->id!=board->id || (group && group->gltf_proxy)) return {};
  }
  return SpatialMoveContext{{board->id,*view},world->map({transform->origin.x,transform->origin.y,
      transform->spatial.enabled?transform->spatial.origin_z:0}),core::affine_from(board->transform),
      spatial_gizmo_local_?core::spatial_local_frame(*world):core::kSpatialWorldFrame};
}
std::optional<core::SpatialMoveGizmo> ProductCanvas::spatial_move_layout() const {
  const auto context=spatial_move_context();
  // Points only move: they have no rotation or scale of their own.
  return context?core::make_spatial_move_gizmo(context->view.camera,context->pivot,
      context->board_to_world,current_projection(),
      context->points.empty()?spatial_gizmo_shown():core::SpatialGizmoMode::move,context->frame):std::nullopt;
}
bool ProductCanvas::begin_focus_handle_drag(QPointF view) {
  const auto& selected=editor_.session.selection().ordered;
  if (selected.empty() || camera_navigation_mode_!=CameraNavigationMode::edit) return false;
  const auto gizmos=camera_gizmos();
  const auto* gizmo=focus_handle_at(gizmos,selected,current_projection(),{view.x(),view.y()});
  if (!gizmo) return false;
  // The drag sets this camera's focus alone: a wider selection narrows to it first.
  const auto camera=gizmo->drawn.camera;
  if (selected.size()!=1) (void)editor_.session.select(camera,core::SelectionGesture::replace);
  if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
  if (const auto started=editor_.session.begin_transaction("Set Focus Distance"); !started.ok) {
    status_changed_(QString::fromStdString(started.message));
    return true;
  }
  focus_drag_=std::make_shared<FocusHandleDrag>(FocusHandleDrag{
      camera,gizmo->camera,gizmo->view,gizmo->board_to_world,{view.x(),view.y()},false});
  grabMouse();
  submit_scene_and_overlays(); changed_();
  return true;
}
void ProductCanvas::update_focus_handle_drag(QPointF view) {
  if (!focus_drag_) return;
  auto& drag=*focus_drag_;
  // A click without a drag leaves the focus where it was.
  if (!drag.changed && std::hypot(view.x()-drag.press_view.x,view.y()-drag.press_view.y)<3) return;
  const auto distance=focus_distance_at(drag,current_projection().view_to_world({view.x(),view.y()}));
  if (!distance) return;
  // The same streamed edit as the inspector field: Auto Key, active tracks and undo behave alike.
  const auto result=editor_.properties.stream_properties({{"camera.focus_distance",*distance}});
  if (!result.ok) {
    status_changed_(QString::fromStdString(result.message));
    return;
  }
  drag.changed=true;
  submit_scene_and_overlays(); changed_();
}
void ProductCanvas::finish_focus_handle_drag(bool commit) {
  const bool changed=focus_drag_ && focus_drag_->changed;
  focus_drag_.reset();
  if (editor_.session.transaction_active()) {
    if (commit && changed) (void)editor_.session.commit_transaction();
    else (void)editor_.session.cancel_transaction();
  }
  submit_scene_and_overlays(); changed_();
}
std::vector<CameraGizmo> ProductCanvas::camera_gizmos() const {
  // On the board the canvas shows in 3-D (a flat board draws none), as sampled for this frame.
  const auto scene_board=spatial_scene_board();
  const auto* free_view=editor_.frame.editor_camera();
  const auto* sampled=editor_.frame.sampled_document();
  const auto& document=sampled?*sampled:editor_.session.displayed_document();
  return windows::camera_gizmos(document,editor_.frame.scene(),free_view,
                                [&](const core::Uuid& board) -> std::optional<core::CameraView> {
                                  if (board!=scene_board && !(free_view && free_view->artboard==board)) return {};
                                  return spatial_editor_view(board);
                                });
}
void ProductCanvas::append_spatial_viewport_overlay(renderer::CanvasOverlay& overlay) const {
  overlay.view_orientation=view_orientation_layout();
  overlay.view_orientation_hover=view_orientation_hover_;
  overlay.spatial_view_control=spatial_view_drag_?spatial_view_drag_->control:spatial_view_control_hover_;
  overlay.spatial_move=spatial_move_layout();
  overlay.spatial_move_handle=spatial_move_drag_?spatial_move_drag_->handle:spatial_move_hover_;
  overlay.interaction_active|=spatial_view_drag_.has_value() || spatial_move_drag_.has_value();
  append_splat_point_overlay(overlay);
  const auto& doc=editor_.session.displayed_document();
  // Shadow catchers show as outlines in every board's 2.5D view, tracer on or off, as
  // sampled for this frame (animated size, transform, Visibility and Enabled).
  const auto* sampled_catchers=editor_.frame.sampled_document();
  const auto& catchers=sampled_catchers?*sampled_catchers:doc;
  std::vector<core::Uuid> catcher_boards;
  for (const auto& plane:catchers.planes.planes())
    if (const auto* board=catchers.owning_artboard(plane.owner);
        board && std::ranges::find(catcher_boards,board->id)==catcher_boards.end()) catcher_boards.push_back(board->id);
  const auto& selected=editor_.session.selection().ordered;
  for (const auto& board:catcher_boards) if (const auto view=spatial_editor_view(board))
    for (const auto& outline:core::catcher_outlines(catchers,board,*view))
      overlay.catcher_outlines.push_back({outline.corners,std::ranges::find(selected,outline.owner)!=selected.end()});
  // An oriented box through `world`, drawn as its six faces.
  const auto add_box=[&](const auto& board,const auto& view,const core::SpatialMatrix& world,
                         const std::array<double,3>& minimum,const std::array<double,3>& maximum) {
    std::array<std::optional<core::Point>,8> points;
    for (unsigned i=0;i<8;++i) {
      const auto corner=world.map({i&1?maximum[0]:minimum[0],i&2?maximum[1]:minimum[1],i&4?maximum[2]:minimum[2]});
      if (const auto projected=core::project_spatial_view_point(view,corner))
        points[i]=core::transform_point(core::affine_from(board.transform),*projected);
    }
    for (const auto face:std::array<std::array<unsigned,4>,6>{{{0,1,3,2},{4,5,7,6},{0,1,5,4},{2,3,7,6},{0,2,6,4},{1,3,7,5}}})
      if (points[face[0]] && points[face[1]] && points[face[2]] && points[face[3]])
        overlay.catcher_outlines.push_back({{*points[face[0]],*points[face[1]],*points[face[2]],*points[face[3]]},true});
  };
  // Selected 3-D artwork (a placed card): its outline as drawn through the frame's camera, so a new
  // card reads as selected around its move gizmo (TRACK-003 T3b fix m8; the catcher outline's
  // selected style).
  if (!selected.empty())
    for (const auto& item:editor_.frame.scene().items.view()) {
      if (!item.spatial_card || item.local_bounds.empty()) continue;
      if (const auto* image=doc.raster.find_image(item.owner); image && image->gltf) continue;
      bool chosen=false;
      for (auto at=std::optional{item.owner}; at && !chosen; at=doc.parent_of(*at))
        chosen=std::ranges::find(selected,*at)!=selected.end();
      const auto* board=chosen && !core::camera_of(doc,item.owner) ? doc.owning_artboard(item.owner) : nullptr;
      const auto view=board ? spatial_editor_view(board->id) : std::nullopt;
      const auto world=view ? core::spatial_world(doc,item.owner) : std::nullopt;
      if (!world) continue;
      if (item.parametric_3d) {
        const auto& card = *item.spatial_card;
        const auto from_view = core::inverse(card.camera.world_to_view);
        if (!from_view) continue;
        const auto placement = core::compose(core::compose(*from_view, card.source_world_to_view),
                                             core::spatial_matrix(item.world_matrix));
        const auto half = core::parametric_3d_half_extents(*item.parametric_3d);
        add_box(*board, *view, placement, {-half[0], -half[1], -half[2]}, half);
        continue;
      }
      // Through the camera's lens as the card is drawn (TRACK-004 T4a fix M1).
      if (const auto corners=core::spatial_card_outline(*view,*world,item.local_bounds,core::affine_from(board->transform)))
        overlay.catcher_outlines.push_back({*corners,true});
    }
  // Area lights likewise, with the aim line of their emission axis.
  std::vector<core::Uuid> light_boards;
  for (const auto& light:catchers.area_lights.area_lights())
    if (const auto* board=catchers.owning_artboard(light.owner);
        board && std::ranges::find(light_boards,board->id)==light_boards.end()) light_boards.push_back(board->id);
  for (const auto& board:light_boards) if (const auto view=spatial_editor_view(board))
    for (const auto& outline:core::area_light_outlines(catchers,board,*view))
      overlay.light_outlines.push_back({outline.corners,outline.aim,
                                        std::ranges::find(selected,outline.owner)!=selected.end()});
  // Cameras seen from a free view (or from another camera): body, field of view and focus plane.
  append_camera_gizmos(overlay,camera_gizmos(),selected,
                       focus_drag_?std::optional{focus_drag_->camera}:std::nullopt,devicePixelRatioF());
  for (const auto& id:editor_.session.selection().ordered) {
    const auto* group=doc.find_group(id);
    const auto* image=doc.raster.find_image(id);
    if (image && image->splat) {
      // Gaussian Splat (GS-001): the robust bounds box, and the crop box while Crop is on.
      // Both come from the intent, so a missing capture still shows where it was.
      const auto* board=doc.owning_artboard(id);
      const auto view=board?spatial_editor_view(board->id):std::nullopt;
      const auto world=core::spatial_world(doc,id);
      if (!board || !view || !world) continue;
      const auto& splat=*image->splat;
      add_box(*board,*view,*world,splat.robust_minimum,splat.robust_maximum);
      if (splat.crop) {
        std::array<double,3> low{},high{};
        for (std::size_t axis=0;axis<3;++axis) {
          low[axis]=splat.crop_center[axis]-0.5*splat.crop_size[axis];
          high[axis]=splat.crop_center[axis]+0.5*splat.crop_size[axis];
        }
        add_box(*board,*view,*world,low,high);
      }
      continue;
    }
    if ((group && group->gltf_proxy) || (image && image->gltf)) {
      const auto* board=doc.owning_artboard(id);
      const auto view=board?spatial_editor_view(board->id):std::nullopt;
      const auto bounds=board?core::spatial_selection_bounds(doc,editor_.frame.scene(),board->id,{&id,1}):std::nullopt;
      if (view && bounds) {
        std::array<std::optional<core::Point>,8> points;
        for (unsigned i=0;i<8;++i) {
          const auto projected=core::project_spatial_view_point(*view,{i&1?bounds->maximum.x:bounds->minimum.x,
              i&2?bounds->maximum.y:bounds->minimum.y,i&4?bounds->maximum.z:bounds->minimum.z});
          if (projected) points[i]=core::transform_point(core::affine_from(board->transform),*projected);
        }
        for (const auto face:std::array<std::array<unsigned,4>,6>{{{0,1,3,2},{4,5,7,6},{0,1,5,4},{2,3,7,6},{0,2,6,4},{1,3,7,5}}})
          if (points[face[0]] && points[face[1]] && points[face[2]] && points[face[3]])
            overlay.catcher_outlines.push_back({{*points[face[0]],*points[face[1]],*points[face[2]],*points[face[3]]},true});
      }
    }
    if (!group || !group->alembic_proxy) continue;
    const auto* board=doc.owning_artboard(id);
    const auto view=board?spatial_editor_view(board->id):std::nullopt;
    if (view) for (const auto& line:core::alembic_selection_markers(doc,board->id,*view,{&id,1},current_projection()))
      overlay.perspective_guides.push_back({line.first,line.second,line.color});
  }
}
bool ProductCanvas::frame_spatial_selection(std::span<const core::Uuid> selection, double max_scale) {
  const auto& doc=editor_.session.displayed_document();
  std::optional<core::Uuid> board_id;
  for (const auto& id:selection) if (core::spatial_inherited(doc,id)) {
    if (const auto* board=doc.owning_artboard(id)) { board_id=board->id; break; }
  }
  // A selected 2D group may contain independent 3D children.
  if (!board_id) for (const auto& item:editor_.frame.scene().items) if (item.spatial_card || core::spatial_particle_batch(item)) {
    for (auto cursor=std::optional{item.owner};cursor;cursor=doc.parent_of(*cursor))
      if (std::ranges::find(selection,*cursor)!=selection.end()) { board_id=item.artboard_owner; break; }
    if (board_id) break;
  }
  if (!board_id) return false;
  const auto bounds=core::spatial_selection_bounds(doc,editor_.frame.scene(),*board_id,selection);
  const auto current=spatial_editor_view(*board_id);
  const auto* board=doc.find_artboard(*board_id);
  if (!bounds || !current || !board) return false;
  auto view=core::frame_spatial_bounds(*current,*bounds);
  camera_navigation_locked_=false;
  spatial_focus_=spatial_frame_focus_=SpatialNavigationFocus{*board_id,bounds->center(),view};
  editor_.evaluation.set_editor_camera(std::make_shared<core::EditorCameraView>(core::EditorCameraView{*board_id,view}));
  const auto board_bounds=core::transformed_bounds({0,0,board->width,board->height},core::affine_from(board->transform));
  apply_navigation(canvas_camera_framing(editor_.frame.scene().artboard_bounds,width(),height(),board_bounds,
      max_scale>0?max_scale/devicePixelRatioF():0));
  return true;
}
// Through Wintab one pen tap arrives twice: as a tablet press and as the tablet driver's
// own mouse press. Both run spatial_viewport_press(), so a button that acts on the press
// acted twice and the Path Tracer went on and straight off again. The tablet press of
// such a tap is left to the mouse press that belongs to it.
bool ProductCanvas::spatial_viewport_pen_click_duplicate(QPointF pointer, Qt::MouseButton button) const {
  if (button!=Qt::LeftButton || !vecto::ui::TabletInput::driver_sends_pen_mouse()) return false;
  const auto orientation=view_orientation_layout();
  if (!orientation) return false;
  const auto control=core::hit_spatial_view_control(*orientation,{pointer.x(),pointer.y()});
  return control==core::SpatialViewControl::camera || control==core::SpatialViewControl::camera_lock ||
      control==core::SpatialViewControl::path_tracer || control==core::SpatialViewControl::gizmo_space ||
      control==core::SpatialViewControl::view_settings;
}
bool ProductCanvas::spatial_viewport_press(QPointF pointer, Qt::MouseButton button, Qt::KeyboardModifiers modifiers) {
  // A pen press also arrives as the driver's mouse press: while a held-key drag runs, the
  // second press belongs to it and must not reach selection (it started a marquee).
  if (spatial_view_drag_ && spatial_view_drag_->keyed) return true;
  const auto orientation=view_orientation_layout();
  // Cinema 4D held keys (1 pan, 2 dolly, 3 orbit) navigate anywhere in the 3D viewport.
  if (orientation && !spatial_view_drag_ && !spatial_move_drag_ && !spatial_drag_) {
    const auto trigger=hotkey_mouse_trigger(button);
    const auto held=[&](const char* id) { return hotkeys().gesture(QString::fromLatin1(id),trigger,modifiers,navigation_held_keys_); };
    if (held("NavigateKeyPan")) return begin_spatial_view_drag(pointer,core::SpatialViewControl::pan,*orientation,true);
    if (held("NavigateKeyDolly")) return begin_spatial_view_drag(pointer,core::SpatialViewControl::dolly,*orientation,true);
    if (held("NavigateKeyOrbit")) return begin_spatial_view_drag(pointer,core::SpatialViewControl::none,*orientation,true);
  }
  if (button!=Qt::LeftButton) return false;
  const auto control=orientation?core::hit_spatial_view_control(*orientation,{pointer.x(),pointer.y()}):core::SpatialViewControl::none;
  if (orientation && (control!=core::SpatialViewControl::none ||
      std::hypot(pointer.x()-orientation->center.x,pointer.y()-orientation->center.y)<=50)) {
    if (control==core::SpatialViewControl::camera) {
      camera_navigation_menu_->popup(mapToGlobal(pointer.toPoint()));
      return true;
    }
    if (control==core::SpatialViewControl::camera_lock) { toggle_camera_navigation_lock(); return true; }
    if (control==core::SpatialViewControl::path_tracer) { toggle_path_tracer(); return true; }
    if (control==core::SpatialViewControl::gizmo_space) { toggle_spatial_gizmo_space(); return true; }
    if (control==core::SpatialViewControl::view_settings) {
      show_view_settings_menu(pointer);
      return true;
    }
    return begin_spatial_view_drag(pointer,control,*orientation,false);
  }
  const auto gizmo=spatial_move_layout();
  const auto handle=gizmo?core::hit_spatial_move_gizmo(*gizmo,{pointer.x(),pointer.y()}):0;
  return handle && begin_spatial_move(pointer,handle,modifiers);
}
bool ProductCanvas::begin_spatial_view_drag(QPointF pointer, core::SpatialViewControl control,
    const core::ViewOrientationGizmo& orientation, bool keyed) {
  const auto board_id=spatial_scene_board();
  if (!board_id) return !keyed;
  const auto& doc=editor_.session.displayed_document();
  const auto* board=doc.find_artboard(*board_id);
  auto view=camera_navigation_locked_ && board?core::output_camera_view(doc,*board):spatial_editor_view(*board_id);
  if (!board || !view) return true;
  auto bounds=core::spatial_selection_bounds(doc,editor_.frame.scene(),*board_id,editor_.session.selection().ordered);
  if (!bounds) bounds=core::spatial_selection_bounds(doc,editor_.frame.scene(),*board_id,board->children);
  if (!bounds) bounds=core::SpatialBounds{{0,0,0},{board->width,board->height,0}};
  std::shared_ptr<const core::EditorCameraView> previous;
  if (const auto* current=editor_.frame.editor_camera()) previous=std::make_shared<core::EditorCameraView>(*current);
  const auto previous_focus=spatial_focus_;
  // Orbit, pan and dolly keep the remembered focus (Frame Selected, axis snaps, navigation
  // hits); changing the selection afterwards does not move the pivot.
  auto pivot=spatial_focus_ && spatial_focus_->artboard==*board_id?spatial_focus_->point:bounds->center();
  if (keyed) {
    // Held-key navigation turns around the pressed artwork; empty space reuses the last framed pivot.
    if (const auto hit=spatial_focus_at(pointer); hit && hit->artboard==*board_id) pivot=hit->point;
    else if (spatial_frame_focus_ && spatial_frame_focus_->artboard==*board_id) pivot=spatial_frame_focus_->point;
    // The held keys keep the current camera mode.
    end_spatial_navigation({},true);
    stop_camera_flight();
    cancel_move_shortcut();
  } else {
    set_camera_navigation_mode(CameraNavigationMode::edit,false);
  }
  if (!camera_navigation_locked_) view->lens.depth_of_field=false;
  *view=core::navigation_camera_view(*view,pivot);
  const auto world_to_board=core::inverse(core::affine_from(board->transform));
  if (!world_to_board) return true;
  if (!begin_camera_navigation_edit({*board_id,*view})) return true;
  spatial_view_drag_=SpatialViewDrag{{*board_id,*view},std::move(previous),previous_focus,*bounds,pivot,
      orientation,pointer,*world_to_board,current_projection().scale,control,false,keyed};
  spatial_widget_updates_.begin_gesture(); grabMouse();
  setCursor(system_cursor(control==core::SpatialViewControl::dolly?Qt::SizeVerCursor:Qt::ClosedHandCursor));
  return true;
}
bool ProductCanvas::spatial_viewport_hover(QPointF pointer) {
  const auto orientation=view_orientation_layout();
  const auto axis_hover=orientation?core::hit_view_orientation_gizmo(*orientation,{pointer.x(),pointer.y()}):std::nullopt;
  const bool over_orientation=orientation && std::hypot(pointer.x()-orientation->center.x,pointer.y()-orientation->center.y)<=50;
  const auto control=orientation?core::hit_spatial_view_control(*orientation,{pointer.x(),pointer.y()}):core::SpatialViewControl::none;
  const auto gizmo=spatial_move_layout();
  const unsigned move_hover=gizmo?core::hit_spatial_move_gizmo(*gizmo,{pointer.x(),pointer.y()}):0;
  if (axis_hover!=view_orientation_hover_ || control!=spatial_view_control_hover_ || move_hover!=spatial_move_hover_) {
    view_orientation_hover_=axis_hover; spatial_view_control_hover_=control; spatial_move_hover_=move_hover; submit_scene();
  }
  if (over_orientation || control!=core::SpatialViewControl::none || move_hover) {
    setCursor(system_cursor(control==core::SpatialViewControl::dolly?QCursor(Qt::SizeVerCursor):
        control==core::SpatialViewControl::pan || over_orientation?QCursor(Qt::OpenHandCursor):
        control!=core::SpatialViewControl::none?QCursor(Qt::PointingHandCursor):
        core::spatial_rotate_handle(move_hover)?cursor_for_handle(TransformHandle::rotate):
        core::spatial_scale_handle(move_hover)?cursor_for_handle(TransformHandle::south_east):QCursor(Qt::SizeAllCursor)));
    const QString space_help=control==core::SpatialViewControl::gizmo_space?QStringLiteral("canvas.spatial.gizmo_space"):
        control==core::SpatialViewControl::view_settings?QStringLiteral("canvas.spatial.view_settings"):QString{};
    // An empty id would keep the previous binding, so help leaves with the button.
    if (!space_help.isEmpty()) {
      bind_attribute_help(this,space_help);
      setProperty("spatialSpaceHelp",true);
    } else if (property("spatialSpaceHelp").toBool()) {
      clear_attribute_help(this);
      setProperty("spatialSpaceHelp",false);
    }
    setToolTip(control==core::SpatialViewControl::dolly?QStringLiteral("Dolly · drag up to move in, down to move out · wheel also dollies"):
        control==core::SpatialViewControl::pan?QStringLiteral("Pan · drag to move the camera · Escape cancels"):
        control==core::SpatialViewControl::camera?QStringLiteral("Camera settings · Output Camera View, Orbit, Fly, Edit Objects"):
        control==core::SpatialViewControl::camera_lock?(!orientation->camera_available?QStringLiteral("Assign an active output camera to enable camera locking"):
          orientation->camera_locked?QStringLiteral("Camera locked · navigation edits the active camera · click to use a temporary camera"):
          QStringLiteral("Camera unlocked · navigation uses a temporary camera · click to edit the active camera")):
        control==core::SpatialViewControl::view_settings?attribute_tooltip(space_help):
        !space_help.isEmpty()?(spatial_gizmo_local_?QStringLiteral("Local axes · "):QStringLiteral("World axes · "))+attribute_tooltip(space_help):
        over_orientation?QStringLiteral("View axes · click an axis to orient and fit the scene · drag to orbit"):
        QString{});
    return true;
  }
  if (property("spatialSpaceHelp").toBool()) {
    clear_attribute_help(this);
    setProperty("spatialSpaceHelp",false);
  }
  if (orientation || gizmo) setToolTip({});
  return false;
}
bool ProductCanvas::dolly_spatial_viewport(QPointF pointer, double factor) {
  const auto orientation=view_orientation_layout();
  const bool over_controls=orientation && (core::hit_spatial_view_control(*orientation,{pointer.x(),pointer.y()})!=core::SpatialViewControl::none ||
      std::hypot(pointer.x()-orientation->center.x,pointer.y()-orientation->center.y)<=50);
  const auto* internal=editor_.frame.editor_camera();
  if (!orientation || (!over_controls && ((!internal && !camera_navigation_locked_) || camera_navigation_mode_!=CameraNavigationMode::edit))) return false;
  if (spatial_view_drag_ || spatial_move_drag_ || spatial_drag_ || editor_.session.transaction_active() ||
      !std::isfinite(factor) || factor<=0 || factor==1) return true;
  const auto board_id=over_controls || camera_navigation_locked_?spatial_scene_board():std::optional{internal->artboard};
  const auto& doc=editor_.session.displayed_document();
  const auto* board=doc.find_artboard(*board_id);
  auto view=camera_navigation_locked_ && board?core::output_camera_view(doc,*board):spatial_editor_view(*board_id);
  if (!board || !view) return true;
  std::optional<core::SpatialPoint> pivot;
  if (!over_controls) if (const auto hit=spatial_focus_at(pointer); hit && hit->artboard==*board_id) pivot=hit->point;
  if (!pivot && spatial_focus_ && spatial_focus_->artboard==*board_id) pivot=spatial_focus_->point;
  if (!pivot) {
    auto bounds=core::spatial_selection_bounds(doc,editor_.frame.scene(),*board_id,editor_.session.selection().ordered);
    if (!bounds) bounds=core::spatial_selection_bounds(doc,editor_.frame.scene(),*board_id,board->children);
    pivot=bounds?bounds->center():core::SpatialPoint{board->width/2,board->height/2,0};
  }
  if (camera_navigation_mode_!=CameraNavigationMode::edit) set_camera_navigation_mode(CameraNavigationMode::edit,false);
  if (!begin_camera_navigation_edit({*board_id,*view})) return true;
  if (!camera_navigation_locked_) view->lens.depth_of_field=false;
  *view=core::dolly_camera_view(core::navigation_camera_view(*view,*pivot),*pivot,factor);
  spatial_focus_=SpatialNavigationFocus{*board_id,*pivot,*view};
  const bool applied=apply_camera_navigation_view({*board_id,*view});
  finish_camera_navigation_edit(!applied);
  submit_scene_and_overlays();
  return true;
}
bool ProductCanvas::begin_spatial_move(QPointF pointer, unsigned handle, Qt::KeyboardModifiers modifiers) {
  auto context=spatial_move_context(true);
  if (!context) return false;
  const auto inv=core::inverse(context->board_to_world);
  if (!inv) return false;
  const auto projection=current_projection();
  const auto start=core::transform_point(*inv,projection.view_to_world({pointer.x(),pointer.y()}));
  spatial_move_drag_=SpatialMoveDrag{*context,projection,*inv,start,handle,pointer,modifiers};
  if (!core::spatial_move_handle(handle)) {
    // Rotate and Scale read the pointer against the gizmo as pressed.
    auto& drag=*spatial_move_drag_;
    const auto layout=core::make_spatial_move_gizmo(context->view.camera,context->pivot,context->board_to_world,projection,
        spatial_gizmo_shown(),context->frame);
    if (!layout) { spatial_move_drag_.reset(); return false; }
    drag.layout=*layout;
    if (core::spatial_rotate_handle(handle)) {
      drag.axis=handle>=core::kSpatialRotateAxis && handle<core::kSpatialRotateView?context->frame[handle-core::kSpatialRotateAxis]:
          core::spatial_view_forward(context->view.camera);
      drag.turn=core::spatial_rotation_screen_turn(context->view.camera,context->pivot,drag.axis,context->board_to_world,projection);
    }
  }
  spatial_widget_updates_.begin_gesture(); grabMouse();
  setCursor(system_cursor(core::spatial_rotate_handle(handle)?cursor_for_handle(TransformHandle::rotate):
      core::spatial_scale_handle(handle)?cursor_for_handle(TransformHandle::south_east):QCursor(Qt::SizeAllCursor)));
  return true;
}
void ProductCanvas::update_spatial_viewport_gesture(QPointF pointer) {
  if (spatial_view_drag_) {
    auto& drag=*spatial_view_drag_;
    const auto delta=pointer-drag.pointer;
    drag.moved|=std::hypot(delta.x(),delta.y())>3;
    if (!drag.moved) return;
    auto view=drag.start;
    if (drag.control==core::SpatialViewControl::dolly) {
      // The held-key dolly also moves in when dragging right, as in Cinema 4D.
      const double travel=drag.keyed?delta.y()-delta.x():delta.y();
      view.camera=core::dolly_camera_view(view.camera,drag.pivot,std::exp(std::clamp(travel*.01,-10.,10.)));
    }
    else if (drag.control==core::SpatialViewControl::pan) {
      const auto origin=core::transform_point(drag.world_to_board,{0,0});
      // A turned view turns the screen drag back into world axes.
      const auto unturned=core::make_view_orientation(view_rotation_,{}).vector_from_screen({delta.x(),delta.y()});
      const auto target=core::transform_point(drag.world_to_board,{unturned.x/drag.projection_scale,unturned.y/drag.projection_scale});
      view.camera=core::pan_camera_view(view.camera,drag.pivot,{target.x-origin.x,target.y-origin.y});
    } else view.camera=core::orbit_camera_view(view.camera,drag.pivot,-delta.x()*.4,delta.y()*.4);
    spatial_focus_=SpatialNavigationFocus{view.artboard,drag.pivot,view.camera};
    if (!apply_camera_navigation_view(view)) end_spatial_viewport_gesture({},true);
  } else if (spatial_move_drag_) {
    auto& drag=*spatial_move_drag_;
    if (!drag.started && (pointer-drag.pointer).manhattanLength()<QApplication::startDragDistance()) return;
    if (!core::spatial_move_handle(drag.handle)) { update_spatial_transform_drag(pointer); return; }
    const auto current=core::transform_point(drag.world_to_board,drag.projection.view_to_world({pointer.x(),pointer.y()}));
    const auto delta=core::spatial_move_delta(drag.context.view.camera,drag.context.pivot,drag.handle,drag.start,current,
        drag.context.frame);
    if (!delta) return;
    if (!drag.context.points.empty()) { update_spline_3d_point_drag(*delta); return; }
    if (!drag.started) {
      // A Solved Camera's solved position is read-only on the canvas as in its fields: the move skips it (the rest
      // moves); when nothing else is selected it is refused with the fields' explanation. A copy-drag moves the copies.
      if (!drag.modifiers.testFlag(Qt::AltModifier))
        if (const auto solved = solved_transform_refusal(editor_, editor_.session.document().hierarchy_roots(editor_.session.selection().ordered),
                {core::kTransformPositionX, core::kTransformPositionY, "transform.position.z"}); !solved.isEmpty()) {
          end_spatial_viewport_gesture({}, true);
          status_changed_(solved);
          return;
        }
      if (!drag.modifiers.testFlag(Qt::AltModifier))
        if (const auto refusal = layer_refusal({core::kTransformPositionX, core::kTransformPositionY}); !refusal.isEmpty()) {
          end_spatial_viewport_gesture({}, true);
          status_changed_(refusal);
          return;
        }
      if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
      const auto begun=drag.modifiers.testFlag(Qt::AltModifier)?
          editor_.hierarchy.begin_drag_copy(drag.modifiers.testFlag(Qt::ControlModifier)):
          editor_.session.begin_transaction("Move in 3D");
      if (!begun.ok) { end_spatial_viewport_gesture({},true); failed_(QString::fromStdString(begun.message)); return; }
      drag.started=true;
    }
    const auto result=editor_.cameras.stream_spatial_move(*delta);
    if (!result.ok) { end_spatial_viewport_gesture({},true); failed_(QString::fromStdString(result.message)); return; }
    submit_scene_and_overlays(); changed_();
  }
}
void ProductCanvas::end_spatial_viewport_gesture(QPointF pointer, bool cancel) {
  if (!spatial_view_drag_ && !spatial_move_drag_) return;
  if (cancel) spatial_widget_updates_.discard(); else spatial_widget_updates_.flush(pointer);
  const bool pending_move=spatial_move_drag_ && !spatial_move_drag_->started;
  if (spatial_view_drag_) {
    const auto drag=*spatial_view_drag_;
    spatial_view_drag_.reset();
    if (cancel) { editor_.evaluation.set_editor_camera(drag.previous); spatial_focus_=drag.previous_focus; }
    else if (!drag.moved && !drag.keyed && drag.control==core::SpatialViewControl::none)
      if (const auto normal=core::hit_view_orientation_gizmo(drag.gizmo,{pointer.x(),pointer.y()})) {
      auto view=drag.start;
      const auto& doc=editor_.session.displayed_document();
      const auto* board=doc.find_artboard(view.artboard);
      std::vector<core::Uuid> artwork;
      for (const auto& item:editor_.frame.scene().items)
        if (item.artboard_owner==view.artboard && item.paint_visible) artwork.push_back(item.owner);
      const auto bounds=core::spatial_selection_bounds(doc,editor_.frame.scene(),view.artboard,artwork).value_or(drag.bounds);
      const auto board_bounds=board?std::optional{core::transformed_bounds(core::Rect{0,0,board->width,board->height},core::affine_from(board->transform))}:std::nullopt;
      view.camera=core::orient_spatial_view(view.camera,bounds.center(),*normal);
      if (camera_navigation_target_) view.camera.lens=drag.start.camera.lens;
      view.camera=core::frame_spatial_bounds(view.camera,bounds,1.2,camera_navigation_target_.has_value());
      spatial_focus_=spatial_frame_focus_=SpatialNavigationFocus{view.artboard,bounds.center(),view.camera};
      cancel=!apply_camera_navigation_view(view);
      if (!cancel && board_bounds) {
        apply_navigation(canvas_camera_framing(editor_.frame.scene().artboard_bounds,width(),height(),*board_bounds));
      }
    }
    finish_camera_navigation_edit(cancel);
  }
  bool shortcut=false;
  if (spatial_move_drag_) {
    const bool started=spatial_move_drag_->started;
    shortcut=spatial_move_drag_->handle==core::kSpatialScaleShortcut || spatial_move_drag_->handle==core::kSpatialRotateShortcut;
    spatial_move_drag_.reset(); move_shortcut_drag_=false;
    if (started) {
      const auto result=cancel?editor_.session.cancel_transaction():editor_.session.commit_transaction();
      if (!result.ok) failed_(QString::fromStdString(result.message));
      changed_();
    }
  }
  if (QWidget::mouseGrabber()==this) releaseMouse();
  unsetCursor();
  // Escape leaves the R/S shortcut mode with its drag; otherwise a tapped mode stays active.
  if (shortcut) {
    if (cancel) selection_transform_.cancel();
    else selection_transform_.resume_cursor();
  }
  if (pending_move) update_overlays(); else submit_scene_and_overlays();
}
bool ProductCanvas::path_tracer_available() const {
  const auto& document=editor_.session.displayed_document();
  return PathTracerController::supported() &&
      (!document.solids.solids().empty() || !document.planes.planes().empty() || has_native_gltf(document));
}
void ProductCanvas::initialize_path_tracer() {
  if (!path_tracer_)
    path_tracer_=std::make_unique<PathTracerController>(presenter_,
        [this](bool scene_changed) { refresh_path_tracer(scene_changed); },
        [this](const std::string& error) {
          // A warning notice: an ordinary status message fades too soon to notice.
          failed_(QStringLiteral("3D renderer: %1").arg(QString::fromStdString(error)));
        },
        [this](const std::string& warning) {
          scale_notice_->warn_memory_full(QString::fromStdString(warning), false, false);
        });
}
void ProductCanvas::toggle_path_tracer() {
  if (!path_tracer_available() && !(path_tracer_ && path_tracer_->enabled())) return;
  initialize_path_tracer();
  path_tracer_user_enabled_=!path_tracer_user_enabled_;
  path_tracer_->set_enabled(path_tracer_user_enabled_);
  submit_scene();
}
void ProductCanvas::refresh_path_tracer(bool scene_changed) {
  // A new traced frame only re-presents; newly traced solids also hide their cards.
  if (!scene_changed && presenter_.present_last_frame(width(),height(),devicePixelRatioF())) return;
  submit_scene();
}
const core::EvaluatedScene& ProductCanvas::presented_scene() {
  const auto& scene=editor_.frame.scene();
  const bool required=scene.layers_3d && !scene.layers_3d->layers.empty();
  if (required && PathTracerController::supported()) initialize_path_tracer();
  if (path_tracer_) path_tracer_->set_enabled(path_tracer_user_enabled_);
  if (!path_tracer_) return scene;
  // Solids and cameras as sampled for this frame, so animation applies.
  const auto* sampled=editor_.frame.sampled_document();
  const auto& document=sampled?*sampled:editor_.session.displayed_document();
  // 3D films composite into the presenter's working image: unrotated, and larger
  // than the viewport while the view is turned (canvas_view_presentation.hpp).
  const auto extent=physical_extent();
  const auto working=renderer::working_canvas_view(view_rotation_,camera_,width(),height(),devicePixelRatioF(),
      extent.width,extent.height);
  const auto projection=working_projection();
  const auto views=path_tracer_views(scene,document,editor_.frame.editor_camera(),projection,
      working.pixel_width,working.pixel_height);
  return path_tracer_->frame(scene,document,views);
}
} // namespace vecto::ui::windows
