  // Names why the --physics-demo fixture is not the expected document: the demo
  // loader only shows its open error in the status bar, so retry the open here
  // and print the codec's message with the loaded record counts.
  void report_physics_fixture_mismatch(const char* smoke, std::size_t bodies, std::size_t constraints) {
    const auto& document = editor_.session.document();
    qWarning("%s fixture detail: rigid_bodies=%zu (expected %zu) constraints=%zu (expected %zu)",
             smoke, document.physics.rigid_bodies().size(), bodies,
             document.physics.physics_constraints().size(), constraints);
    const auto arguments = QApplication::arguments();
    const auto demo = arguments.indexOf(QStringLiteral("--physics-demo"));
    if (demo < 0 || demo + 1 >= arguments.size()) {
      qWarning("%s fixture detail: no --physics-demo argument", smoke);
      return;
    }
    const auto path = arguments[demo + 1];
    const auto reopened = editor_.session.open(std::filesystem::path(path.toStdWString()));
    qWarning("%s fixture detail: open(%s) ok=%d message=%s", smoke, qPrintable(path),
             reopened.ok ? 1 : 0, reopened.message.c_str());
  }

  void run_physics_guide_smoke(const QString& output) {
    using namespace vecto::core;
    const auto baseline=editor_.session.document();
    if(baseline.physics.rigid_bodies().size()!=5||baseline.physics.physics_constraints().size()!=5) {
      qWarning("PHY-006 native smoke requires the five-example fixture");
      report_physics_fixture_mismatch("PHY-006", 5, 5);
      QApplication::exit(2);
      return;
    }
    const auto a=baseline.physics.rigid_bodies()[0].owner,b=baseline.physics.rigid_bodies()[1].owner;
    bool passed=true;
    for(auto kind:{ConstraintKind::distance,ConstraintKind::spring,ConstraintKind::tether,ConstraintKind::slider,ConstraintKind::weld}) {
      passed=editor_.session.set_selection({a,b},a).ok&&passed;
      auto* action=findChild<QAction*>("CreatePhysics"+QString::fromUtf8(constraint_name(kind).data()));
      if(!action){passed=false;break;}
      // The Physics menus refresh enabled actions on aboutToShow, as a user opening them would.
      if(auto* menu=qobject_cast<QMenu*>(action->parent()))emit menu->aboutToShow();
      if(!action->isEnabled())qWarning("PHY-006 action %s is disabled",qPrintable(action->objectName()));
      action->trigger();
      const auto& constraints=editor_.session.document().physics.physics_constraints();
      const auto created=constraints.size();
      const bool kind_ok=created==6&&constraints.back().settings.kind==kind;
      const bool undone=created==6&&editor_.session.undo().ok;
      const bool restored=editor_.session.document()==baseline;
      if(!kind_ok||!undone||!restored)
        qWarning("PHY-006 %s: constraints=%zu (expected 6) kind=%d undo=%d restored=%d",
                 qPrintable(QString::fromUtf8(constraint_name(kind).data(),
                                              qsizetype(constraint_name(kind).size()))), created, kind_ok ? 1 : 0, undone ? 1 : 0, restored ? 1 : 0);
      passed=kind_ok&&undone&&restored&&passed;
    }
    if(!passed){qWarning("PHY-006 menu creation/history failed");QApplication::exit(2);return;}
    const auto spring=std::ranges::find_if(baseline.physics.physics_constraints(),[](const auto& c){return c.settings.kind==ConstraintKind::spring;});
    (void)editor_.session.set_selection({spring->id},spring->id);(void)editor_.timeline.set_current_frame(120);
    sync_panels();attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->physics_attributes_scroll());canvas_->submit_scene();
    auto* timer=new QTimer(this);auto attempts=std::make_shared<int>(0);
    connect(timer,&QTimer::timeout,this,[this,timer,attempts,output,baseline] {
      canvas_->submit_scene();
      if(editor_.frame.physics_pending()&&++*attempts<100)return;
      timer->stop();sync_panels();
      const bool ok=!editor_.frame.physics_pending()&&editor_.session.document()==baseline&&
          editor_.frame.scene().items.size()>=5&&grab().save(output);
      qInfo("PHY-006 native menu/history/fixture playback: %s",ok?"passed":"failed");
      QApplication::exit(ok?0:2);
    });timer->start(30);
  }
