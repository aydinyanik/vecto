#ifdef VECTO_LINKED_IMAGES
  void run_packing_smoke(const QString& output, const QString& image_path) {
    using namespace vecto::core;
    smoke_=true; qInfo("PACK-001: preparing image Field");
    QDir().mkpath(output);
    const auto log=[output](QString message) {
      QFile report(output+"/native-report.txt");
      if(report.open(QIODevice::WriteOnly|QIODevice::Append)) report.write((message+"\n").toUtf8());
    };
    log("Starting native Packing checks");
    (void)editor_.session.new_document(); document_path_.clear();
    workspace_.object_manager_height=270;workspace_.right_dock_collapsed=false;
    resize(1920,1080);move(0,0);show();raise();activateWindow();
    SetWindowPos(reinterpret_cast<HWND>(winId()),HWND_TOPMOST,0,0,0,0,
                 SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);
    const auto check=[](const ActionResult& result) {
      if(!result.ok) throw std::runtime_error(result.message);
    };
    const auto key=[](QWidget* widget,int code,Qt::KeyboardModifiers mods=Qt::NoModifier) {
      QKeyEvent down(QEvent::KeyPress,code,mods),up(QEvent::KeyRelease,code,mods);
      QApplication::sendEvent(widget,&down);QApplication::sendEvent(widget,&up);
      QApplication::processEvents();
    };
    const auto pointer=[](QWidget* widget,QEvent::Type type,QPointF p,
                          Qt::MouseButton button,Qt::MouseButtons held) {
      QMouseEvent event(type,p,QPointF(widget->mapToGlobal(p.toPoint())),button,held,Qt::NoModifier);
      QApplication::sendEvent(widget,&event);QApplication::processEvents();
    };
    try {
#include "packing_field_gesture_smoke.inc"
      ImageIntent request;request.locator=image_path.toStdString();
      auto prepared=ImageLinkJob::prepare(request,true,{});
      if(!prepared.pixels)throw std::runtime_error("Portrait image did not decode");
      prepared.intent.width=prepared.pixels->width;prepared.intent.height=prepared.pixels->height;
      check(editor_.images.place_images({prepared.intent},CreationMode::normal));
      log("Image placed at native size");
      const auto image=*editor_.session.selection().primary;
      editor_.images.publish_image(image_content_key(prepared.intent),prepared.pixels);
      check(editor_.properties.set_properties({{std::string(kTransformPositionX),480.0},
          {std::string(kTransformPositionY),360.0},{std::string(kTransformScaleX),.70},
          {std::string(kTransformScaleY),.70},{std::string(kNodeVisibility),Visibility::off}}));
      log("Image pixels published and image hidden");
      auto* create_field=findChild<QAction*>(QStringLiteral("CreateImageField"));
      if(!create_field)throw std::runtime_error("Image Field creation action missing");
      create_field->trigger();log("Image Field created");const auto field=*editor_.session.selection().primary;
      sync_panels();attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->object_attributes());QApplication::processEvents();
      auto* reference=attributes_panel_->field_object_controls()->findChild<QComboBox*>(QStringLiteral("field.image.reference"));
      if(!reference)throw std::runtime_error("Image reference control missing");
      reference->setFocus();key(reference,Qt::Key_End);
      if(editor_.session.document().find_field(field)->image_reference!=image)
        throw std::runtime_error("Keyboard image reference selection failed");
      log("Image reference keyboard check passed");
      auto* channel=attributes_panel_->field_object_controls()->findChild<QComboBox*>(QStringLiteral("field.image.channel"));
      if(!channel||channel->count()!=7)throw std::runtime_error("Image channels missing");
      channel->setFocus();key(channel,Qt::Key_Home);
      if(editor_.session.document().find_field(field)->image_channel!=ImageFieldChannel::red)
        throw std::runtime_error("Keyboard channel selection failed");
      log("Channel keyboard check passed");
      check(editor_.properties.set_properties({{std::string(kFieldImageChannel),std::string("luma")},
                                   {std::string(kFieldInvert),true}}));

      sync_panels();attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->field_remap_controls());QApplication::processEvents();
      auto* curve=attributes_panel_->field_remap_controls()->findChild<QWidget*>(QStringLiteral("SplineProfileCurve_remap"));
      if(!curve)throw std::runtime_error("Remapping curve control missing");
      const auto curve_history=editor_.session.undo_size();
      pointer(curve,QEvent::MouseButtonDblClick,QPointF(curve->width()/2.0,curve->height()/2.0),Qt::LeftButton,Qt::LeftButton);
      if(editor_.session.document().find_field(field)->remap.size()!=3 || editor_.session.undo_size()!=curve_history+1)
        throw std::runtime_error("Image remap insertion transaction failed");
      check(editor_.session.undo());sync_panels();attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->field_remap_controls());QApplication::processEvents();
      curve=attributes_panel_->field_remap_controls()->findChild<QWidget*>(QStringLiteral("SplineProfileCurve_remap"));
      const auto curve_before=editor_.session.document();
      const QPointF curve_start(curve->width()-12.0,12.0),curve_end=curve_start+QPointF(0,30);
      pointer(curve,QEvent::MouseButtonPress,curve_start,Qt::LeftButton,Qt::LeftButton);
      pointer(curve,QEvent::MouseMove,curve_end,Qt::NoButton,Qt::LeftButton);
      key(curve,Qt::Key_Escape);
      if(editor_.session.document()!=curve_before || editor_.session.transaction_active())
        throw std::runtime_error("Image curve Escape did not restore intent");
      qInfo("PACK-001: image controls and remap passed; creating sources");
      std::vector<Uuid> words;
      for(const auto* word:{"VECTO","DESIGN","TYPE","MOTION","FORM","CREATE","VECTOR","LIGHT","SPACE"}) {
        check(editor_.creation.create_text({480,360}));
        check(editor_.text.replace_text_selection(word));check(editor_.text.commit_text_edit());
        words.push_back(*editor_.session.selection().primary);
        check(editor_.properties.set_properties({{std::string(kTextFontFamily),std::string("Impact")},
            {std::string(kTextSize),54.0},{std::string(kBaseFillColor),Color{.11,.065,.15,1.0}}}));
      }
      check(editor_.session.set_selection(words));
      const auto history=editor_.session.undo_size();
      creation_actions_->create_packing_action()->trigger();const auto packing=*editor_.session.selection().primary;
      if(editor_.session.document().find_generate_modifier(packing)->kind!=GenerateModifierKind::packing ||
          editor_.session.undo_size()!=history+1)throw std::runtime_error("Packing menu did not wrap in one transaction");
      check(editor_.properties.set_properties({{"packing.width",650.0},{"packing.height",650.0},
          {"packing.count",300.0},{"packing.minimum_scale",.07},{"packing.maximum_scale",.8},
          {"packing.padding",.5},{"packing.rotation_min",-60.0},{"packing.rotation_max",60.0},
          {"packing.rotation_step",30.0},
          {std::string(kTransformPositionX),480.0},{std::string(kTransformPositionY),360.0}}));
      check(editor_.fields.set_field_assignments(packing,{{field,FieldBlendMode::multiply,1.0,{"packing.mask"}}}));
      qInfo("PACK-001: checking Packing controls");
      sync_panels();attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->object_attributes());QApplication::processEvents();
      if(attributes_panel_->generate_attributes()->findChild<QComboBox*>(QStringLiteral("Generate_packing.scale_field")) ||
         attributes_panel_->generate_attributes()->findChild<QComboBox*>(QStringLiteral("Generate_packing.mask_field")))
        throw std::runtime_error("Duplicate Packing Field reference controls");
