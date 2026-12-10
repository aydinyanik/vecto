  void verify_point_source_regressions(const QString& output) {
    using namespace vecto::core;
    const auto check=[](bool ok,const char* message){if(!ok)throw std::runtime_error(message);};
    const auto mouse=[](QWidget* target,QEvent::Type type,QPointF p,Qt::MouseButton button,Qt::MouseButtons held) {
      QMouseEvent event(type,p,target->mapToGlobal(p.toPoint()),button,held,Qt::NoModifier);
      QApplication::sendEvent(target,&event);QApplication::processEvents();
    };
    check(editor_.session.new_document().ok&&editor_.creation.create_rectangle().ok,"native Bend rectangle");
    const auto rect=*editor_.session.selection().primary;
    check(editor_.creation.create_point_generator().ok,"native Bend reference");
    const auto generator=*editor_.session.selection().primary;
    const auto population=editor_.frame.scene().point_sources.at(generator)->points;
    check(editor_.session.set_selection(std::optional<Uuid>{rect}).ok&&editor_.creation.create_bend().ok,"native parent Bend");
    const auto bend=*editor_.session.selection().primary;
    sync_panels();attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->object_attributes());canvas_->submit_scene();
    auto* field=findChild<QDoubleSpinBox*>(QString::fromUtf8(kBendStrength.data(),int(kBendStrength.size())));
    check(field&&field->property("scrubbableNumeric").toBool(),"native Bend scrub field");
    const QPointF p{20,field->height()/2.};
    mouse(field,QEvent::MouseButtonPress,p,Qt::LeftButton,Qt::LeftButton);
    mouse(field,QEvent::MouseMove,p+QPointF{55,0},Qt::NoButton,Qt::LeftButton);
    check(editor_.session.document().find_bend(bend)->strength!=0,"native Bend preview angle");
    mouse(field,QEvent::MouseButtonRelease,p+QPointF{55,0},Qt::LeftButton,Qt::NoButton);
    check(!editor_.session.transaction_active(),"native Bend release commits");
    const auto source=std::ranges::find_if(editor_.frame.scene().items,[&](const auto& item){return item.owner==rect||item.source==rect;});
    check(source!=editor_.frame.scene().items.end()&&source->path->elements.size()>5,"native Bend remains deformed after release");
    check(!editor_.evaluation.evaluation_warning(),"native solid fill has no mapping warning");
    const auto& current=editor_.frame.scene().point_sources.at(generator)->points;
    check(current.size()==population.size(),"native Bend preserves points");
    for(std::size_t i=0;i<current.size();++i)
      check(std::hypot(current[i].position.x-population[i].position.x,current[i].position.y-population[i].position.y)<1e-5,"native points ignore source Bend");
#ifdef VECTO_LINKED_IMAGES
    settle_compositor_for_capture();check(image_smoke_capture().save(output+"/bend-released-desktop.png"),"capture released Bend");
#endif
    check(editor_.session.new_document().ok&&editor_.creation.create_point_cloud().ok,"native Manual Point Cloud");
    const auto cloud=*editor_.session.selection().primary;
    auto display=*editor_.session.document().find_point_cloud(cloud);display.display_size=18;display.display_color={103,181,166,255};
    check(editor_.session.begin_transaction("Marker display").ok&&editor_.properties.stream_point_cloud(cloud,display).ok&&editor_.session.commit_transaction().ok,"native marker color");
    sync_panels();canvas_->activate_point_cloud_tool();
    auto settings=canvas_->point_cloud_brush();settings.mode=PointCloudBrushMode::place;settings.value=1;
    settings.value_randomness=0;canvas_->set_point_cloud_brush(settings);
    const QPointF center{canvas_->width()/2.,canvas_->height()/2.};
    mouse(canvas_,QEvent::MouseButtonPress,center,Qt::LeftButton,Qt::LeftButton);
    mouse(canvas_,QEvent::MouseButtonRelease,center,Qt::LeftButton,Qt::NoButton);
    check(editor_.session.document().find_point_cloud(cloud)->points.size()==1,"native placed point");
    canvas_->activate_move_tool();canvas_->submit_scene();
#ifdef VECTO_LINKED_IMAGES
    settle_compositor_for_capture();const auto before=image_smoke_capture();
    check(before.save(output+"/value-before-desktop.png"),"capture initial Value");
    const auto sample=canvas_->mapTo(this,center.toPoint()+QPoint{2,2})*devicePixelRatioF();
    const auto original=before.pixelColor(sample);
    check(std::abs(original.red()-103)<4&&std::abs(original.green()-181)<4&&std::abs(original.blue()-166)<4,"native marker matches display swatch");
#endif
    canvas_->activate_point_cloud_tool();settings.mode=PointCloudBrushMode::value;
    settings.value=0;settings.strength=1;settings.flow=1;settings.radius=70;
    canvas_->set_point_cloud_brush(settings);
    mouse(canvas_,QEvent::MouseButtonPress,center,Qt::LeftButton,Qt::LeftButton);
#ifdef VECTO_LINKED_IMAGES
    settle_compositor_for_capture();check(image_smoke_capture().save(output+"/value-preview-desktop.png"),"capture Value preview");
#endif
    mouse(canvas_,QEvent::MouseButtonRelease,center,Qt::LeftButton,Qt::NoButton);
    const auto painted=editor_.session.document().find_point_cloud(cloud)->points.front();
    check(painted.value<.1&&painted.opacity==1&&painted.color==Color{255,255,255,255},"Value brush changes only scalar");
    canvas_->activate_move_tool();canvas_->submit_scene();
#ifdef VECTO_LINKED_IMAGES
    settle_compositor_for_capture();const auto after=image_smoke_capture();
    check(after.save(output+"/value-painted-desktop.png")&&after.pixelColor(sample).green()<original.green()/2,"Value brush changes rendered shading");
#endif
    check(editor_.session.undo().ok&&editor_.session.document().find_point_cloud(cloud)->points.front().value==1,"Value brush Undo");
    check(editor_.session.redo().ok&&editor_.session.document().find_point_cloud(cloud)->points.front().value==painted.value,"Value brush Redo");
    QFile report(output+"/regressions-report.txt");
    if(report.open(QIODevice::WriteOnly))report.write("Native Bend scrub/release and stable points; display swatch pixels; Value brush, rendered shading and Undo/Redo passed.\n");
  }
