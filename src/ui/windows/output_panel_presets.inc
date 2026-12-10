void OutputPanel::setup_presets() {
  auto& s=*state_; s.named_presets=load_output_presets(); rebuild_presets();
  connect(s.preset_choice,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int index){if(index>0) use_preset(index-1);});
  connect(s.save_preset,&QPushButton::clicked,this,&OutputPanel::save_preset_as);
  connect(s.manage_preset,&QPushButton::clicked,this,&OutputPanel::manage_presets);
}
void OutputPanel::rebuild_presets() {
  auto& s=*state_; const QSignalBlocker choice(s.preset_choice);
  s.preset_choice->clear(); s.preset_choice->addItem(QStringLiteral("Custom settings"));
  for(const auto& entry:s.named_presets) {
    s.preset_choice->addItem(entry.name);
  }
  refresh_preset_selection();
}
void OutputPanel::refresh_preset_selection() {
  auto& s=*state_; if(s.named_presets.empty() || !s.range_mode) return;
  int selected=-1;
  for(std::size_t i=0;i<s.named_presets.size();++i) {
    const auto& entry=s.named_presets[i]; const auto mode=s.range_mode->currentIndex();
    if(entry.output!=s.preset() || entry.range_mode!=mode || entry.collision!=s.collision->currentData().toInt() || entry.filename!=QString::fromStdString(s.request.filename)) continue;
    if(mode!=0 && entry.range.step!=static_cast<std::int32_t>(s.range_step->value())) continue;
    if(mode==2 && (entry.range.start!=static_cast<std::int32_t>(s.range_start->value()) || entry.range.end!=static_cast<std::int32_t>(s.range_end->value()))) continue;
    selected=static_cast<int>(i); break;
  }
  const QSignalBlocker choice(s.preset_choice);
  s.preset_choice->setCurrentIndex(selected+1); s.preset_choice->setEnabled(!s.busy);
  s.save_preset->setEnabled(!s.busy && s.named_presets.size()<64);
  s.manage_preset->setEnabled(!s.busy);
}
void OutputPanel::use_preset(int index) {
  auto& s=*state_; if(s.busy || index<0 || static_cast<std::size_t>(index)>=s.named_presets.size()) return;
  const auto entry=s.named_presets[static_cast<std::size_t>(index)];
  set_draft(entry.output); auto request=s.request;
  request.frames=static_cast<core::RenderFrameMode>(entry.range_mode); request.start=entry.range.start;
  request.end=entry.range.end; request.step=entry.range.step; request.collision=static_cast<core::RenderCollision>(entry.collision);
  request.filename=entry.filename.toStdString(); set_request(request);
  apply_settings(); s.status->setText(QStringLiteral("Applied preset “%1”").arg(entry.name));
}
void OutputPanel::save_preset_as() {
  auto& s=*state_; if(s.busy || s.named_presets.size()>=64) return;
  NamedOutputPreset entry;
  entry.output=s.preset(); entry.range_mode=s.range_mode->currentIndex();
  entry.range={static_cast<std::int32_t>(s.range_start->value()),static_cast<std::int32_t>(s.range_end->value()),static_cast<std::int32_t>(s.range_step->value())};
  entry.collision=s.collision->currentData().toInt(); entry.filename=QString::fromStdString(s.request.filename);
  const auto entered=prompt_text(this,QStringLiteral("Save Render Preset"),QStringLiteral("Preset name"),
      QStringLiteral("My render preset"),QStringLiteral("Save"));
  if(!entered) return;
  entry.name=entered->trimmed();
  if(entry.name.isEmpty() || entry.name.size()>80 || entry.range.end<entry.range.start || !core::valid_output_preset(entry.output)) {
    s.status->setText(QStringLiteral("Use a name of 1–80 characters and valid output settings")); return;
  }
  if(std::ranges::any_of(s.named_presets,[&](const auto& saved){return saved.name.compare(entry.name,Qt::CaseInsensitive)==0;})) {
    s.status->setText(QStringLiteral("A preset already has that name")); return;
  }
  auto entries=s.named_presets; entries.push_back(entry);
  if(!save_output_presets(entries)) { s.status->setText(QStringLiteral("Unable to save render presets to application settings")); return; }
  s.named_presets=std::move(entries); rebuild_presets(); s.status->setText(QStringLiteral("Saved preset “%1”").arg(entry.name));
}
void OutputPanel::manage_presets() {
  auto& s=*state_; if(s.busy) return;
  QMenu menu(this); menu.setObjectName("ManageOutputPresetMenu");
  for(std::size_t i=0;i<s.named_presets.size();++i) {
    const auto& entry=s.named_presets[i]; auto* group=menu.addMenu(entry.name);
    group->setEnabled(!entry.builtin);
    auto* rename=group->addAction(QStringLiteral("Rename…")); auto* remove=group->addAction(QStringLiteral("Delete"));
    connect(rename,&QAction::triggered,this,[this,i] {
      auto& state=*state_;
      const auto name=prompt_text(this,QStringLiteral("Rename Render Preset"),QStringLiteral("Preset name"),
          state.named_presets[i].name,QStringLiteral("Rename")).value_or(QString{}).trimmed();
      if(name.isEmpty() || name.size()>80) return;
      for(std::size_t j=0;j<state.named_presets.size();++j) if(j!=i && state.named_presets[j].name.compare(name,Qt::CaseInsensitive)==0) {
        state.status->setText(QStringLiteral("A preset already has that name")); return;
      }
      auto entries=state.named_presets; entries[i].name=name;
      if(save_output_presets(entries)) { state.named_presets=std::move(entries); rebuild_presets(); }
      else state.status->setText(QStringLiteral("Unable to save render presets"));
    });
    connect(remove,&QAction::triggered,this,[this,i] {
      auto entries=state_->named_presets; entries.erase(entries.begin()+static_cast<std::ptrdiff_t>(i));
      if(save_output_presets(entries)) { state_->named_presets=std::move(entries); rebuild_presets(); }
      else state_->status->setText(QStringLiteral("Unable to save render presets"));
    });
  }
  menu.exec(s.manage_preset->mapToGlobal(QPoint(0,s.manage_preset->height())));
}
