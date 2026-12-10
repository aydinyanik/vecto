  // Exercise the same corner hit regions, pointer coalescer and release path as the desktop.
  require(editor_.creation.create_rectangle().ok && editor_.properties.set_properties({{std::string(kSpatialEnabled),true},
      {"transform.position.z",2200.0},{"transform.rotation.y",25.0}}).ok,"orientation gizmo 3D card");
  const auto spatial_card=*editor_.session.selection().primary;
  if (editor_.tools.widget_mode()!=CanvasWidgetMode::transform_box) canvas_->activate_move_tool();
  require(editor_.tools.widget_mode()==CanvasWidgetMode::transform_box,"3D transform handle mode");
  canvas_->frame_selected(); sync_panels(); QApplication::processEvents();
  const auto viewport_base=DocumentCodec::encode(editor_.session.document());
  require(editor_.frame.editor_camera() &&
      editor_.session.document().find_artboard(editor_.session.active_artboard_id())->output_camera==active_camera,"3D F uses an internal view");
  const auto cube_center=QPointF{canvas_->width()-66.,70.};
  const auto pointer_event=[&](QEvent::Type type,QPointF p,Qt::MouseButton button,Qt::MouseButtons buttons) {
    QMouseEvent event(type,p,canvas_->mapToGlobal(p.toPoint()),button,buttons,Qt::NoModifier);
    QApplication::sendEvent(canvas_,&event);
  };
  const auto cube_before=editor_.frame.editor_camera()->camera.world_to_view;
  const auto initial_orientation=make_view_orientation_gizmo(editor_.frame.editor_camera()->camera,{cube_center.x(),cube_center.y()});
  const auto negative_z=std::ranges::find_if(initial_orientation.axes,[](const auto& axis) { return axis.axis==2 && !axis.positive; });
  const QPointF negative_z_point{negative_z->center.x,negative_z->center.y};
  pointer_event(QEvent::MouseButtonPress,negative_z_point,Qt::LeftButton,Qt::LeftButton);
  pointer_event(QEvent::MouseMove,negative_z_point+QPointF{48,-25},Qt::NoButton,Qt::LeftButton);
  pointer_event(QEvent::MouseButtonRelease,negative_z_point+QPointF{48,-25},Qt::LeftButton,Qt::NoButton);
  QApplication::processEvents();
  require(editor_.frame.editor_camera()->camera.world_to_view!=cube_before &&
      DocumentCodec::encode(editor_.session.document())==viewport_base,"axis gizmo drag uses the internal camera without changing active camera or keys");
  const auto cube_turn=compose(editor_.frame.editor_camera()->camera.world_to_view,*inverse(cube_before));
  require(cube_turn.map({0,0,-1}).x>cube_turn.map({0,0,0}).x &&
      cube_turn.map({0,0,-1}).y<cube_turn.map({0,0,0}).y,
       "axis gizmo drag pulls the near side in both pointer directions, matching Orbit");
  const auto negative_z_orbit=editor_.frame.editor_camera()->camera;
  const auto orbit_dolly_point=cube_center+QPointF{42,74};
  pointer_event(QEvent::MouseButtonPress,orbit_dolly_point,Qt::LeftButton,Qt::LeftButton);
  pointer_event(QEvent::MouseButtonRelease,orbit_dolly_point+QPointF{0,24},Qt::LeftButton,Qt::NoButton);
  const auto negative_z_dolly=editor_.frame.editor_camera()->camera;
  require(negative_z_dolly.world_to_view!=negative_z_orbit.world_to_view ||
      negative_z_dolly.lens.orthographic_height>negative_z_orbit.lens.orthographic_height,
      "dolly out remains responsive after dragging the negative Z endpoint");
  const auto& scene=editor_.frame.scene();
  const auto spatial_item=std::ranges::find(scene.items,spatial_card,&DrawItem::owner);
  require(spatial_item!=scene.items.end() && spatial_item->spatial_card,"moved view retains spatial item");
  const auto& card_view=*spatial_item->spatial_card;
  const auto* pose=editor_.session.displayed_document().transform_of(spatial_card);
  const auto pivot=spatial_world(editor_.session.displayed_document(),spatial_card)->map({pose->origin.x,pose->origin.y,pose->spatial.origin_z});
  const auto world0=canvas_->view_point_for_world({0,0}),world1=canvas_->view_point_for_world({1,0});
  CanvasProjection projection; projection.scale=world1.x()-world0.x(); projection.offset={world0.x(),world0.y()};
  const auto gizmo=make_spatial_move_gizmo(card_view.camera,pivot,card_view.board_to_world,projection);
  require(gizmo && gizmo->visible[2],"3D move gizmo exposes a projected Z axis");
  const auto start=QPointF{gizmo->axes[2].x,gizmo->axes[2].y};
  const auto end=start+QPointF{(start.x()-gizmo->origin.x)*.4,(start.y()-gizmo->origin.y)*.4};
  require(editor_.timeline.set_auto_key(true).ok,"3D gizmo Auto Key");
  pointer_event(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
  pointer_event(QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
  pointer_event(QEvent::MouseButtonRelease,end,Qt::LeftButton,Qt::NoButton);
  QApplication::processEvents();
  require(editor_.session.document().find_base_animation_track(spatial_card,"transform.position.z") &&
      !editor_.session.document().find_base_animation_track(spatial_card,kTransformPositionX) &&
      !editor_.session.document().find_base_animation_track(spatial_card,kTransformPositionY),"production Z arrow keys depth alone");
  require(editor_.session.undo().ok && DocumentCodec::encode(editor_.session.document())==viewport_base,"one undo restores production gizmo move");
  canvas_->submit_scene_and_overlays(); sync_panels(); QApplication::processEvents();
  pointer_event(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
  pointer_event(QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
  key(canvas_,Qt::Key_Escape);
  require(!editor_.session.transaction_active() && DocumentCodec::encode(editor_.session.document())==viewport_base,"Escape cancels production 3D move");
  // W (3D Tools) while the gizmo shows switches it to Local axes instead of the 2D Blend tool: the
  // X arrow follows the card's 25 degree turn about Y, so dragging it moves the card in X and Z.
  key(canvas_,Qt::Key_W);
  QApplication::processEvents();
  const auto local_frame=spatial_local_frame(*spatial_world(editor_.session.displayed_document(),spatial_card));
  const auto local_gizmo=make_spatial_move_gizmo(card_view.camera,pivot,card_view.board_to_world,projection,
      SpatialGizmoMode::move,local_frame);
  require(local_gizmo && local_gizmo->visible[0] && std::abs(local_frame[0].z)>.3,"Local gizmo X follows the card's Y turn");
  const auto local_start=QPointF{local_gizmo->axes[0].x,local_gizmo->axes[0].y};
  const auto local_end=local_start+QPointF{(local_start.x()-local_gizmo->origin.x)*.4,(local_start.y()-local_gizmo->origin.y)*.4};
  pointer_event(QEvent::MouseButtonPress,local_start,Qt::LeftButton,Qt::LeftButton);
  pointer_event(QEvent::MouseMove,local_end,Qt::NoButton,Qt::LeftButton);
  pointer_event(QEvent::MouseButtonRelease,local_end,Qt::LeftButton,Qt::NoButton);
  QApplication::processEvents();
  require(editor_.session.document().find_base_animation_track(spatial_card,kTransformPositionX) &&
      editor_.session.document().find_base_animation_track(spatial_card,"transform.position.z"),
      "W switches the gizmo to Local axes: its X arrow moves along the card's own X");
  require(editor_.session.undo().ok && DocumentCodec::encode(editor_.session.document())==viewport_base,"one undo restores the Local gizmo move");
  // The globe/box button under the view axes shows its help on hover and switches the axes too.
  const QPointF space_button=cube_center+QPointF{42,74.+36*5};
  pointer_event(QEvent::MouseMove,space_button,Qt::NoButton,Qt::NoButton);
  require(canvas_->toolTip().startsWith(QStringLiteral("Local axes · Gizmo axes:")),"the gizmo space button shows Local and its help");
  pointer_event(QEvent::MouseButtonPress,space_button,Qt::LeftButton,Qt::LeftButton);
  pointer_event(QEvent::MouseButtonRelease,space_button,Qt::LeftButton,Qt::NoButton);
  pointer_event(QEvent::MouseMove,space_button+QPointF{0,1},Qt::NoButton,Qt::NoButton);
  require(canvas_->toolTip().startsWith(QStringLiteral("World axes · ")),"the gizmo space button returns to World");
  canvas_->submit_scene_and_overlays(); sync_panels(); QApplication::processEvents();
  (void)capture(QStringLiteral("spatial-orientation-and-move-gizmos"));
  const auto visits=canvas_->metrics().scene_items_visited;
  for (unsigned i=0;i<4;++i) {
    pointer_event(QEvent::MouseMove,cube_center,Qt::NoButton,Qt::NoButton);
    for (unsigned control=0;control<4;++control)
      pointer_event(QEvent::MouseMove,cube_center+QPointF{42,74.+36*control},Qt::NoButton,Qt::NoButton);
    pointer_event(QEvent::MouseMove,{cube_center.x()-130,cube_center.y()},Qt::NoButton,Qt::NoButton);
  }
  require(canvas_->metrics().scene_items_visited==visits,"axis and control hover reuse retained artwork without rendering the scene again");
  // An axis click must frame all artwork even after the canvas was panned away,
  // with only one of the two depth-separated cards selected.
  const auto pan_start=QPointF{canvas_->width()/2.,canvas_->height()/2.};
  const auto pan_end=pan_start+QPointF{canvas_->width()*2.,canvas_->height()*2.};
  pointer_event(QEvent::MouseButtonPress,pan_start,Qt::MiddleButton,Qt::MiddleButton);
  pointer_event(QEvent::MouseMove,pan_end,Qt::NoButton,Qt::MiddleButton);
  pointer_event(QEvent::MouseButtonRelease,pan_end,Qt::MiddleButton,Qt::NoButton);
  const auto framing_gizmo=make_view_orientation_gizmo(editor_.frame.editor_camera()->camera,{cube_center.x(),cube_center.y()});
  const auto axis=framing_gizmo.axes.back();
  const QPointF face_center{axis.center.x,axis.center.y};
  pointer_event(QEvent::MouseButtonPress,face_center,Qt::LeftButton,Qt::LeftButton);
  pointer_event(QEvent::MouseButtonRelease,face_center,Qt::LeftButton,Qt::NoButton);
  const auto fitted=editor_.frame.editor_camera()->camera;
  require(fitted.lens.projection==CameraProjection::orthographic,"axis click chooses orthographic view");
  const auto* board=editor_.session.displayed_document().find_artboard(editor_.session.active_artboard_id());
  const auto board_world=affine_from(board->transform);
  const std::array frame_targets{owner,spatial_card};
  const auto framed_bounds=spatial_selection_bounds(editor_.session.displayed_document(),editor_.frame.scene(),board->id,frame_targets);
  require(framed_bounds.has_value(),"both depth-separated cards have framing bounds");
  for (double x:{framed_bounds->minimum.x,framed_bounds->maximum.x})
    for (double y:{framed_bounds->minimum.y,framed_bounds->maximum.y})
      for (double z:{framed_bounds->minimum.z,framed_bounds->maximum.z}) {
        const auto projected=project_spatial_point(fitted,{x,y,z});
        require(projected.has_value(),"axis fit keeps all depth extents inside camera clipping");
        const auto screen=canvas_->view_point_for_world(transform_point(board_world,*projected));
        require(screen.x()>=10 && screen.x()<=canvas_->width()-10 && screen.y()>=10 && screen.y()<=canvas_->height()-10,
            "axis click resets canvas navigation and fits selected and unselected artwork");
      }
  const auto canvas_before_dolly=std::array{canvas_->view_point_for_world({0,0}),canvas_->view_point_for_world({1,0})};
  const auto dolly_point=cube_center+QPointF{42,74};
  pointer_event(QEvent::MouseButtonPress,dolly_point,Qt::LeftButton,Qt::LeftButton);
  pointer_event(QEvent::MouseMove,dolly_point+QPointF{0,-32},Qt::NoButton,Qt::LeftButton);
  pointer_event(QEvent::MouseButtonRelease,dolly_point+QPointF{0,-32},Qt::LeftButton,Qt::NoButton);
  const auto dolly_in=editor_.frame.editor_camera()->camera;
  require(dolly_in.lens.orthographic_height<fitted.lens.orthographic_height,"dragging the magnifier upward dollies inward");
  pointer_event(QEvent::MouseButtonPress,dolly_point,Qt::LeftButton,Qt::LeftButton);
  pointer_event(QEvent::MouseButtonRelease,dolly_point+QPointF{0,32},Qt::LeftButton,Qt::NoButton);
  require(editor_.frame.editor_camera()->camera.lens.orthographic_height>dolly_in.lens.orthographic_height,
       "downward magnifier release flushes the final dolly sample");
  const auto cancel_before=editor_.frame.editor_camera()->camera.world_to_view;
  pointer_event(QEvent::MouseButtonPress,dolly_point,Qt::LeftButton,Qt::LeftButton);
  pointer_event(QEvent::MouseMove,dolly_point+QPointF{0,-30},Qt::NoButton,Qt::LeftButton);
  key(canvas_,Qt::Key_Escape);
  require(editor_.frame.editor_camera()->camera.world_to_view==cancel_before,"Escape restores the previous dolly view");
  const auto hand_point=cube_center+QPointF{42,110};
  const auto before_hand=editor_.frame.editor_camera()->camera;
  const auto pan_probe=*project_spatial_point(before_hand,framed_bounds->center());
  pointer_event(QEvent::MouseButtonPress,hand_point,Qt::LeftButton,Qt::LeftButton);
  pointer_event(QEvent::MouseButtonRelease,hand_point+QPointF{-28,19},Qt::LeftButton,Qt::NoButton);
  const auto panned=editor_.frame.editor_camera()->camera;
  const auto pan_after=*project_spatial_point(panned,framed_bounds->center());
  require(pan_after.x<pan_probe.x && pan_after.y>pan_probe.y && panned.lens==before_hand.lens,
      "hand drag pans the internal camera in the pointer direction without changing the lens");
  const auto wheel_before=editor_.frame.editor_camera()->camera;
  QWheelEvent dolly_wheel(pan_start,canvas_->mapToGlobal(pan_start.toPoint()),QPoint{},QPoint{0,120},
      Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
  QApplication::sendEvent(canvas_,&dolly_wheel);
  require(editor_.frame.editor_camera()->camera.lens.orthographic_height<wheel_before.lens.orthographic_height &&
      editor_.frame.editor_camera()->camera.world_to_view.m[11]==wheel_before.world_to_view.m[11],
      "wheel over the internal 3D viewport dollies the camera");
  require(canvas_before_dolly==std::array{canvas_->view_point_for_world({0,0}),canvas_->view_point_for_world({1,0})} &&
      DocumentCodec::encode(editor_.session.document())==viewport_base,
       "viewport controls and wheel preserve canvas pan/zoom, output camera, artwork and keys");
  (void)capture(QStringLiteral("spatial-axis-fit-and-dolly"));
  open_camera_settings();
  auto* output_view=camera_menu->findChild<QAction*>(QStringLiteral("OutputCameraView"));
  require(output_view,"viewport camera menu offers the output view");
  output_view->trigger(); camera_menu->hide(); QApplication::processEvents();
  require(!editor_.frame.editor_camera() && DocumentCodec::encode(editor_.session.document())==viewport_base,"Output restores assigned camera");
  const auto lock_point=cube_center+QPointF{42,182};
  const auto click_lock=[&] {
    pointer_event(QEvent::MouseButtonPress,lock_point,Qt::LeftButton,Qt::LeftButton);
    pointer_event(QEvent::MouseButtonRelease,lock_point,Qt::LeftButton,Qt::NoButton);
  };
  click_lock();
  require(!editor_.frame.editor_camera() && DocumentCodec::encode(editor_.session.document())==viewport_base,
      "locking uses the assigned camera without authoring a change on toggle");
  const auto camera_base=*editor_.session.document().find_group(active_camera);
  const std::array locked_starts{cube_center,hand_point,dolly_point};
  const std::array locked_deltas{QPointF{26,-17},QPointF{-20,14},QPointF{0,25}};
  const std::array<std::string_view,3> keyed_channels{"transform.rotation.y",kTransformPositionX,"transform.position.z"};
  for (unsigned i=0;i<locked_starts.size();++i) {
    pointer_event(QEvent::MouseButtonPress,locked_starts[i],Qt::LeftButton,Qt::LeftButton);
    pointer_event(QEvent::MouseButtonRelease,locked_starts[i]+locked_deltas[i],Qt::LeftButton,Qt::NoButton);
    require(!editor_.frame.editor_camera() && editor_.session.document().find_base_animation_track(active_camera,keyed_channels[i]) &&
        *editor_.session.document().find_group(active_camera)==camera_base && editor_.session.selection().primary==spatial_card &&
        *editor_.session.document().find_group(inactive_camera)==inactive_before,
        "locked axes, hand and magnifier Auto Key the active camera without baking its base or editing the selection");
    require(editor_.session.undo().ok && DocumentCodec::encode(editor_.session.document())==viewport_base,
        "one undo restores each locked navigation gesture");
    canvas_->submit_scene_and_overlays(); sync_panels(); QApplication::processEvents();
  }
  pointer_event(QEvent::MouseButtonPress,dolly_point,Qt::LeftButton,Qt::LeftButton);
  pointer_event(QEvent::MouseMove,dolly_point+QPointF{0,24},Qt::NoButton,Qt::LeftButton);
  key(canvas_,Qt::Key_Escape);
  require(!editor_.session.transaction_active() && DocumentCodec::encode(editor_.session.document())==viewport_base,
      "Escape cancels locked camera navigation");
  const auto output_before=*output_camera_view(editor_.session.displayed_document(),*editor_.session.displayed_document().find_artboard(editor_.session.active_artboard_id()));
  const auto locked_orientation=make_view_orientation_gizmo(output_before,{cube_center.x(),cube_center.y()});
  const auto locked_axis=locked_orientation.axes.back().center;
  pointer_event(QEvent::MouseButtonPress,{locked_axis.x,locked_axis.y},Qt::LeftButton,Qt::LeftButton);
  pointer_event(QEvent::MouseButtonRelease,{locked_axis.x,locked_axis.y},Qt::LeftButton,Qt::NoButton);
  require(!editor_.frame.editor_camera() && DocumentCodec::encode(editor_.session.document())!=viewport_base &&
      *camera_of(editor_.session.document(),active_camera)==active_lens,"locked axis snap frames the active camera with its lens intact");
  require(editor_.session.undo().ok && DocumentCodec::encode(editor_.session.document())==viewport_base,"locked axis snap is one undo step");
  canvas_->submit_scene_and_overlays(); sync_panels(); QApplication::processEvents();
  click_lock();
  require(editor_.frame.editor_camera() && DocumentCodec::encode(editor_.session.document())==viewport_base,
      "unlocking immediately switches to a temporary camera");
  pointer_event(QEvent::MouseButtonPress,dolly_point,Qt::LeftButton,Qt::LeftButton);
  pointer_event(QEvent::MouseButtonRelease,dolly_point+QPointF{0,30},Qt::LeftButton,Qt::NoButton);
  require(editor_.frame.editor_camera()->camera.world_to_view!=output_before.world_to_view &&
      DocumentCodec::encode(editor_.session.document())==viewport_base,"unlocked dolly leaves the assigned camera and keys untouched");
  (void)capture(QStringLiteral("spatial-camera-lock"));
