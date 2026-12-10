  // Real desktop event routing, including the window's global tool-shortcut filter.
  require(editor_.creation.create_rectangle().ok && editor_.properties.set_properties({
      {std::string(kSpatialEnabled),true}}).ok,"camera navigation card");
  const auto owner=*editor_.session.selection().primary;
  canvas_->fit_canvas(); canvas_->submit_scene(); sync_panels(); QApplication::processEvents();
  const auto base=DocumentCodec::encode(editor_.session.document());
  const auto& items=editor_.frame.scene().items;
  const auto found=std::ranges::find(items,owner,&DrawItem::owner);
  require(found!=items.end() && found->spatial_card,"navigation spatial publication");
  const auto bounds=found->transformed_bounds;
  const Point anchor{bounds.x+bounds.width*.6,bounds.y+bounds.height*.4};
  const auto drag=[&](Qt::MouseButton button,QPointF delta) {
    const auto start=canvas_->view_point_for_world(anchor);
    QMouseEvent press(QEvent::MouseButtonPress,start,canvas_->mapToGlobal(start.toPoint()),button,button,Qt::NoModifier);
    QApplication::sendEvent(canvas_,&press);
    const auto end=start+delta;
    QMouseEvent move(QEvent::MouseMove,end,canvas_->mapToGlobal(end.toPoint()),Qt::NoButton,button,Qt::NoModifier);
    QApplication::sendEvent(canvas_,&move);
    QMouseEvent release(QEvent::MouseButtonRelease,end,canvas_->mapToGlobal(end.toPoint()),button,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(canvas_,&release);
    QApplication::processEvents();
  };
  const auto unpanned=canvas_->view_point_for_world(anchor);
  drag(Qt::MiddleButton,{31,17});
  require(!editor_.frame.editor_camera() && canvas_->view_point_for_world(anchor)!=unpanned,
      "MMB remains ordinary canvas pan");
  auto* camera_menu=canvas_->findChild<QMenu*>(QStringLiteral("CameraNavigationMenu"));
  require(camera_menu,"camera settings belong to the viewport");
  auto* orbit=camera_menu->findChild<QAction*>(QStringLiteral("CameraOrbitMode"));
  auto* edit=camera_menu->findChild<QAction*>(QStringLiteral("CameraEditMode"));
  auto* fly=camera_menu->findChild<QAction*>(QStringLiteral("CameraFlyMode"));
  require(orbit && edit && fly,"viewport camera editing choices");
  if (QApplication::arguments().contains(QStringLiteral("--hotkey-navigation-only"))) {
#include "hotkey_navigation_smoke.inc"
#include "hotkey_command_surface_smoke.inc"
    std::puts("Hotkey navigation desktop checks passed");
    QApplication::exit(0); return;
  }
  const auto open_camera_settings=[&] {
    const QPointF point{canvas_->width()-24.,216.};
    for (const auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
      QMouseEvent event(type,point,canvas_->mapToGlobal(point.toPoint()),Qt::LeftButton,
          type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
      QApplication::sendEvent(canvas_,&event);
    }
    QApplication::processEvents();
    require(camera_menu->isVisible(),"Ganesh camera icon opens the settings menu outside the axis gizmo");
  };
  open_camera_settings(); orbit->trigger(); camera_menu->hide(); QApplication::processEvents();
  require(orbit->isChecked(),"viewport camera menu enters orbit mode");
  drag(Qt::LeftButton,{65,-29});
  require(editor_.frame.editor_camera() && DocumentCodec::encode(editor_.session.document())==base,
      "left-drag camera orbit navigates without editing artwork");
  const auto orbit_turn=editor_.frame.editor_camera()->camera.world_to_view;
  require(orbit_turn.map({0,0,-1}).x>orbit_turn.map({0,0,0}).x &&
      orbit_turn.map({0,0,-1}).y<orbit_turn.map({0,0,0}).y,
      "orbit drag pulls the near side in both pointer directions");
  const auto visited=canvas_->metrics().scene_items_visited;
  drag(Qt::LeftButton,{12,8});
  require(canvas_->metrics().scene_items_visited>visited,"consecutive orbit gestures repaint the scene without an MMB nudge");
  const auto orbited=editor_.frame.editor_camera()->camera.world_to_view;
  require(fly,"visible Fly choice");
  open_camera_settings(); fly->trigger(); camera_menu->hide(); QApplication::processEvents();
  require(QApplication::focusWidget()==canvas_,"Fly menu restores keyboard focus to the canvas");
  for (const auto code:{Qt::Key_W,Qt::Key_A}) {
    QKeyEvent press(QEvent::KeyPress,code,Qt::NoModifier);
    QApplication::sendEvent(canvas_,&press);
  }
  QEventLoop flight; QTimer::singleShot(100,&flight,&QEventLoop::quit); flight.exec();
  for (const auto code:{Qt::Key_W,Qt::Key_A}) {
    QKeyEvent release(QEvent::KeyRelease,code,Qt::NoModifier);
    QApplication::sendEvent(canvas_,&release);
  }
  const auto flown=editor_.frame.editor_camera()->camera.world_to_view;
  const auto motion=orbited.map(inverse(flown)->map({0,0,0}));
  require(motion.x<0 && motion.z>0,"W/A move in camera space instead of activating the node tool");
  drag(Qt::LeftButton,{21,13});
  require(editor_.frame.editor_camera()->camera.world_to_view.m!=flown.m,"Fly left-drag looks around");
  key(canvas_,Qt::Key_Escape);
  require(edit->isChecked() && editor_.frame.editor_camera(),"Escape exits camera mode and retains the free view");
  require(DocumentCodec::encode(editor_.session.document())==base,"all navigation remains non-authoring");
  const auto context_menu=[&] {
    bool shown=false;
    QTimer dismiss; dismiss.setSingleShot(true);
    connect(&dismiss,&QTimer::timeout,canvas_,[&] {
      if (auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget())) { shown=true; menu->close(); }
    });
    dismiss.start(50);
    const auto point=canvas_->view_point_for_world(anchor);
    QMouseEvent right(QEvent::MouseButtonPress,point,canvas_->mapToGlobal(point.toPoint()),
        Qt::RightButton,Qt::RightButton,Qt::NoModifier);
    QApplication::sendEvent(canvas_,&right);
    dismiss.stop();
    QMouseEvent released(QEvent::MouseButtonRelease,point,canvas_->mapToGlobal(point.toPoint()),
        Qt::RightButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(canvas_,&released);
    QApplication::processEvents();
    require(shown,"right-click context menu opens and closes after camera editing");
  };
  require(editor_.session.set_selection(owner).ok,"select navigated rectangle for Z editing");
  for (const auto z:{120.0,200.0,0.0}) {
    require(editor_.properties.set_properties({{"transform.position.z",z}}).ok,"edit rectangle Z after free-view navigation");
    canvas_->submit_scene_and_overlays(); sync_panels(); QApplication::processEvents();
  }
  context_menu();
  require(editor_.session.set_selection(owner).ok,"restore the rectangle after context-menu picking");
  canvas_->submit_scene_and_overlays(); sync_panels(); QApplication::processEvents();
  orbit->trigger();
  (void)capture(QStringLiteral("camera-navigation"));
  auto* edit_modes=canvas_->canvas_mode_control();
  require(edit_modes->isVisible(),"editing modes remain visible for the selected rectangle during navigation");
  require(edit_modes->isEnabled(),"editing modes remain enabled during camera navigation");
  for (const auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
    const QPointF point{15,14};
    QMouseEvent event(type,point,edit_modes->mapToGlobal(point.toPoint()),Qt::LeftButton,
        type==QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(edit_modes,&event);
  }
  require(edit->isChecked() && editor_.frame.editor_camera(),"Shape switches directly back to editing");
  canvas_->return_to_output_camera();
  require(edit->isChecked() && !editor_.frame.editor_camera(),"return restores the authored output view");
  fly->trigger();
  require(editor_.session.new_document().ok,"new document after camera navigation");
  canvas_->submit_scene_and_overlays(); sync_panels(); QApplication::processEvents();
  require(edit->isChecked() && !editor_.frame.editor_camera() && canvas_->canvas_mode_control()->isEnabled(),
      "new document restores ordinary editing and clears the free camera");
  require(editor_.creation.create_rectangle().ok && editor_.properties.set_properties({
      {std::string(kSpatialEnabled),true}}).ok,"new document 3D rectangle after camera navigation");
  canvas_->fit_canvas(); canvas_->submit_scene_and_overlays(); sync_panels(); QApplication::processEvents();
  drag(Qt::LeftButton,{23,15});
  context_menu();
  require(editor_.cameras.create_camera(CreationMode::normal).ok && editor_.properties.set_properties({
      {std::string(kCameraDepthOfField),true},{"camera.f_stop",2.8}}).ok,"authored navigation camera");
  const auto active_camera=*editor_.session.selection().primary;
  const auto active_lens=*camera_of(editor_.session.document(),active_camera);
  require(editor_.cameras.create_camera(CreationMode::normal).ok,"inactive selected camera");
  const auto inactive_camera=*editor_.session.selection().primary;
  const auto inactive_before=*editor_.session.document().find_group(inactive_camera);
  require(editor_.cameras.make_output_camera(active_camera).ok,"choose the camera being viewed");
  canvas_->return_to_output_camera(); canvas_->submit_scene_and_overlays(); sync_panels(); QApplication::processEvents();
  const auto authored_base=DocumentCodec::encode(editor_.session.document());
  for (const auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
    const QPointF point{canvas_->width()-24.,252.};
    QMouseEvent event(type,point,canvas_->mapToGlobal(point.toPoint()),Qt::LeftButton,
        type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(canvas_,&event);
  }
  orbit->trigger();
  drag(Qt::LeftButton,{40,-18});
  require(!editor_.frame.editor_camera() && DocumentCodec::encode(editor_.session.document())!=authored_base &&
      *camera_of(editor_.session.document(),active_camera)==active_lens &&
      *editor_.session.document().find_group(inactive_camera)==inactive_before && editor_.session.selection().primary==inactive_camera,
      "orbit edits the active output camera, preserves its lens and leaves another selected camera untouched");
  require(editor_.session.undo().ok && DocumentCodec::encode(editor_.session.document())==authored_base,"one undo restores camera orbit");
  canvas_->submit_scene_and_overlays(); sync_panels(); QApplication::processEvents();
  const auto canvas_before_pan=canvas_->view_point_for_world(anchor);
  drag(Qt::MiddleButton,{31,17});
  require(DocumentCodec::encode(editor_.session.document())!=authored_base && !editor_.frame.editor_camera() &&
      canvas_->view_point_for_world(anchor)==canvas_before_pan && *camera_of(editor_.session.document(),active_camera)==active_lens,
      "MMB pans the active camera instead of the viewport canvas and retains DOF");
  require(editor_.session.undo().ok && DocumentCodec::encode(editor_.session.document())==authored_base,"one undo restores camera pan");
  fly->trigger();
  QKeyEvent forward_press(QEvent::KeyPress,Qt::Key_W,Qt::NoModifier);
  QApplication::sendEvent(canvas_,&forward_press);
  QEventLoop authored_flight; QTimer::singleShot(80,&authored_flight,&QEventLoop::quit); authored_flight.exec();
  QKeyEvent forward_release(QEvent::KeyRelease,Qt::Key_W,Qt::NoModifier);
  QApplication::sendEvent(canvas_,&forward_release);
  require(DocumentCodec::encode(editor_.session.document())!=authored_base && !editor_.frame.editor_camera() &&
      *camera_of(editor_.session.document(),active_camera)==active_lens,"WASD moves the same authored camera with its lens intact");
  require(editor_.session.undo().ok && DocumentCodec::encode(editor_.session.document())==authored_base,"one undo restores keyboard flight");
  canvas_->return_to_output_camera();
  std::puts("Camera navigation desktop checks passed");
#include "spatial_viewport_smoke.inc"
  QApplication::exit(0);
