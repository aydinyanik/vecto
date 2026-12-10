  void run_physics_force_smoke(const QString& output) {
    using namespace vecto::core;
    const auto baseline=editor_.session.document();
    if(baseline.physics.physics_forces().size()!=6||baseline.physics.rigid_bodies().size()!=12) {
      qWarning("PHY-008 smoke requires the six-force example");QApplication::exit(2);return;
    }
    const auto a=baseline.physics.rigid_bodies()[0].owner;
    (void)editor_.session.set_selection({a},a);
    auto* create=findChild<QAction*>("CreatePhysicsForce2");
    if(!create){QApplication::exit(2);return;}create->trigger();
    if(editor_.session.document().physics.physics_forces().size()!=7||!editor_.session.undo().ok||editor_.session.document()!=baseline) {
      qWarning("PHY-008 force menu/history failed");QApplication::exit(2);return;
    }
    const auto force=baseline.physics.physics_forces().back().id;
    (void)editor_.session.set_selection({force},force);(void)editor_.timeline.set_current_frame(60);
    sync_panels();attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->physics_attributes_scroll());canvas_->enable_diagnostic_capture(true);canvas_->submit_scene();
    auto* timer=new QTimer(this);auto attempts=std::make_shared<int>(0);
    connect(timer,&QTimer::timeout,this,[this,timer,attempts,output,baseline] {
      canvas_->submit_scene();++*attempts;
      if(*attempts<20||(editor_.frame.physics_pending()&&*attempts<100))return;
      timer->stop();sync_panels();
      if(auto* controls=findChild<QWidget*>("PhysicsForceControls")) {
        if(auto* w=controls->findChild<QDoubleSpinBox*>("NoiseW"))attributes_panel_->physics_attributes_scroll()->ensureWidgetVisible(w);
        (void)controls->grab().save(output+".controls.png");
      }
      bool gpu_saved=false;if(auto frame=canvas_->consume_diagnostic_frame()) {
        QImage gpu(frame->bgra_pixels.data(),int(frame->width),int(frame->height),int(frame->width*4),QImage::Format_ARGB32);
        gpu_saved=gpu.save(output+".gpu.png");
      }
      std::size_t forces{};for(const auto& d:editor_.frame.physics_definitions())forces+=d.forces.size();
      const bool ok=gpu_saved&&!canvas_->metrics().rendering_stopped&&!editor_.frame.physics_pending()&&editor_.session.document()==baseline&&forces==6&&
        editor_.frame.scene().items.size()>=12&&grab().save(output);
      qInfo("PHY-008 native menu/history/force playback: %s",ok?"passed":"failed");
      QFile report(output+".txt");if(report.open(QIODevice::WriteOnly))report.write(ok?"PASS: native menu, one undo, 6 compiled forces, 12 render items, frame 60, immutable intent, active Ganesh presentation and GPU capture\n":"FAIL\n");
      canvas_->enable_diagnostic_capture(false);
      if(!QApplication::arguments().contains("--keep-open"))QApplication::exit(ok?0:2);
    });timer->start(30);
  }
