// Exercise the production canvas through pointer events, including root-level Fields.
{
  check(editor_.creation.create_rectangle());
  check(editor_.properties.set_properties({{std::string(kPrimitiveWidth),20.0},{std::string(kPrimitiveHeight),10.0}}));
  check(editor_.creation.create_generate(GenerateModifierKind::packing,CreationMode::parent));
  const auto generator=*editor_.session.selection().primary;
  check(editor_.properties.set_properties({{"packing.count",80.0},{"packing.fixed_layout",true}}));
  check(editor_.fields.create_field(FieldKind::radial,CreationMode::child));
  const auto radial=*editor_.session.selection().primary;
  check(editor_.properties.set_properties({{std::string(kFieldSizeX),500.0}}));
  check(editor_.fields.set_field_assignments(generator,{{radial,FieldBlendMode::multiply,1,{"packing.scale"}}}));
  if(editor_.tools.widget_mode()!=CanvasWidgetMode::parameter_widgets) {
    check(editor_.tools.activate_or_toggle_move_select());
    if(editor_.tools.widget_mode()!=CanvasWidgetMode::parameter_widgets)check(editor_.tools.activate_or_toggle_move_select());
  }
  const auto near_matrix=[](AffineTransform a,AffineTransform b) {
    return std::abs(a.a-b.a)<1e-6 && std::abs(a.b-b.b)<1e-6 &&
        std::abs(a.c-b.c)<1e-6 && std::abs(a.d-b.d)<1e-6 &&
        std::abs(a.tx-b.tx)<1e-6 && std::abs(a.ty-b.ty)<1e-6;
  };
  const auto population=[&] {
    std::vector<AffineTransform> result;
    for(const auto& item:editor_.frame.scene().items)
      if(item.owner==generator)result.push_back(item.world_matrix);
    return result;
  };
  const auto drag=[&](std::size_t index,QPointF delta,bool cancel) {
    sync_panels();canvas_->submit_scene();QApplication::processEvents();
    const auto handle=canvas_->field_parameter_handle_geometry(index);
    if(!handle)throw std::runtime_error("Field handle missing");
    const auto before=editor_.session.document();const auto old=population();
    const auto history=editor_.session.undo_size();
    const QPointF start=handle->center(),end=start+delta;
    pointer(canvas_,QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
    if(!editor_.session.transaction_active())throw std::runtime_error("Field handle refused drag after reparenting");
    pointer(canvas_,QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
    QElapsedTimer timer;timer.start();
    while(timer.elapsed()<40)QApplication::processEvents();
    const auto preview=population();
    if(editor_.session.document()==before || preview==old)
      throw std::runtime_error("Field drag did not update document and Packing");
    if(cancel) {
      key(canvas_,Qt::Key_Escape);
      if(editor_.session.document()!=before || population()!=old || editor_.session.undo_size()!=history)
        throw std::runtime_error("Field drag cancel did not restore Packing");
      return;
    }
    pointer(canvas_,QEvent::MouseButtonRelease,end,Qt::LeftButton,Qt::NoButton);
    if(editor_.session.transaction_active() || editor_.session.undo_size()!=history+1 || population()!=preview)
      throw std::runtime_error("Field release changed preview alignment or history");
    check(editor_.evaluation.request_evaluation_quality(EvaluationQuality::final));
    const auto final=population();
    if(final.size()!=preview.size())throw std::runtime_error("Field final-quality population changed");
    for(std::size_t i=0;i<final.size();++i)
      if(!near_matrix(final[i],preview[i]))throw std::runtime_error("Field final-quality alignment changed");
    check(editor_.session.undo());check(editor_.session.redo());
  };
  drag(0,{25,15},false);
  log("PACK-003: child Field pointer drag passed");
  const auto before=*editor_.session.document().world_matrix(radial);
  const auto board=editor_.session.document().artboard().id;
  check(editor_.hierarchy.move_hierarchy({radial},{board,{},editor_.session.document().artboard().children.size()}));
  if(!near_matrix(before,*editor_.session.document().world_matrix(radial)) ||
     editor_.session.document().find_generate_modifier(generator)->field_assignments.size()!=1)
    throw std::runtime_error("Field reparent changed world placement or assignment");
  drag(0,{35,20},false);
  drag(2,{25,0},false);
  drag(0,{-30,15},true);
  log("PACK-003: child and root Field pointer drags, resize, release/final quality, cancel, undo/redo passed");
  check(editor_.session.new_document());
}
