void OutputPanel::setup_artboard_settings(QVBoxLayout* rows,QVBoxLayout* timeline_rows,QVBoxLayout* color_rows) {
  auto& s=*state_; auto* parent=rows->parentWidget();
  s.size_preset=new QComboBox(parent); s.size_preset->setObjectName("RenderArtboardPreset");
  s.size_preset->setAccessibleName(QStringLiteral("Render setting artboard size preset"));
  s.size_preset->addItem(QStringLiteral("Custom size"));
  for(const auto& preset:all_artboard_presets()) s.size_preset->addItem(preset.category+QStringLiteral(" · ")+preset.name,preset.id);
  s.size_preset->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  s.size_preset->setMinimumContentsLength(12);
  s.artboard_fields=new ArtboardSettingsFields([this](const core::ArtboardIntent& board) {
    state_->values.width=board.width; state_->values.height=board.height; state_->values.settings=board.settings;
    const QSignalBlocker block(state_->size_preset); state_->size_preset->setCurrentIndex(0); apply_settings();
  },true,parent,ArtboardSettingsFields::Presentation::render_settings);
  rows->addWidget(s.artboard_fields);
  s.artboard_fields->addSizePreset(s.size_preset);
  color_rows->addWidget(s.artboard_fields->colorSection());
  connect(s.size_preset,qOverload<int>(&QComboBox::activated),this,[this](int index) {
    if(index<=0) return;
    const auto presets=all_artboard_presets();
    const auto chosen=std::ranges::find(presets,state_->size_preset->itemData(index).toString(),&ArtboardPreset::id);
    const auto* source=state_->editor.session.document().find_artboard(state_->target);
    if(chosen==presets.end() || !source) return;
    auto board=*source; core::set_artboard_render_values(board,state_->render_values());
    apply_artboard_preset(board,*chosen,true); state_->values=core::artboard_render_values(board);
    refresh_artboard_settings(); apply_settings();
  });
  s.background_mode=new QComboBox(parent); s.background_mode->setObjectName("RenderArtboardBackgroundMode");
  s.background_mode->setAccessibleName(QStringLiteral("Render setting artboard background"));
  s.background_mode->addItems({QStringLiteral("Color background"),QStringLiteral("Transparent")});
  bind_combo_default(s.background_mode,0);
  s.artboard_fields->addBackgroundRow(QStringLiteral("Type"),s.background_mode);
  s.background_color=new CompactAppearanceColorControl(QStringLiteral("RenderArtboardBackground"),false,{
      [this]{state_->color_before=state_->values.background; return !state_->busy;},
      [this](core::Color color){state_->values.background=color; state_->background_color->setColor(color); summarize();},
      [this]{apply_settings();},[this]{state_->values.background=state_->color_before; state_->background_color->setColor(state_->color_before); summarize();},{}},
      parent,core::Color{255,255,255,255});
  s.background_color->setObjectName("RenderArtboardBackgroundColor");
  s.artboard_fields->addBackgroundRow(QStringLiteral("Color"),s.background_color);
  connect(s.background_mode,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int index) {
    state_->values.transparent_background=index==1; state_->background_color->setEnabled(index==0); apply_settings();
  });
  auto* timeline=new QGridLayout;
  const auto field=[&](const char* id,const char* label,double low,double high,double initial,int row,int column,int decimals) {
    auto* value=new ScrubbableDoubleSpinBox(parent); value->setObjectName(id); value->setFieldLabel(QString::fromLatin1(label));
    value->setAccessibleName(QStringLiteral("Render setting timeline %1").arg(QString::fromLatin1(label)));
    value->setRange(low,high); value->setDecimals(decimals); value->QDoubleSpinBox::setDecimals(decimals);
    value->setSingleStep(1); value->setScrubStep(1); value->setDefaultValue(initial); value->setValue(initial);
    timeline->addWidget(value,row,column); return value;
  };
  s.timeline_start=field("RenderTimelineStart","Start",-1e9,1e9,0,0,0,0);
  s.timeline_end=field("RenderTimelineEnd","End",-1e9,1e9,299,0,1,0);
  s.timeline_fps=field("RenderTimelineFps","FPS",0.001,1000,30,1,0,3);
  s.timeline_shutter=field("RenderTimelineShutter","Shutter",0,360,180,1,1,1);
  timeline_rows->addLayout(timeline);
  for(auto* value:{s.timeline_start,s.timeline_end,s.timeline_fps,s.timeline_shutter}) {
    connect(value,&QDoubleSpinBox::editingFinished,this,[this] {
      auto& state=*state_;
      state.values.timeline={state.timeline_fps->value(),static_cast<std::int32_t>(state.timeline_start->value()),
          static_cast<std::int32_t>(state.timeline_end->value()),state.timeline_shutter->value()};
      apply_settings();
    });
    value->setEditingCanceledCallback([this]{refresh_artboard_settings();});
  }
}
void OutputPanel::refresh_artboard_settings() {
  auto& s=*state_; const auto* source=s.editor.session.document().find_artboard(s.target); if(!source) return;
  auto board=*source; core::set_artboard_render_values(board,s.render_values()); s.artboard_fields->refresh(board);
  const QSignalBlocker preset(s.size_preset),background(s.background_mode),start(s.timeline_start),end(s.timeline_end),fps(s.timeline_fps),shutter(s.timeline_shutter);
  s.size_preset->setCurrentIndex(0);
  for(const auto& entry:all_artboard_presets())
    if(entry.width==board.width && entry.height==board.height && preset_settings_match(entry.settings,board.settings)) {
      s.size_preset->setCurrentIndex(s.size_preset->findData(entry.id)); break;
    }
  s.background_mode->setCurrentIndex(board.transparent_background?1:0); s.background_color->setColor(board.background);
  s.background_color->setEnabled(!board.transparent_background);
  s.timeline_start->setValue(board.timeline.playback_start); s.timeline_end->setValue(board.timeline.playback_end);
  s.timeline_fps->setValue(board.timeline.fps); s.timeline_shutter->setValue(board.timeline.shutter_angle);
}