#define VECTO_PACK_NUMBER(ID, MEMBER, LABEL, LOW, HIGH, DEFAULT, INTEGER) \
      {auto* widget=attributes_panel_->generate_attributes()->findChild<QDoubleSpinBox*>(QStringLiteral("Generate_packing." ID)); \
       if(!widget || !widget->property("scrubbableNumeric").toBool()) throw std::runtime_error("Packing numeric lacks scrub: " ID);}
#include "vecto/core/packing_properties.inc"
#undef VECTO_PACK_NUMBER
      auto* width=attributes_panel_->generate_attributes()->findChild<QDoubleSpinBox*>(QStringLiteral("Generate_packing.width"));
      auto* line=width->findChild<QLineEdit*>();
      if(!line)throw std::runtime_error("Packing scrub line missing");
      const auto baseline=editor_.session.document();const auto before=editor_.session.undo_size();
      const QPointF start(8,line->height()/2.0),end=start+QPointF(20,0);
      pointer(line,QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
      pointer(line,QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
      pointer(line,QEvent::MouseButtonRelease,end,Qt::LeftButton,Qt::NoButton);
      if(editor_.session.document()==baseline || editor_.session.undo_size()!=before+1)
        throw std::runtime_error("Packing scrub transaction failed");
      check(editor_.session.undo());sync_panels();
      width=attributes_panel_->generate_attributes()->findChild<QDoubleSpinBox*>(QStringLiteral("Generate_packing.width"));
      line=width->findChild<QLineEdit*>();
      pointer(line,QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
      pointer(line,QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
      key(line,Qt::Key_Escape);
      if(editor_.session.document()!=baseline || editor_.session.transaction_active())
        throw std::runtime_error("Packing Escape failed");
      check(editor_.session.save(std::filesystem::path((output+"/packing-portrait.vecto").toStdWString())));
      log("Native creation, image references/channels, remap insertion/undo/Escape and all numeric scrub checks passed");
      canvas_->enable_diagnostic_capture(true);
      canvas_->submit_scene();sync_panels();
      QTimer::singleShot(600,this,[this,output,field,packing,log] {
        settle_compositor_for_capture();
        const auto snapshot=image_smoke_capture();
        const bool captured=snapshot.save(output+"/packing-wide.png");
        const auto count=std::ranges::count_if(editor_.frame.scene().items,
            [&](const auto& item){return item.owner==packing;});
        log(QString("Packing capture %1x%2 saved=%3, population=%4, rendering stopped=%5")
            .arg(snapshot.width()).arg(snapshot.height()).arg(captured).arg(count).arg(canvas_->metrics().rendering_stopped));
        bool gpu_saved=false;
        if(auto frame=canvas_->consume_diagnostic_frame()) {
          QImage gpu(frame->bgra_pixels.data(),int(frame->width),int(frame->height),
                     int(frame->width*4),QImage::Format_ARGB32);
          gpu_saved=gpu.save(output+"/packing-gpu.png");
        }
        const bool controls_saved=attributes_panel_->generate_attributes()->grab().save(output+"/packing-controls.png");
        log(QString("Diagnostic GPU frame saved=%1; Qt Packing controls saved=%2").arg(gpu_saved).arg(controls_saved));
        const bool ok=gpu_saved && controls_saved && count>50;
        (void)editor_.session.set_selection(field);sync_panels();attributes_panel_->tabs()->setCurrentWidget(attributes_panel_->object_attributes());
        QTimer::singleShot(400,this,[this,output,ok,log] {
          settle_compositor_for_capture();
          const bool field_capture=image_smoke_capture().save(output+"/image-field-wide.png");
          const bool controls_saved=attributes_panel_->field_object_controls()->grab().save(output+"/image-field-controls.png");
          log(field_capture?"Native desktop capture available":"Native desktop capture unavailable; separate GPU and Qt diagnostic captures used");
          const bool passed=ok&&controls_saved&&
              !canvas_->metrics().rendering_stopped;
          qInfo("PACK-001 native menu, keyboard references/channels, all scrub controls, drag undo/Escape, save and Ganesh portrait: %s",passed?"passed":"failed");
          log(passed?"Native interactions and diagnostic render checks passed":"Diagnostic render checks failed");
          QApplication::exit(passed?0:2);
        });
      });
    } catch(const std::exception& error) {log(QString::fromUtf8(error.what()));qWarning("PACK-001 desktop: %s",error.what());QApplication::exit(2);}
  }
#endif
