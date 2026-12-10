#ifdef VECTO_LINKED_IMAGES
  QImage image_smoke_capture() {
    const auto hwnd=reinterpret_cast<HWND>(winId());RECT area{};POINT origin{};
    if(!GetClientRect(hwnd,&area)||!ClientToScreen(hwnd,&origin))return {};
    OffsetRect(&area,origin.x,origin.y);return capture_desktop_rect(area);
  }
  void run_image_smoke(const QString& output, const QString& source) {
    using namespace vecto::core;
    smoke_=true;
    QDir().mkpath(output);
    (void)editor_.session.new_document(); document_path_.clear();
    workspace_.object_manager_height=320;workspace_.right_dock_collapsed=false;
    resize(1920,1080); move(0,0); show(); raise(); activateWindow(); sync_panels();
    const auto smoke_hwnd=reinterpret_cast<HWND>(winId());
    ShowWindow(smoke_hwnd,SW_SHOW);
    SetWindowPos(smoke_hwnd,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);
    QTimer::singleShot(100,this,[source] {
      auto* dialog=QApplication::activeModalWidget();
      auto* field=dialog&&dialog->objectName()==QStringLiteral("FileBrowserDialog")
          ?dialog->findChild<QLineEdit*>("FileBrowserName"):nullptr;
      if (!field) {qWarning("Image placement file-name keyboard field unavailable");QApplication::exit(2);return;}
      field->setFocus();field->selectAll();
      QKeyEvent text(QEvent::KeyPress,0,Qt::NoModifier,source);
      QApplication::sendEvent(field,&text);
      QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
      QApplication::sendEvent(field,&enter);
    });
    auto* action=findChild<QAction*>("Place");
    if(!action||action->menu()){QApplication::exit(2);return;}
    for(auto* menu_action:findChild<QMenu*>("FileMenu")->actions())
      if(menu_action->text().startsWith("Update Image")||menu_action->text().startsWith("Relink Image")){QApplication::exit(2);return;}
    action->trigger();
    auto* timer=new QTimer(this);auto attempts=std::make_shared<int>(0);auto dropped=std::make_shared<bool>(false);
    connect(timer,&QTimer::timeout,this,[this,timer,attempts,dropped,output,source] {
      if(attributes_panel_->image_controls()->busy()&&++*attempts<200)return;
      if(!*dropped && editor_.session.document().raster.images().size()==1) {
        QMimeData mime;mime.setUrls({QUrl::fromLocalFile(source)});
        QDragEnterEvent enter(QPoint(300,300),Qt::CopyAction,&mime,Qt::LeftButton,Qt::ControlModifier);
        QApplication::sendEvent(this,&enter);
        QDropEvent drop(QPointF(300,300),Qt::CopyAction,&mime,Qt::LeftButton,Qt::ControlModifier);
        QApplication::sendEvent(this,&drop);
        if(!drop.isAccepted()){qWarning("Native image drop rejected");QApplication::exit(2);return;}
        *dropped=true;return;
      }
      timer->stop();
      if(editor_.session.document().raster.images().size()!=2){qWarning("Native image menu/drop placement failed");QApplication::exit(2);return;}
      const auto id=editor_.session.document().raster.images().front().id;
      bool passed=editor_.session.set_selection(id).ok;
      passed=editor_.properties.set_properties({{std::string(kTransformScaleX),6.0},{std::string(kTransformScaleY),6.0}}).ok&&passed;
      passed=editor_.hierarchy.set_object_compositing({id},.8,{}).ok&&passed;
      passed=editor_.effects.add_effect(id,EffectType::gaussian_blur).ok&&passed;
      passed=editor_.creation.create_rectangle(CreationMode::normal).ok&&passed;
      passed=editor_.properties.set_properties({{std::string(kTransformPositionX),650.0},{std::string(kTransformPositionY),460.0},
          {std::string(kPrimitiveWidth),180.0},{std::string(kPrimitiveHeight),120.0}}).ok&&passed;
      passed=editor_.session.set_selection(id).ok&&passed;(void)editor_.session.select_effect(std::nullopt);
      sync_panels();attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->object_attributes());canvas_->submit_scene();
      canvas_->update_overlays();
      auto snap=workspace_.snap_preferences;snap.enabled=false;canvas_->set_snap_preferences(snap);
      const auto baseline=editor_.session.document();const auto history=editor_.session.undo_size();
      const auto quad=canvas_->selection_overlay().selection_quad();
      const QPointF start=quad[0]*.7+quad[2]*.3, end=start+QPointF(70,35);
      const auto pointer=[this](QEvent::Type type,QPointF point,Qt::MouseButton button,Qt::MouseButtons held) {
        QMouseEvent event(type,point,canvas_->mapToGlobal(point.toPoint()),button,held,Qt::NoModifier);
        QApplication::sendEvent(canvas_,&event);QApplication::processEvents();
      };
      pointer(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
      pointer(QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
      pointer(QEvent::MouseButtonRelease,end,Qt::LeftButton,Qt::NoButton);
      passed=editor_.session.document().raster.find_image(id)->transform!=baseline.raster.find_image(id)->transform&&editor_.session.undo_size()==history+1&&passed;
      passed=editor_.session.undo().ok&&editor_.session.document()==baseline&&passed;
      sync_panels();canvas_->submit_scene();canvas_->update_overlays();
      pointer(QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
      pointer(QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
      passed=editor_.session.document()!=baseline&&passed;
      QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(canvas_,&escape);
      passed=editor_.session.document()==baseline&&!editor_.session.transaction_active()&&passed;
      if(!passed){qWarning("Native image Move tool/undo/Escape regression failed");QApplication::exit(2);return;}

      QTimer::singleShot(600,this,[this,output] {
        settle_compositor_for_capture();
        bool ok=image_smoke_capture().save(output+"/desktop-wide.png");
        ok=editor_.session.save(std::filesystem::path((output+"/linked-scene.vecto").toStdWString())).ok&&ok;
        workspace_.object_manager_height=200;resize(1280,900);apply_layout();canvas_->submit_scene();
        QTimer::singleShot(600,this,[this,output,ok] {
          settle_compositor_for_capture();
          const bool passed=ok&&image_smoke_capture().save(output+"/desktop-narrow.png")&&
              canvas_->metrics().image_uploads>0&&!canvas_->metrics().rendering_stopped;
          qInfo("IMAGE-001 native flat menu/keyboard placement, canvas Move/undo/Escape, transform/opacity/blur, save and wide/narrow composition: %s",passed?"passed":"failed");
          QApplication::exit(passed?0:2);
        });
      });
    });timer->start(30);
  }
#endif
