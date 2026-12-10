  void run_physics_motor_smoke(const QString& output) {
    using namespace vecto::core;
    const auto baseline=editor_.session.document();
    if(baseline.physics.rigid_bodies().size()!=3||baseline.physics.physics_constraints().size()!=3) {
      qWarning("PHY-007 native smoke requires three driven examples");
      report_physics_fixture_mismatch("PHY-007", 3, 3);
      QApplication::exit(2);
      return;
    }
    const auto a=baseline.physics.rigid_bodies()[0].owner,b=baseline.physics.rigid_bodies()[1].owner;
    (void)editor_.session.set_selection({a,b},a);
    auto* create=findChild<QAction*>("CreatePhysicsSuspension");
    if(!create){QApplication::exit(2);return;}
    // The Physics menus refresh enabled actions on aboutToShow, as a user opening them would.
    if(auto* menu=qobject_cast<QMenu*>(create->parent()))emit menu->aboutToShow();
    if(!create->isEnabled())qWarning("PHY-007 action CreatePhysicsSuspension is disabled");
    create->trigger();
    const auto created=editor_.session.document().physics.physics_constraints().size();
    const bool undone=created==4&&editor_.session.undo().ok;
    if(created!=4||!undone||editor_.session.document()!=baseline) {
      qWarning("PHY-007 suspension menu/history failed: constraints=%zu (expected 4) undo=%d restored=%d",
               created, undone ? 1 : 0, editor_.session.document()==baseline ? 1 : 0);
      QApplication::exit(2);return;
    }
    const auto c=baseline.physics.physics_constraints().back().id;
    (void)editor_.session.set_selection({c},c);(void)editor_.timeline.set_current_frame(120);
    sync_panels();attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->physics_attributes_scroll());canvas_->submit_scene();
    auto* timer=new QTimer(this);auto attempts=std::make_shared<int>(0);
    connect(timer,&QTimer::timeout,this,[this,timer,attempts,output,baseline] {
      canvas_->submit_scene();if(editor_.frame.physics_pending()&&++*attempts<100)return;
      timer->stop();sync_panels();
      if(auto* mode=findChild<QComboBox*>("motor.mode"))attributes_panel_->physics_attributes_scroll()->ensureWidgetVisible(mode);
      const bool ok=!editor_.frame.physics_pending()&&editor_.session.document()==baseline&&
          editor_.frame.physics_motors().size()==3&&editor_.frame.scene().items.size()>=3&&grab().save(output);
      qInfo("PHY-007 native menu/history/driven playback: %s",ok?"passed":"failed");QApplication::exit(ok?0:2);
    });timer->start(30);
  }
