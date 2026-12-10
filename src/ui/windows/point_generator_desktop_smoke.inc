#include "point_source_regression_smoke.inc"
  void run_point_generator_smoke(const QString& output) {
    using namespace vecto::core;
    smoke_=true;
    setWindowFlag(Qt::WindowStaysOnTopHint,true);show();raise();activateWindow();
    const auto check=[](bool ok,const char* message){if(!ok)throw std::runtime_error(message);};
    try {
      QDir().mkpath(output);
      verify_point_source_regressions(output);
      check(editor_.session.new_document().ok,"new point-source demo");document_path_.clear();
      check(editor_.creation.create_donut().ok,"create donut source");
      const auto source=*editor_.session.selection().primary;
      check(editor_.properties.set_properties({{std::string(kPrimitiveRadius),230.0},
          {std::string(kPrimitiveInnerRadius),100.0}},"Point region").ok,"size region");
      auto* action=findChild<QAction*>(QStringLiteral("CreatePointGenerator"));
      check(action,"Point Generator menu action");action->trigger();
      const auto generator=*editor_.session.selection().primary;
      check(editor_.session.document().find_point_generator(generator)!=nullptr,"menu creates distinct generator");
      check(editor_.properties.set_properties({{std::string(kClonerAreaCount),600.0},{"point_generator.display_size",4.0}},"Point distribution").ok,"point controls");
      const auto original=editor_.frame.scene().point_sources.at(generator)->points;
      const auto before=*editor_.session.document().world_matrix(source);
      const auto generator_world=*editor_.session.document().world_matrix(generator);
      check(editor_.session.set_selection(std::optional<Uuid>{source}).ok,"select point reference");
      check(editor_.properties.set_properties({{std::string(kTransformRotation),37.0},
          {std::string(kTransformScaleX),1.1},{std::string(kTransformScaleY),.7}},"Rotate point reference").ok,"rotate and scale reference");
      const auto follows=[&] {
        const auto delta=compose(*inverse(generator_world),compose(*editor_.session.document().world_matrix(source),
            compose(*inverse(before),generator_world)));
        const auto& current=editor_.frame.scene().point_sources.at(generator)->points;
        check(current.size()==original.size(),"reference transform retains population");
        for(std::size_t i=0;i<current.size();++i) {
          const auto expected=transform_point(delta,original[i].position);
          check(current[i].id==original[i].id &&
              std::hypot(current[i].position.x-expected.x,current[i].position.y-expected.y)<1e-5,
              "point reference rotation follows through editor");
        }
      };
      follows();check(editor_.session.undo().ok,"reference transform Undo");follows();
      check(editor_.session.redo().ok,"reference transform Redo");follows();
      check(editor_.session.set_selection(std::optional<Uuid>{generator}).ok,"restore generator selection");
      check(editor_.fields.create_effector(EffectorKind::plain,CreationMode::child).ok,"point Effector");
      const auto effector=*editor_.session.selection().primary;
      check(editor_.properties.set_properties({{"effector.value",-.3},{std::string(kEffectorOpacity),-.25},
          {std::string(kEffectorScaleX),.5},{std::string(kEffectorScaleY),.25},
          {std::string(kEffectorHue),80.0},{std::string(kEffectorPositionX),18.0},
          {std::string(kEffectorPositionY),0.0}},"Point motion").ok,"Effector motion");
      check(editor_.session.set_selection(std::optional<Uuid>{generator}).ok,"select generator");
      workspace_.right_dock_width=450;workspace_.right_dock_collapsed=false;
      workspace_.object_manager_height=280;workspace_.object_manager_tab_active=false;
      resize(1500,950);apply_layout();canvas_->submit_scene();sync_panels();
      attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->object_attributes());
      check(attributes_panel_->tabs()->indexOf(attributes_panel_->effector_attributes())>=0,"generator has Effectors tab");
      check(attributes_panel_->object_attributes()->currentWidget()==attributes_panel_->point_generator_scroll(),"distinct procedural inspector");
      check(attributes_panel_->point_generator_attributes()->findChildren<QTabBar*>().empty(),"no nested generator tabs");
      check(attributes_panel_->tabs()->indexOf(attributes_panel_->point_generator_attributes()->child_transforms_page())>=0&&
            attributes_panel_->tabs()->tabText(attributes_panel_->tabs()->indexOf(attributes_panel_->point_generator_attributes()->child_transforms_page()))=="Child Transforms"&&
            attributes_panel_->tabs()->indexOf(attributes_panel_->point_generator_attributes()->display_page())>=0,"flat generator pages");
      check(editor_.session.save(std::filesystem::path((output+"/point-generator-demo.vecto").toStdWString())).ok,"save point demo");
      QTimer::singleShot(500,this,[this,output,generator,source,effector] {
        bool ok=attributes_panel_->point_generator_attributes()->grab().save(output+"/inside-shape-controls.png");
#ifdef VECTO_LINKED_IMAGES
        settle_compositor_for_capture();
        ok=image_smoke_capture().save(output+"/inside-shape-desktop.png")&&ok;
#endif
        auto* child_page=attributes_panel_->point_generator_attributes()->child_transforms_page();
        auto* bar=attributes_panel_->tabs()->tabBar();const auto click=bar->tabRect(attributes_panel_->tabs()->indexOf(child_page)).center();
        QMouseEvent press(QEvent::MouseButtonPress,click,bar->mapToGlobal(click),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease,click,bar->mapToGlobal(click),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(bar,&press);QApplication::sendEvent(bar,&release);
        ok=attributes_panel_->tabs()->currentWidget()==child_page&&ok;
        ok=editor_.session.set_selection(std::optional<Uuid>{source}).ok&&ok;sync_panels();
        ok=editor_.session.set_selection(std::optional<Uuid>{generator}).ok&&ok;sync_panels();
        ok=attributes_panel_->tabs()->currentWidget()==child_page&&ok;
#ifdef VECTO_LINKED_IMAGES
        settle_compositor_for_capture();
        ok=image_smoke_capture().save(output+"/child-transforms-desktop.png")&&ok;
#endif
        ok=editor_.properties.set_properties({{std::string(kClonerDistribution),std::string("path")}},"Path mode").ok&&ok;
        ok=editor_.properties.set_properties({{std::string(kClonerPathCount),64.0},{"point_generator.show_orientation",true}},"Curve points").ok&&ok;
        canvas_->submit_scene();sync_panels();attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->object_attributes());
        QTimer::singleShot(400,this,[this,output,generator,source,effector,ok]() mutable {
#ifdef VECTO_LINKED_IMAGES
          settle_compositor_for_capture();
          ok=image_smoke_capture().save(output+"/along-curve-desktop.png")&&ok;
#endif
          ok=editor_.creation.create_editable_point_cloud(generator).ok&&ok;
          const auto cloud=editor_.session.selection().primary;
          canvas_->submit_scene();sync_panels();attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->object_attributes());
          ok=cloud && editor_.session.document().find_point_cloud(*cloud) &&
              attributes_panel_->object_attributes()->currentWidget()==attributes_panel_->point_cloud_object_page() &&
              attributes_panel_->tabs()->indexOf(attributes_panel_->effector_attributes())>=0 && ok;
          ok=editor_.session.document().find_point_generator(generator) && editor_.session.document().contains_node(source) && ok;
          QTimer::singleShot(400,this,[this,output,effector,ok]() mutable {
            ok=attributes_panel_->point_cloud_attributes()->grab().save(output+"/manual-controls.png")&&ok;
#ifdef VECTO_LINKED_IMAGES
            settle_compositor_for_capture();
            ok=image_smoke_capture().save(output+"/manual-desktop.png")&&ok;
#endif
            ok=editor_.session.set_selection(std::optional<Uuid>{effector}).ok&&ok;
            canvas_->submit_scene();sync_panels();attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->object_attributes());
            QTimer::singleShot(400,this,[this,output,effector,ok]() mutable {
              const auto markers=canvas_->visible_point_marker_count();
              qInfo("POINT-004 selected Effector markers: %llu",static_cast<unsigned long long>(markers));
              ok=editor_.session.selection().primary==effector&&markers==128&&ok;
#ifdef VECTO_LINKED_IMAGES
              settle_compositor_for_capture();
              ok=image_smoke_capture().save(output+"/effector-selected-desktop.png")&&ok;
#endif
              QFile report(output+"/native-report.txt");
              if(report.open(QIODevice::WriteOnly)) {
                report.write((QString("Visible markers: %1\n").arg(qulonglong(markers))).toUtf8());
                report.write(ok?
                "Reference rotation/scale and Undo/Redo, shared Point Generator controls, separate manual inspector, Effector attributes, 128 markers across both clouds with Effector selected, editable copy and native captures passed.\n":
                "Shared point native check failed.\n");
              }
              qInfo("POINT-004 native workflow: %s",ok?"passed":"failed");
              if(!QApplication::arguments().contains(QStringLiteral("--keep-open")))QApplication::exit(ok?0:2);
            });
          });
        });
      });
    }catch(const std::exception& e){
      QFile report(output+"/native-report.txt");
      if(report.open(QIODevice::WriteOnly)){report.write("Native check failed: ");report.write(e.what());report.write("\n");}
      qWarning("POINT-004 native workflow: %s",e.what());QApplication::exit(2);
    }
  }
