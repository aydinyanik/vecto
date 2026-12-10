// The active Stroke row owns both quick-toolbar commands and a new axis drawn
// anywhere on the canvas. Neither operation may fall through to the Fill.
{
  check(editor_.session.new_document().ok && editor_.timeline.set_auto_key(false).ok && editor_.creation.create_rectangle().ok,
      "Selected Stroke tool fixture");
  const auto owner=*editor_.session.selection().primary;
  const AppearanceTarget target{AppearanceOwnerKind::base,owner};
  const auto fill=editor_.session.document().appearance.appearance_of(owner)->base_entries.front();
  check(editor_.appearance.add_appearance_entry(target,AppearanceEntryKind::stroke).ok,"Selected Stroke appearance");
  const AppearanceEntrySelection entry{target,editor_.session.document().appearance.appearance_entries(target)->back().id};
  check(editor_.appearance.set_path_gradient_mode({entry},PathGradientMode::radial,true).ok,"Selected Stroke Radial mode");
  canvas_->set_appearance_tool_selection(entry); canvas_->activate_gradient_tool();
  sync_panels(); canvas_->frame_selected(); QApplication::processEvents();
  check(canvas_->gradient_tool_targets_stroke() && canvas_->gradient_tool_selection()==entry &&
      gradient_context_->type()->currentData().toInt()==static_cast<int>(FillMaterialType::radial_gradient),
      "Gradient tool and quick toolbar resolve the selected Stroke");
  QComboBox expected_modes;
  vecto::ui::windows::StrokeSettingsControls::populateGradientModes(expected_modes);
  check(gradient_context_->type()->count() == expected_modes.count(),
      "Stroke quick settings use the full Stroke settings list");
  for (int index = 0; index < expected_modes.count(); ++index) {
    check(gradient_context_->type()->itemText(index) == expected_modes.itemText(index),
        "Stroke quick settings preserve the settings labels and order");
  }
  for (const auto mode : {PathGradientMode::along_curve, PathGradientMode::index}) {
    const auto before_mode = editor_.session.document();
    auto* type = gradient_context_->type();
    type->setFocus();
    type->setCurrentIndex(type->findData(static_cast<int>(path_gradient_material_type(mode))) - 1);
    key(type, Qt::Key_Down);
    type->clearFocus();
    check(editor_.session.document().appearance.appearance_entries(target)->back().path_length_material->mode == mode,
        "Stroke quick settings select Along Curve and Index");
    check(editor_.session.undo().ok && editor_.session.document() == before_mode,
        "Restored Stroke modes have exact undo");
    sync_panels();
  }
  canvas_->set_appearance_tool_selection(AppearanceEntrySelection{target, fill.id});
  sync_panels();
  QComboBox expected_fill_types;
  vecto::ui::windows::FillSettingsControls::populateMaterialTypes(expected_fill_types);
  check(gradient_context_->type()->count() == expected_fill_types.count(),
      "Switching to Fill restores the full Fill settings list");
  for (int index = 0; index < expected_fill_types.count(); ++index) {
    check(gradient_context_->type()->itemText(index) == expected_fill_types.itemText(index) &&
        gradient_context_->type()->itemData(index) == expected_fill_types.itemData(index),
        "Fill quick settings preserve the settings labels, values and order");
  }
  const auto selector_position = gradient_context_->type()->mapToGlobal(QPoint{});
  const auto before_freeform = editor_.session.document();
  auto* fill_type = gradient_context_->type();
  fill_type->setFocus();
  fill_type->setCurrentIndex(fill_type->findData(static_cast<int>(FillMaterialType::freeform_gradient)) - 1);
  key(fill_type, Qt::Key_Down);
  fill_type->clearFocus();
  check(fill_type->currentData().toInt() == static_cast<int>(FillMaterialType::freeform_gradient) &&
      fill_type->mapToGlobal(QPoint{}) == selector_position,
      "Free-form keeps the quick type selector anchored when other controls hide");
  check(editor_.session.undo().ok && editor_.session.document() == before_freeform,
      "Free-form toolbar layout regression restores the original Fill");
  canvas_->set_appearance_tool_selection(entry);
  sync_panels();
  check(gradient_context_->mapping()->itemText(gradient_context_->mapping()->findData(static_cast<int>(MappingSpace::world)))==QStringLiteral("Canvas"),
      "Quick mapping selector names Canvas");
  gradient_context_->mapping()->setFocus(); key(gradient_context_->mapping(),Qt::Key_End); gradient_context_->mapping()->clearFocus();
  const auto stroke=[&]() -> const PathLengthMaterialIntent& {
    return *editor_.session.document().appearance.appearance_entries(target)->back().path_length_material;
  };
  check(stroke().mapping_space==MappingSpace::world,"Quick Canvas mapping edits Stroke");
  const auto endpoint=[&](double t) {
    const auto matrix=inverse(stroke().mapping_transform);
    check(matrix.has_value(),"Selected Stroke axis invertible");
    const auto q=transform_point(*matrix,{t,0.});
    return canvas_->view_point_for_world({q.x,-q.y});
  };
  const auto mouse=[&](QEvent::Type type,QPointF point) {
    QMouseEvent event(type,point,canvas_->mapToGlobal(point.toPoint()),
        type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(canvas_,&event);
  };
  const QPointF start{44.,44.},end{320.,175.};
  const auto before=editor_.session.document(); const auto history=editor_.session.undo_size();
  mouse(QEvent::MouseButtonPress,start);
  check(editor_.session.transaction_active(),"Selected Stroke starts an axis away from its outline");
  mouse(QEvent::MouseMove,(start+end)*.5); mouse(QEvent::MouseButtonRelease,end);
  QApplication::processEvents();
  check(!editor_.session.transaction_active() && editor_.session.undo_size()==history+1 &&
      QLineF(endpoint(0),start).length()<1. && QLineF(endpoint(1),end).length()<1. &&
      editor_.session.document().appearance.appearance_of(owner)->base_entries.front()==fill,
      "Stroke axis follows the pointer in Canvas space and leaves Fill intact");
  const auto after=editor_.session.document();
  check(editor_.session.undo().ok && editor_.session.document()==before && editor_.session.redo().ok && editor_.session.document()==after,
      "Selected Stroke tool draw has exact undo/redo");
  mouse(QEvent::MouseButtonPress,start+QPointF(0,100)); mouse(QEvent::MouseMove,end+QPointF(0,100));
  key(canvas_,Qt::Key_Escape);
  check(!editor_.session.transaction_active() && editor_.session.document()==after,"Selected Stroke tool Escape cancels the axis");
  sync_panels();
  QMouseEvent press(QEvent::MouseButtonPress,gradient_context_->type()->rect().center(),
      gradient_context_->type()->mapToGlobal(gradient_context_->type()->rect().center()),Qt::LeftButton,Qt::LeftButton,Qt::AltModifier);
  QApplication::sendEvent(gradient_context_->type(),&press);
  QMouseEvent release(QEvent::MouseButtonRelease,gradient_context_->type()->rect().center(),
      gradient_context_->type()->mapToGlobal(gradient_context_->type()->rect().center()),Qt::LeftButton,Qt::NoButton,Qt::AltModifier);
  QApplication::sendEvent(gradient_context_->type(),&release);
  const auto property=path_material_animation_property(entry.entry,"mode");
  check(editor_.session.document().find_base_animation_track(owner,property)!=nullptr,"Stroke toolbar mode manual key");
  check(editor_.timeline.set_current_frame(10).ok,"Stroke toolbar keyed mode frame"); sync_panels();
  gradient_context_->type()->setFocus(); key(gradient_context_->type(),Qt::Key_End); gradient_context_->type()->clearFocus();
  const auto value=animation_base_value(editor_.session.displayed_document(),owner,property);
  check(value && std::get<std::string>(*value)=="noise" && stroke().mode==PathGradientMode::radial,
      "Stroke toolbar keys Noise without baking its base");
}
