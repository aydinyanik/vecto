  void run_material_fx_smoke(const QString& output) {
    using namespace vecto::core;
    QDir().mkpath(output); QStringList failures;
    const auto check=[&](bool ok,const char* text){if(!ok)failures.push_back(QString::fromUtf8(text));return ok;};
    const auto finish=[&]{QFile result(output+"/native-result.txt"); if(result.open(QIODevice::WriteOnly))
      result.write(failures.isEmpty()?QByteArray("pass\n"):failures.join(u'\n').toUtf8()); QApplication::exit(failures.isEmpty()?0:2);};
    if (!check(editor_.session.new_document().ok && editor_.creation.create_rectangle().ok,"material fixture")) {finish();return;}
    const auto owner=*editor_.session.selection().primary;
    const AppearanceEntrySelection fill{{AppearanceOwnerKind::base,owner},editor_.session.document().appearance.appearance_of(owner)->base_entries.front().id};
    if (!check(editor_.appearance.set_fill_material_type({fill},FillMaterialType::linear_gradient).ok,"gradient material")) {finish();return;}
    const auto stop=editor_.session.document().appearance.appearance_entries(fill.target)->front().material.stops.front().id;
    check(editor_.timeline.set_auto_key(true).ok && editor_.appearance.set_gradient_stop_color(fill,stop,Color{255,0,0,255}).ok &&
        editor_.appearance.move_gradient_stop(fill,stop,.1).ok,"gradient first keys");
    if (!check(editor_.effects.add_effect(owner,EffectType::drop_shadow).ok,"shadow fixture")) {finish();return;}
    const auto effect=*editor_.session.selected_effect();
    check(editor_.effects.set_effect_properties({effect},{.blur_radius=0.0,.shadow_offset=Point{0,0},.shadow_color=Color{255,0,0,255}}).ok &&
        editor_.timeline.set_current_frame(20).ok && editor_.appearance.set_gradient_stop_color(fill,stop,Color{0,0,255,255}).ok &&
        editor_.appearance.move_gradient_stop(fill,stop,.8).ok &&
        editor_.effects.set_effect_properties({effect},{.blur_radius=24.0,.shadow_offset=Point{45,35},.shadow_color=Color{0,0,255,255}}).ok,
        "gradient and shadow endpoint edits");
    const auto authored=editor_.session.document();
    check(editor_.timeline.set_current_frame(10).ok && editor_.session.document()==authored,"scrub never bakes sampled paint");
    workspace_.animation_mode=true; workspace_.timeline_expanded=false;
    workspace_.right_dock_width=510; workspace_.object_manager_height=150;
    resize(1280,720); sync_panels();
    for (int i=0;i<attributes_panel_->tabs()->count();++i) if(attributes_panel_->tabs()->tabText(i)==QStringLiteral("Appearance")) attributes_panel_->tabs()->setCurrentIndex(i);
    attributes_panel_->appearance_attributes()->refresh(); canvas_->submit_scene(); canvas_->frame_selected();
    canvas_->set_zoom_scale(canvas_->zoom_scale()*.65);
    raise(); activateWindow(); const auto native=reinterpret_cast<HWND>(winId());
    SetForegroundWindow(native); settle_compositor_for_capture();
    QToolButton* key{};
    for (auto* candidate : attributes_panel_->appearance_attributes()->findChildren<QToolButton*>("animationKeyButton"))
      if(candidate->accessibleName()==QStringLiteral("Keyframe Effect blur radius")) key=candidate;
    if (!check(GetForegroundWindow()==native && key && key->isVisible(),"foreground preview and visible FX key")) {finish();return;}
    const auto local=key->mapTo(this,key->rect().center()); POINT origin{}; ClientToScreen(native,&origin);
    check(send_real_mouse_move({origin.x+qRound(local.x()*devicePixelRatioF()),origin.y+qRound(local.y()*devicePixelRatioF())}),"native FX key pointer move");
    drain_native_input();
    if(!check(QApplication::widgetAt(QCursor::pos())==key,"pointer hits FX key")){finish();return;}
    check(send_real_mouse_button(true),"native FX key press"); drain_native_input();
    check(send_real_mouse_button(false),"native FX key release"); drain_native_input();
    const auto* track=editor_.session.document().find_base_animation_track(effect.definition,effect_animation_property(effect.effect,"blur_radius"));
    check(track && track->keys.size()==3,"native FX key inserts current-frame key");
    const auto color=animation_base_value(editor_.session.displayed_document(),owner,gradient_stop_animation_property(fill.entry,stop,"color"));
    check(color && animation_oklch(std::get<Color>(*color)).chroma>.25,"displayed gradient retains chromatic midpoint");
    settle_compositor_for_capture();
    check(externally_composed_native_widget(*this).save(output+"/native-gradient-shadow.png"),"composed Skia capture");
    QFile fixture(output+"/gradient-shadow-keyed.vecto");
    if(check(fixture.open(QIODevice::WriteOnly),"keyed fixture file")) fixture.write(QByteArray::fromStdString(DocumentCodec::encode(editor_.session.document())));
    finish();
  }
