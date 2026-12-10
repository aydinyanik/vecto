bool run_transition_handle_smoke() {
  using namespace vecto::core;
  const auto check=[](bool ok,const char* text) {
    if (!ok) qWarning("Transition canvas UI: %s",text);
    return ok;
  };
  if (!check(editor_.creation.create_rectangle().ok,"create source")) return false;
  editor_.tools.set_canvas_widget_mode(CanvasWidgetMode::parameter_widgets);
  canvas_->activate_move_tool(); sync_panels();
  auto* add=findChild<QAction*>(QStringLiteral("AppearanceAddTransition"));
  if (!check(add,"production Transition menu entry")) return false;
  add->trigger(); sync_panels();
  const auto selection=editor_.session.selected_effect();
  if (!check(selection.has_value(),"new Transition selected")) return false;
  const auto target=*selection;
  const auto intent=[&]() -> EffectEntry {
    return *std::ranges::find(*editor_.session.document().effects.effect_entries(target.definition, target.effect),target.effect,&EffectEntry::id);
  };
  EffectProperties p; p.transition.emplace().progress=.35;
  if (!check(intent().type==EffectType::transition && editor_.effects.set_effect_properties({target},p).ok,
      "initialize Transition")) return false;
  sync_panels();
  const auto drag=[&](std::size_t handle,bool cancel) {
    const auto geometry=canvas_->effect_parameter_handle_geometry(handle);
    if (!geometry) return false;
    const QPointF start=geometry->center(),end=start+QPointF{28,15};
    QMouseEvent press(QEvent::MouseButtonPress,start,canvas_->mapToGlobal(start.toPoint()),
        Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent move(QEvent::MouseMove,end,canvas_->mapToGlobal(end.toPoint()),
        Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(canvas_,&press); QApplication::sendEvent(canvas_,&move);
    if (cancel) {
      QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
      QApplication::sendEvent(canvas_,&escape);
    } else {
      QMouseEvent release(QEvent::MouseButtonRelease,end,canvas_->mapToGlobal(end.toPoint()),
          Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
      QApplication::sendEvent(canvas_,&release);
    }
    return true;
  };
  const auto before=editor_.session.document(); const auto history=editor_.session.undo_size();
  if (!check(drag(0,false) && intent().transition.progress!=.35 &&
      editor_.session.undo_size()==history+1 && !editor_.session.transaction_active(),"Progress handle commits one undo") ||
      !check(editor_.session.undo().ok && editor_.session.document()==before,"handle undo restores intent")) return false;
  sync_panels();
  if (!check(drag(1,true) && editor_.session.document()==before && editor_.session.undo_size()==history &&
      !editor_.session.transaction_active(),"Escape cancels the Softness handle")) return false;
  if (!editor_.timeline.set_current_frame(0).ok) return false;
  const auto address=effect_animation_property(target.effect,"transition.progress");
  if (!editor_.timeline.component_animation_command({{target.definition,address}},ComponentKeyCommand::set).ok ||
      !editor_.timeline.set_current_frame(10).ok) return false;
  sync_panels();
  const auto base=intent();
  if (!check(drag(0,false) && intent()==base,"active-track handle edit preserves base intent")) return false;
  const auto* track=editor_.session.document().find_base_animation_track(target.definition,address);
  if (!check(track && track->keys.size()==2,"handle adds the current-frame key")) return false;
  p={}; p.transition.emplace().mode=TransitionMode::noise;
  if (!editor_.effects.set_effect_properties({target},p).ok) return false;
  sync_panels();
  return check(canvas_->effect_parameter_handle_geometry(4).has_value() &&
      !canvas_->effect_parameter_handle_geometry(5),"Noise exposes its mapping-scale handle");
}
