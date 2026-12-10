#include "product_canvas.hpp"
#include "solved_camera_field.hpp"
#include "vecto/core/camera_commands.hpp"
#include "vecto/core/solved_camera.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "ui_theme_colors.hpp"
#include "hotkey_preferences.hpp"
#include "attribute_tooltips.hpp"
#include <utility>

namespace vecto::ui::windows {
void ProductCanvas::initialize_camera_navigation() {
  camera_navigation_session_=editor_.session.document_session_generation();
  auto* menu=camera_navigation_menu_=new QMenu(this);
  menu->setObjectName(QStringLiteral("CameraNavigationMenu"));
  menu->setStyleSheet(neutral_theme_style({}));
  connect(menu,&QMenu::aboutToHide,this,[this] {
    QTimer::singleShot(0,this,[this] {
      if (camera_navigation_mode_!=CameraNavigationMode::edit) setFocus(Qt::OtherFocusReason);
    });
  });
  auto* output=menu->addAction(QStringLiteral("Return to Output Camera View"));
  output->setObjectName(QStringLiteral("OutputCameraView"));
  connect(output,&QAction::triggered,this,[this] { return_to_output_camera(); });
  menu->setToolTipsVisible(true);
  menu->addSection(QStringLiteral("Active Camera"));
  active_camera_end_=menu->addSeparator();
  connect(menu,&QMenu::aboutToShow,this,[this] { rebuild_active_camera_actions(); });
  camera_edit_action_=menu->addAction(QStringLiteral("Edit Objects"));
  camera_edit_action_->setObjectName(QStringLiteral("CameraEditMode"));
  camera_edit_action_->setCheckable(true); camera_edit_action_->setChecked(true);
  camera_orbit_action_=menu->addAction(QStringLiteral("Orbit"));
  camera_fly_action_=menu->addAction(QStringLiteral("Fly"));
  camera_orbit_action_->setObjectName(QStringLiteral("CameraOrbitMode"));
  camera_fly_action_->setObjectName(QStringLiteral("CameraFlyMode"));
  camera_orbit_action_->setCheckable(true); camera_fly_action_->setCheckable(true);
  connect(camera_edit_action_,&QAction::triggered,this,[this] { set_camera_navigation_mode(CameraNavigationMode::edit); });
  connect(camera_orbit_action_,&QAction::triggered,this,[this] { set_camera_navigation_mode(CameraNavigationMode::orbit); });
  connect(camera_fly_action_,&QAction::triggered,this,[this] { set_camera_navigation_mode(CameraNavigationMode::fly); });
  for (auto* action : {output, camera_edit_action_, camera_orbit_action_, camera_fly_action_}) {
    hotkeys().bind_action(action, QStringLiteral("3D Navigation"));
    addAction(action);
  }
  camera_flight_timer_.setInterval(16);
  camera_flight_timer_.setTimerType(Qt::PreciseTimer);
  connect(&camera_flight_timer_,&QTimer::timeout,this,[this] { advance_camera_flight(); });
}

void ProductCanvas::rebuild_active_camera_actions() {
  for (auto* action : std::as_const(active_camera_actions_)) {
    camera_navigation_menu_->removeAction(action);
    action->deleteLater();
  }
  active_camera_actions_.clear();
  const auto& document=editor_.session.document();
  const auto* board=document.find_artboard(editor_.session.active_artboard_id());
  if (!board) return;
  const auto add=[&](const QString& text, std::optional<core::Uuid> camera, const QString& help) {
    auto* action=new QAction(text,camera_navigation_menu_);
    action->setObjectName(camera ? QStringLiteral("ActiveCamera_")+QString::fromStdString(camera->text())
                                 : QStringLiteral("ActiveCameraFront"));
    action->setCheckable(true);
    action->setChecked(board->output_camera==camera);
    action->setToolTip(attribute_action_tooltip(help));
    connect(action,&QAction::triggered,this,[this,camera] { set_active_camera(camera); });
    camera_navigation_menu_->insertAction(active_camera_end_,action);
    active_camera_actions_.push_back(action);
  };
  add(QStringLiteral("Front View (No Camera)"),std::nullopt,QStringLiteral("canvas.active_camera.front"));
  for (const auto& group : document.groups()) {
    if (!group.camera) continue;
    const auto* owner=document.owning_artboard(group.id);
    if (!owner || owner->id!=board->id) continue;
    const auto name=group.name.empty() ? QStringLiteral("Camera") : QString::fromStdString(group.name);
    add(name,group.id,QStringLiteral("canvas.active_camera.camera"));
  }
}

void ProductCanvas::set_active_camera(std::optional<core::Uuid> camera) {
  const auto result=editor_.cameras.make_output_camera(std::move(camera));
  if (!result.ok) { failed_(QString::fromStdString(result.message)); return; }
  return_to_output_camera();
  changed_();
}

void ProductCanvas::set_camera_navigation_mode(CameraNavigationMode mode, bool submit) {
  end_spatial_navigation({},true);
  stop_camera_flight();
  cancel_move_shortcut();
  if (mode!=CameraNavigationMode::edit && editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
  if (mode!=CameraNavigationMode::edit) {
    const auto* board=editor_.session.displayed_document().find_artboard(editor_.session.active_artboard_id());
    if (camera_navigation_locked_ && board && board->output_camera) editor_.evaluation.set_editor_camera({});
  }
  camera_navigation_mode_=mode;
  const auto hint=mode==CameraNavigationMode::edit?QStringLiteral("Camera navigation off"):
      mode==CameraNavigationMode::orbit?QStringLiteral("Orbit — %1 · %2 pan · %3 dolly").arg(
          hotkeys().binding("CameraLook").text(), hotkeys().binding("CameraPan").text(), hotkeys().binding("CameraDolly").text()):
      QStringLiteral("Fly — %1 / %2 / %3 / %4 move · %5 to look").arg(
          hotkeys().binding("CameraForward").text(), hotkeys().binding("CameraLeft").text(),
          hotkeys().binding("CameraBackward").text(), hotkeys().binding("CameraRight").text(), hotkeys().binding("CameraLook").text());
  camera_edit_action_->setChecked(mode==CameraNavigationMode::edit);
  camera_orbit_action_->setChecked(mode==CameraNavigationMode::orbit);
  camera_fly_action_->setChecked(mode==CameraNavigationMode::fly);
  mode_switch_->set_editing_active(mode==CameraNavigationMode::edit);
  setFocus(Qt::OtherFocusReason);
  status_changed_(hint);
  if (submit) submit_scene_and_overlays();
}

void ProductCanvas::toggle_camera_navigation_lock() {
  const auto id=spatial_scene_board();
  const auto* board=id?editor_.session.displayed_document().find_artboard(*id):nullptr;
  if (!board || !board->output_camera) return;
  end_spatial_viewport_gesture({},true);
  set_camera_navigation_mode(CameraNavigationMode::edit,false);
  const auto view=spatial_editor_view(*id);
  if (!view) return;
  camera_navigation_locked_=!camera_navigation_locked_;
  if (camera_navigation_locked_) editor_.evaluation.set_editor_camera({});
  else editor_.evaluation.set_editor_camera(std::make_shared<core::EditorCameraView>(core::EditorCameraView{*id,*view}));
  spatial_focus_.reset();
  status_changed_(camera_navigation_locked_?QStringLiteral("Camera locked to navigation — edits the active output camera"):
      QStringLiteral("Camera unlocked — navigation uses a temporary camera"));
  submit_scene_and_overlays();
}

void ProductCanvas::sync_camera_navigation_document() {
  const auto session=editor_.session.document_session_generation();
  if (camera_navigation_session_==session) return;
  camera_navigation_session_=session;
  spatial_updates_.discard();
  spatial_widget_updates_.discard();
  const bool captured=spatial_drag_ || spatial_view_drag_ || spatial_move_drag_;
  spatial_drag_.reset();
  spatial_view_drag_.reset(); spatial_move_drag_.reset();
  view_orientation_hover_.reset(); spatial_view_control_hover_=core::SpatialViewControl::none; spatial_move_hover_=0;
  camera_navigation_target_.reset();
  if (captured) releaseMouse();
  spatial_focus_.reset();
  spatial_frame_focus_.reset();
  editor_.evaluation.set_editor_camera({});
  camera_navigation_locked_=false;
  set_camera_navigation_mode(CameraNavigationMode::edit,false);
}

std::optional<ProductCanvas::SpatialNavigationFocus> ProductCanvas::spatial_focus_at(QPointF pointer) const {
  const auto projection=current_projection();
  const auto world=projection.view_to_world({pointer.x(),pointer.y()});
  for (const auto* item:editor_.frame.hit_order(world)) {
    const auto picked=editor_.frame.hit_test(*item,world,3.0/projection.scale);  // pins undone: the drawn point
    if (!picked) continue;
    const auto point=core::spatial_orbit_pivot(*item,*picked);
    if (!point) return {};
    if (!item->spatial_card) { // camera-facing particle batch: the board's current view
      const auto view=spatial_editor_view(item->artboard_owner);
      if (!view) return {};
      return SpatialNavigationFocus{item->artboard_owner,*point,*view};
    }
    return SpatialNavigationFocus{item->artboard_owner,*point,item->spatial_card->camera};
  }
  return {};
}
std::optional<core::EditorCameraView> ProductCanvas::spatial_navigation_view(QPointF pointer) {
  const auto& doc=editor_.session.displayed_document();
  const auto* board=doc.find_artboard(editor_.session.active_artboard_id());
  if (!board) return {};
  if (const auto hit=spatial_focus_at(pointer); hit && hit->artboard==board->id) spatial_focus_=hit;
  else if (spatial_frame_focus_ && spatial_frame_focus_->artboard==board->id) spatial_focus_=spatial_frame_focus_;
  if (!spatial_focus_ || spatial_focus_->artboard!=board->id) {
    spatial_focus_=SpatialNavigationFocus{board->id,{board->width/2,board->height/2,0},{}};
  }
  const auto* current=editor_.frame.editor_camera();
  const auto view=(!camera_navigation_locked_ || !board->output_camera) && current && current->artboard==board->id?std::optional{current->camera}:
      core::output_camera_view(doc,*board);
  if (!view) return {};
  spatial_focus_->camera=core::navigation_camera_view(*view,spatial_focus_->point);
  return core::EditorCameraView{board->id,spatial_focus_->camera};
}
bool ProductCanvas::begin_camera_navigation_edit(const core::EditorCameraView& view) {
  const auto* board=editor_.session.displayed_document().find_artboard(view.artboard);
  if (!board) return false;
  if (camera_navigation_target_) return board->output_camera==camera_navigation_target_ && editor_.session.transaction_active();
  if (!camera_navigation_locked_ || !board->output_camera) return true;
  const auto camera=*board->output_camera;
  // Look-through navigation of a Solved Camera follows its fields: solved Position / Rotation are read-only (WRAP-A #2).
  if (const auto solved=solved_transform_refusal(editor_,{camera},{core::kSolvedCameraProperties[0],core::kSolvedCameraProperties[1],
          core::kSolvedCameraProperties[2],core::kSolvedCameraProperties[3],core::kSolvedCameraProperties[4],core::kSolvedCameraProperties[5]});
      !solved.isEmpty()) { status_changed_(solved); return false; }
  const auto result=editor_.cameras.begin_camera_navigation(camera);
  if (!result.ok) { failed_(QString::fromStdString(result.message)); return false; }
  camera_navigation_target_=camera;
  editor_.evaluation.set_editor_camera({});
  return true;
}
bool ProductCanvas::apply_camera_navigation_view(core::EditorCameraView view) {
  if (camera_navigation_target_) {
    const auto result=editor_.cameras.stream_camera_navigation(view.camera);
    if (!result.ok) { failed_(QString::fromStdString(result.message)); return false; }
    // Read back the sampled pose, including active tracks and parent transforms.
    const auto* board=editor_.session.displayed_document().find_artboard(view.artboard);
    if (board) if (const auto sampled=core::output_camera_view(editor_.session.displayed_document(),*board)) view.camera=*sampled;
  } else editor_.evaluation.set_editor_camera(std::make_shared<core::EditorCameraView>(view));
  spatial_focus_->camera=view.camera;
  submit_scene_and_overlays();
  if (camera_navigation_target_) changed_();
  return true;
}
void ProductCanvas::finish_camera_navigation_edit(bool cancel) {
  if (!camera_navigation_target_) return;
  camera_navigation_target_.reset();
  const auto result=cancel?editor_.session.cancel_transaction():editor_.session.commit_transaction();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  changed_();
}
bool ProductCanvas::begin_spatial_navigation(QPointF pointer, Qt::MouseButton button, bool pan) {
  if (spatial_drag_) return false;
  auto view=spatial_navigation_view(pointer);
  if (!view || !begin_camera_navigation_edit(*view)) return false;
  std::shared_ptr<const core::EditorCameraView> previous;
  if (const auto* current=editor_.frame.editor_camera()) previous=std::make_shared<core::EditorCameraView>(*current);
  grabMouse();
  spatial_drag_=SpatialNavigationDrag{*view,std::move(previous),spatial_focus_->point,pointer,
      camera_navigation_mode_==CameraNavigationMode::fly,button,pan};
  spatial_updates_.begin_gesture();
  navigation_latest_ = pointer; navigation_stylus_motion_ = false;
  return true;
}
void ProductCanvas::update_spatial_navigation(QPointF pointer) {
  if (!spatial_drag_) return;
  auto& drag=*spatial_drag_;
  const auto delta=pointer-drag.pointer;
  auto view=drag.start;
  if (drag.pan) {
    view.camera=spatial_focus_->camera;
    // A turned view turns the screen drag back into world axes.
    const auto world_delta=current_projection().view_delta_to_world({delta.x(),delta.y()});
    view.camera=core::pan_camera_view(view.camera,drag.pivot,world_delta);
    drag.pointer=pointer;
  } else if (drag.fly) {
    drag.pointer=pointer;
    // While flying, look joins the next flight tick: one camera apply per tick instead of one
    // per pen sample (a tablet's look samples starved the flight timer and slowed flight).
    if (camera_flight_timer_.isActive()) {camera_flight_look_+=QPointF(-delta.x()*.3,delta.y()*.3);return;}
    view.camera=spatial_focus_->camera;
    view.camera=core::fly_camera_view(view.camera,{},-delta.x()*.3,delta.y()*.3);
  } else view.camera=core::orbit_camera_view(view.camera,drag.pivot,-delta.x()*.3,delta.y()*.3);
  if (!apply_camera_navigation_view(std::move(view))) end_spatial_navigation({},true);
}
void ProductCanvas::end_spatial_navigation(QPointF pointer, bool cancel) {
  if (!spatial_drag_) return;
  if (cancel) {
    spatial_updates_.discard();
    editor_.evaluation.set_editor_camera(spatial_drag_->previous);
    camera_flight_timer_.stop(); camera_flight_keys_.fill(false);
  } else spatial_updates_.flush(pointer);
  spatial_drag_.reset();
  if (cancel || !camera_flight_timer_.isActive()) finish_camera_navigation_edit(cancel);
  if (cancel) spatial_focus_.reset();
  if (QWidget::mouseGrabber()==this) releaseMouse();
  submit_scene_and_overlays();
}
bool ProductCanvas::dolly_spatial_navigation(QPointF pointer, double factor) {
  if (camera_navigation_mode_==CameraNavigationMode::edit || spatial_drag_) return false;
  auto view=spatial_navigation_view(pointer);
  if (!view || !begin_camera_navigation_edit(*view)) return false;
  view->camera=camera_navigation_mode_==CameraNavigationMode::fly?
      core::fly_camera_view(view->camera,{0,0,camera_flight_speed_*(1-factor)}):
      core::dolly_camera_view(view->camera,spatial_focus_->point,factor);
  const bool applied=apply_camera_navigation_view(std::move(*view));
  if (!applied || !camera_flight_timer_.isActive()) finish_camera_navigation_edit(!applied);
  submit_scene_and_overlays();
  return true;
}
void ProductCanvas::return_to_output_camera() {
  set_camera_navigation_mode(CameraNavigationMode::edit);
  editor_.evaluation.set_editor_camera({});
  spatial_focus_.reset();
  status_changed_(QStringLiteral("Output camera view"));
  submit_scene_and_overlays();
}

bool ProductCanvas::camera_navigation_key(QKeyEvent* event, bool pressed) {
  if (camera_navigation_mode_==CameraNavigationMode::edit) return false;
  if (pressed && event->key()==Qt::Key_Escape) {
    if (!spatial_drag_) finish_camera_navigation_edit(true);
    set_camera_navigation_mode(CameraNavigationMode::edit); event->accept(); return true;
  }
  const auto mods=event->modifiers();
  const std::array keys{QStringLiteral("CameraForward"),QStringLiteral("CameraLeft"),QStringLiteral("CameraBackward"),QStringLiteral("CameraRight")};
  if (!pressed && !event->isAutoRepeat()) {
    bool released = false;
    for (std::size_t i = 0; i < keys.size(); ++i) {
      if (camera_flight_keys_[i] && hotkeys().matches(keys[i], *event, true)) {
        camera_flight_keys_[i] = false; released = true;
      }
    }
    if (released) {
      if (!std::ranges::any_of(camera_flight_keys_, [](bool down) { return down; })) stop_camera_flight();
      event->accept(); return true;
    }
  }
  const auto found=std::find_if(keys.begin(),keys.end(),[&](const auto& id) { return hotkeys().matches(id,*event,!pressed); });
  if (found==keys.end() &&
      (mods.testFlag(Qt::ControlModifier) || mods.testFlag(Qt::MetaModifier) || mods.testFlag(Qt::AltModifier))) return false;
  if (camera_navigation_mode_==CameraNavigationMode::fly && found!=keys.end() && !event->isAutoRepeat()) {
    camera_flight_keys_[std::size_t(found-keys.begin())]=pressed;
    if (std::ranges::any_of(camera_flight_keys_,[](bool down) { return down; })) {
      if (!camera_flight_timer_.isActive()) {
        if (auto view=spatial_navigation_view(pointer_view_.value_or(QPointF(width()/2.,height()/2.)));
            view && begin_camera_navigation_edit(*view)) {
          camera_flight_speed_=std::max(100.,std::abs(view->camera.world_to_view.map(spatial_focus_->point).z)*.5);
          camera_flight_clock_.start(); camera_flight_timer_.start();
        }
      }
    } else stop_camera_flight();
  }
  // Unmodified canvas shortcuts belong to the active camera mode, not drawing tools.
  event->accept(); return true;
}
void ProductCanvas::stop_camera_flight() {
  camera_flight_timer_.stop(); camera_flight_keys_.fill(false);
  if (camera_flight_look_!=QPointF() && spatial_focus_) {
    core::EditorCameraView view{spatial_focus_->artboard,
        core::fly_camera_view(spatial_focus_->camera,{},camera_flight_look_.x(),camera_flight_look_.y())};
    camera_flight_look_={};
    if (!apply_camera_navigation_view(std::move(view)) && spatial_drag_) end_spatial_navigation({},true);
  }
  camera_flight_look_={};
  if (!spatial_drag_) finish_camera_navigation_edit();
}
void ProductCanvas::advance_camera_flight() {
  if (camera_navigation_mode_!=CameraNavigationMode::fly || !hasFocus()) { stop_camera_flight(); return; }
  if (!spatial_focus_) { stop_camera_flight(); return; }
  // Real elapsed time, so a slow frame does not slow the flight; the cap only bounds a stall.
  const double dt=std::clamp(camera_flight_clock_.restart()/1000.,0.,.25);
  const double x=double(camera_flight_keys_[3])-double(camera_flight_keys_[1]);
  const double z=double(camera_flight_keys_[0])-double(camera_flight_keys_[2]);
  const double length=std::hypot(x,z);
  const auto look=std::exchange(camera_flight_look_,QPointF());
  if (length==0 && look==QPointF()) return;
  core::EditorCameraView view{spatial_focus_->artboard,spatial_focus_->camera};
  if (look!=QPointF()) view.camera=core::fly_camera_view(view.camera,{},look.x(),look.y());
  const double distance=length==0?0:camera_flight_speed_*dt/length;
  if (length!=0) view.camera=core::fly_camera_view(view.camera,{x*distance,0,z*distance});
  if (!apply_camera_navigation_view(std::move(view))) {
    finish_camera_navigation_edit(true); stop_camera_flight();
  }
}
} // namespace vecto::ui::windows
