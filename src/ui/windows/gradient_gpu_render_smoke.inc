// Exercise the live Ganesh presenter, including the full sampled ramp and Noise
// remapping, rather than inferring GPU execution from an offscreen raster test.
for(const bool path:{false,true}) {
  if(!check(editor_.session.new_document().ok && editor_.timeline.set_auto_key(false).ok &&
      editor_.creation.create_rectangle().ok,"GPU gradient fixture")) return false;
  const auto owner=*editor_.session.selection().primary;
  const AppearanceTarget target{AppearanceOwnerKind::base,owner};
  if(!check(editor_.appearance.add_appearance_entry(target,path?AppearanceEntryKind::stroke:AppearanceEntryKind::fill).ok,
      "GPU gradient appearance")) return false;
  const AppearanceEntrySelection entry{target,editor_.session.document().appearance.appearance_entries(target)->back().id};
  check(path?editor_.appearance.set_path_gradient_mode({entry},PathGradientMode::radial,true).ok:
      editor_.appearance.set_fill_material_type({entry},FillMaterialType::radial_gradient).ok,"GPU gradient mode");
  std::vector<GradientSample> samples;
  for(unsigned i=0;i<256;++i) {
    const double t=double(i)/255.; samples.push_back({t,Color{t,t*t,1.-.4*t,1.}});
  }
  check(path?editor_.appearance.set_sampled_path_gradient(entry,samples,256).ok:
      editor_.appearance.set_sampled_gradient(entry,samples,256).ok,"GPU full sampled ramp");
  ScalarNoiseSettings noise; noise.mapping=ScalarNoiseMapping::object_bounds;
  for(unsigned i=0;i<64;++i) {
    const double x=double(i)/63., step=1./63.; SplineProfilePoint point;
    point.id=make_uuid_v7(); point.position=x; point.value=2*x*x-1;
    if(i>0) point.in_handle={-.1*step,-4*x*step/3.};
    if(i<63) point.out_handle={.8*step,4*x*step/3.};
    noise.remap.push_back(point);
  }
  MaterialProperties properties; properties.noise=noise;
  check(path?editor_.appearance.set_path_gradient_properties({entry},properties).ok:
      editor_.appearance.set_material_properties({entry},properties).ok,"GPU Noise remap setup");
  sync_panels(); canvas_->frame_selected(); QApplication::processEvents();
  for(const auto mode:{PathGradientMode::linear,PathGradientMode::radial,PathGradientMode::conic,
      PathGradientMode::diamond,PathGradientMode::noise}) {
    const auto before=canvas_->metrics();
    check(path?editor_.appearance.set_path_gradient_mode({entry},mode).ok:
        editor_.appearance.set_fill_material_type({entry},path_gradient_material_type(mode)).ok,"GPU gradient family");
    sync_panels(); canvas_->submit_scene(); canvas_->repaint(); QApplication::processEvents();
    const auto after=canvas_->metrics();
    check(canvas_->renderer_healthy() && after.frames_presented>before.frames_presented &&
        after.scene_draw_calls>before.scene_draw_calls,"Gradient family presents through the live GPU renderer");
    check(after.material_sampled_pixels==before.material_sampled_pixels &&
        after.material_cache_misses==before.material_cache_misses &&
        after.interactive_readbacks==before.interactive_readbacks,
         "Full sampled Fill/Stroke gradients and Noise remap never rasterize CPU tiles or read back the GPU");
  }
  // Keep a small live-edit timing probe beside the GPU regression. In particular,
  // a two-key ramp must not pay a large per-frame upload or inspector cost.
  check(path?editor_.appearance.set_path_gradient_mode({entry},PathGradientMode::radial).ok:
      editor_.appearance.set_fill_material_type({entry},FillMaterialType::radial_gradient).ok,"Gradient edit timing mode");
  check(path?editor_.appearance.set_sampled_path_gradient(entry,samples,2).ok:
      editor_.appearance.set_sampled_gradient(entry,samples,2).ok,"Gradient edit timing ramp");
  properties.noise=ScalarNoiseSettings{};
  check(path?editor_.appearance.set_path_gradient_properties({entry},properties).ok:
      editor_.appearance.set_material_properties({entry},properties).ok,"Gradient edit timing parameters");
  sync_panels();
  if(auto* rows=findChild<QListWidget*>("AppearanceUnifiedRows"))
    for(int row=0;row<rows->count();++row)
      if(rows->item(row)->data(Qt::UserRole+3).toString()==QString::fromStdString(entry.entry.text()))
        rows->setCurrentRow(row,QItemSelectionModel::ClearAndSelect);
  QApplication::processEvents();
  const auto& authored=editor_.session.document().appearance.appearance_entries(target)->back();
  const auto stop=(path?authored.path_length_material->stops:authored.material.stops).back().id;
  check(editor_.session.begin_transaction("Gradient edit timing").ok,"Gradient edit timing gesture");
  double edit_ms=0,refresh_ms=0,present_ms=0;
  constexpr int edits=24,warmup=4;
  for(int i=0;i<edits+warmup;++i) {
    QElapsedTimer elapsed; elapsed.start();
    const double position=.55+.4*double(i)/double(edits+warmup);
    check(path?editor_.appearance.move_path_gradient_stops({{entry,stop}},position).ok:
        editor_.appearance.move_gradient_stop(entry,stop,position).ok,"Gradient edit timing update");
    const double edit=elapsed.nsecsElapsed()/1.e6; elapsed.restart();
    sync_panels(); const double refreshed=elapsed.nsecsElapsed()/1.e6; elapsed.restart();
    canvas_->submit_scene(); canvas_->repaint(); QApplication::processEvents();
    if(i>=warmup) {edit_ms+=edit; refresh_ms+=refreshed; present_ms+=elapsed.nsecsElapsed()/1.e6;}
  }
  check(editor_.session.cancel_transaction().ok,"Gradient edit timing cancellation");
  std::fprintf(stderr,"Gradient edit timing %s: edit=%.3f refresh=%.3f present=%.3f ms\n",
      path?"Stroke":"Fill",edit_ms/edits,refresh_ms/edits,present_ms/edits);
  appearance_settings_popover_->showBelow(*(path?static_cast<QWidget*>(quick_fields_->stroke()):static_cast<QWidget*>(quick_fields_->fill())),
      path?AppearanceEntryKind::stroke:AppearanceEntryKind::fill);
  auto* quick_rows=appearance_settings_popover_->findChild<QListWidget*>("AppearanceUnifiedRows");
  for(int row=0;quick_rows && row<quick_rows->count();++row)
    if(quick_rows->item(row)->data(Qt::UserRole+3).toString()==QString::fromStdString(entry.entry.text()))
      quick_rows->setCurrentRow(row,QItemSelectionModel::ClearAndSelect);
  QWidget* ramp=nullptr;
  const auto* card=appearance_settings_popover_->findChild<QWidget*>(path?"StrokeGradientControls":"GradientCard");
  if(card) for(auto* widget:card->findChildren<QWidget*>())
    if(widget->accessibleName()==QStringLiteral("Gradient ramp and keys")) {ramp=widget; break;}
  check(ramp!=nullptr && quick_rows,"Quick toolbar exposes the selected gradient ramp");
  if(ramp && quick_rows) {
    if(auto* scroll=appearance_settings_popover_->findChild<QScrollArea*>("AppearanceSettingsScroll"))
      scroll->ensureWidgetVisible(ramp);
    QApplication::processEvents();
    check(ramp->isVisible(),"Quick toolbar timing uses a visible gradient ramp");
    const auto before_drag=editor_.session.document(); const auto before_history=editor_.session.undo_size();
    int row_resets=0;
    const auto reset_connection=connect(quick_rows->model(),&QAbstractItemModel::modelReset,
        this,[&] {++row_resets;});
    const auto send=[&](QEvent::Type type,QPointF point,Qt::MouseButton button,Qt::MouseButtons buttons) {
      QMouseEvent event(type,point,ramp->mapToGlobal(point),button,buttons,Qt::NoModifier);
      QApplication::sendEvent(ramp,&event);
    };
    send(QEvent::MouseButtonPress,{double(ramp->width()-10),53.},Qt::LeftButton,Qt::LeftButton);
    check(editor_.session.transaction_active(),"Quick gradient key press begins a gesture");
    double callback_ms=0,paint_ms=0;
    for(int i=0;i<edits+warmup;++i) {
      const QPointF point{10.+(.55+.4*double(i)/double(edits+warmup))*(ramp->width()-20.),53.};
      QElapsedTimer elapsed; elapsed.start();
      send(QEvent::MouseMove,point,Qt::NoButton,Qt::LeftButton);
      const double callback=elapsed.nsecsElapsed()/1.e6; elapsed.restart();
      QApplication::processEvents();
      if(i>=warmup) {callback_ms+=callback; paint_ms+=elapsed.nsecsElapsed()/1.e6;}
    }
    const auto& preview=editor_.session.displayed_document().appearance.appearance_entries(target)->back();
    const auto& preview_stops=path?preview.path_length_material->stops:preview.material.stops;
    check(std::abs(preview_stops.back().offset-(.55+.4*double(edits+warmup-1)/double(edits+warmup)))<1.e-8 &&
        row_resets==0 && editor_.session.undo_size()==before_history,
        "Quick gradient previews reach the document without rebuilding stack rows or history");
    disconnect(reset_connection);
    QKeyEvent cancel(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier); QApplication::sendEvent(ramp,&cancel);
    check(editor_.session.document()==before_drag && editor_.session.undo_size()==before_history && !editor_.session.transaction_active(),
        "Quick gradient Escape restores the exact document and history");
    std::fprintf(stderr,"Quick gradient timing %s: callback=%.3f paint=%.3f ms screen=%.1f Hz\n",
        path?"Stroke":"Fill",callback_ms/edits,paint_ms/edits,screen()->refreshRate());
  }
  appearance_settings_popover_->hide();
}
