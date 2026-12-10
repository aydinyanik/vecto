// Configuration-owned requests and batch membership; editing/scopes remain UI state.
namespace {
std::filesystem::path request_basename(const core::ArtboardIntent& board,const std::string& setting_name,const QString& pattern,
    const std::string& channel={},bool several_channels=false) {
  return desktop::output_filename_stem(board.name,setting_name,pattern.toStdString(),channel,several_channels);
}
}
void OutputPanel::setup_request(QVBoxLayout* frame_rows,QVBoxLayout* destination_rows,QVBoxLayout* path_rows) {
  auto& s=*state_; auto* parent=frame_rows->parentWidget();
  auto* range=new QHBoxLayout;
  s.range_mode=new QComboBox(parent); s.range_mode->setObjectName("OutputRangeMode");
  s.range_mode->setAccessibleName(QStringLiteral("Output frame range"));
  s.range_mode->addItems({QStringLiteral("Current Frame"),QStringLiteral("Timeline Range"),QStringLiteral("Custom Range")});
  bind_combo_default(s.range_mode,0); range->addWidget(s.range_mode);
  s.range_fps=new QLabel(parent); s.range_fps->setObjectName("OutputFrameRate"); range->addWidget(s.range_fps);
  frame_rows->addLayout(range);
  auto* fields=new QHBoxLayout;
  const auto field=[&](const char* name,const QString& label,double initial,double minimum) {
    auto* value=new ScrubbableDoubleSpinBox(parent); value->setObjectName(name);
    value->setFieldLabel(label); value->setAccessibleName(QStringLiteral("Output %1 frame").arg(label));
    value->setRange(minimum,1000000000);
    value->setDecimals(0); value->QDoubleSpinBox::setDecimals(0);
    value->setSingleStep(1); value->setScrubStep(1); value->setScrubModifierSteps(1,10);
    value->setDefaultValue(initial); value->setValue(initial); fields->addWidget(value); return value;
  };
  s.range_start=field("OutputSequenceStart",QStringLiteral("Start"),0,-1000000000);
  s.range_end=field("OutputSequenceEnd",QStringLiteral("End"),299,-1000000000);
  s.range_step=field("OutputSequenceStep",QStringLiteral("Step"),1,1); frame_rows->addLayout(fields);
  s.range_summary=new QLabel(parent); s.range_summary->setObjectName("OutputSequenceSummary");
  s.range_summary->setWordWrap(true); frame_rows->addWidget(s.range_summary);
  for(auto* value:{s.range_start,s.range_end,s.range_step}) {
    connect(value,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this]{request_changed();});
    connect(value,&QDoubleSpinBox::editingFinished,this,[this]{apply_settings();});
    value->setEditingCanceledCallback([this]{set_request(state_->request_baseline); summarize();});
  }
  connect(s.range_mode,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int mode){
    auto request=state_->request; request.frames=static_cast<core::RenderFrameMode>(mode); set_request(request); apply_settings();
  });
  auto* path_row=new QHBoxLayout; path_row->setSpacing(8);
  path_row->addWidget(new QLabel(QStringLiteral("Save to"),this));
  s.output_path=new QLineEdit(this); s.output_path->setObjectName("OutputPath");
  s.output_path->setAccessibleName(QStringLiteral("Output path"));
  s.output_path->setPlaceholderText(QStringLiteral("Folder/{artboard}-{setting}.png"));
  bind_attribute_help(s.output_path,QStringLiteral("OutputPath"));
  path_row->addWidget(s.output_path,1);
  s.output_extension=new QComboBox(this); s.output_extension->setObjectName("OutputExtension");
  s.output_extension->setAccessibleName(QStringLiteral("Output file extension"));
  for(const auto extension:desktop::kOutputExtensions)
    s.output_extension->addItem(QStringLiteral(".")+QString::fromLatin1(extension.data(),static_cast<qsizetype>(extension.size())));
  bind_attribute_help(s.output_extension,QStringLiteral("OutputExtension"));
  path_row->addWidget(s.output_extension);
  auto* browse=new QPushButton(QStringLiteral("Browse…"),this); browse->setObjectName("BrowseOutputFolder");
  browse->setAccessibleName(QStringLiteral("Choose output folder")); browse->setAutoDefault(false);
  bind_attribute_help(browse,QStringLiteral("BrowseOutputFolder"));
  path_row->addWidget(browse); path_rows->addLayout(path_row);
  connect(browse,&QPushButton::clicked,this,&OutputPanel::choose_output_folder);
  connect(s.output_path,&QLineEdit::textChanged,this,[this](const QString& text){edit_output_path(text);});
  connect(s.output_path,&QLineEdit::editingFinished,this,[this]{
    apply_settings();
    if(!state_->path_invalid) refresh_output_path(true);
  });
  connect(s.output_extension,&QComboBox::activated,this,[this](int row){
    choose_output_extension(state_->output_extension->itemText(row).mid(1));
  });
  auto* destination=new QGridLayout; destination->setHorizontalSpacing(12); destination->setVerticalSpacing(12);
  destination->setColumnStretch(1,1);
  destination_rows->addLayout(destination);
  // Material artboards render one file per chosen channel (procedural-materials.md 11).
  s.channels_label=new QLabel(QStringLiteral("Channels"),parent); destination->addWidget(s.channels_label,0,0);
  s.channels=new OutputChannelPicker(parent); destination->addWidget(s.channels,0,1);
  s.channels->changed=[this](std::vector<std::string> chosen) {
    state_->request.channels=std::move(chosen); summarize(); apply_settings();
  };
  s.collision=new QComboBox(parent); s.collision->setObjectName("OutputCollision");
  s.collision->setAccessibleName(QStringLiteral("Existing output files"));
  // Overwrite (the default) comes first; item data holds the saved policy.
  s.collision->addItem(QStringLiteral("Existing files: Overwrite"),static_cast<int>(core::RenderCollision::overwrite));
  s.collision->addItem(QStringLiteral("Existing files: Stop"),static_cast<int>(core::RenderCollision::stop));
  s.collision->addItem(QStringLiteral("Existing files: Rename"),static_cast<int>(core::RenderCollision::rename));
  s.collision->addItem(QStringLiteral("Existing files: Skip (unverified)"),static_cast<int>(core::RenderCollision::skip));
  bind_combo_default(s.collision,0); bind_attribute_help(s.collision,QStringLiteral("OutputCollision"));
  destination_rows->addWidget(s.collision);
  connect(s.collision,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{request_changed(); apply_settings();});
  s.otio_sidecar=new QCheckBox(QStringLiteral("Write OTIO sidecar (OpenRV)"),parent);
  s.otio_sidecar->setObjectName("OutputOtioSidecar");
  s.otio_sidecar->setAccessibleName(QStringLiteral("Write OpenTimelineIO sidecar for OpenRV"));
  s.otio_sidecar->setToolTip(application::otio_sidecars_available()?
      QStringLiteral("One .otio per verified PNG/OpenEXR or AV1 MP4 shot (8-bit, 10-bit or 12-bit; 4:2:0, 4:2:2 or 4:4:4). Use Timeline/Custom Range. Images require nonnegative frames and Step 1; movies play at scene FPS / Step. Negative movie Start must be divisible by Step. Skipped or irregular collision-renamed images cannot produce a sidecar. Qualified with OpenRV 3.0.0 on Linux."):
      QStringLiteral("Unavailable: provision the pinned native OpenTimelineIO SDK and rebuild."));
  destination_rows->addWidget(s.otio_sidecar);
  connect(s.otio_sidecar,&QCheckBox::toggled,this,[this]{request_changed(); apply_settings();});
}
void OutputPanel::set_request(const core::RenderRequestSettings& request) {
  auto& s=*state_; s.request=request;
  const QSignalBlocker mode(s.range_mode),start(s.range_start),end(s.range_end),step(s.range_step),
      collision(s.collision),otio(s.otio_sidecar);
  s.range_mode->setCurrentIndex(static_cast<int>(request.frames)); s.range_start->setValue(request.start);
  s.range_end->setValue(request.end); s.range_step->setValue(request.step);
  s.collision->setCurrentIndex(std::max(0,s.collision->findData(static_cast<int>(request.collision))));
  s.otio_sidecar->setChecked(request.otio_sidecar);
  s.otio_sidecar->setEnabled(request.otio_sidecar || application::otio_sidecars_available());
  refresh_output_path(true);
  refresh_channels();
}
namespace {
void mark_invalid(QWidget* field,bool invalid) {
  if(field->property("invalidEntry").toBool()==invalid) return;
  field->setProperty("invalidEntry",invalid);
  field->style()->unpolish(field); field->style()->polish(field);
}
}
void OutputPanel::refresh_output_path(bool force) {
  auto& s=*state_; if(!s.output_path || !s.output_extension) return;
  const auto extension=QStringLiteral(".")+QString::fromStdString(std::string(core::output_extension(s.draft)));
  {
    // An FFmpeg container is offered after the built-in extensions while it is selected.
    // Summaries repeat while the panel is open: change items only when the extension differs.
    const QSignalBlocker block(s.output_extension);
    const auto built_in=static_cast<int>(desktop::kOutputExtensions.size());
    if(s.output_extension->count()>built_in && s.output_extension->itemText(built_in)!=extension)
      s.output_extension->removeItem(built_in);
    if(s.output_extension->findText(extension)<0) s.output_extension->addItem(extension);
    const auto row=s.output_extension->findText(extension);
    if(s.output_extension->currentIndex()!=row) s.output_extension->setCurrentIndex(row);
  }
  if(!force && (s.path_invalid || s.output_path->hasFocus())) return;
  s.path_invalid=false;
  mark_invalid(s.output_path,false); mark_invalid(s.output_extension,false);
  const auto text=QString::fromStdString(desktop::join_output_path(s.request.directory,s.request.filename,
      core::output_extension(s.draft)));
  if(s.output_path->text()==text) return;
  const QSignalBlocker block(s.output_path);
  s.output_path->setText(text);
}
void OutputPanel::edit_output_path(const QString& text) {
  auto& s=*state_;
  const auto parts=desktop::split_output_path(text.toStdString());
  // Without a typed extension the current format stays.
  const auto preset=parts.extension.empty()?std::optional(s.draft):
      desktop::preset_for_output_extension(s.draft,parts.extension);
  const auto filename_error=desktop::output_filename_error(parts.filename);
  s.path_invalid=!preset || !filename_error.empty();
  mark_invalid(s.output_extension,!preset);
  mark_invalid(s.output_path,s.path_invalid);
  if(s.path_invalid) {
    s.status->setText(preset?QString::fromStdString(filename_error):
        QStringLiteral("No output format writes .%1 files; choose an extension from the list")
            .arg(QString::fromStdString(parts.extension)));
    return;
  }
  s.request.directory=parts.directory; s.request.filename=parts.filename;
  if(!(*preset==s.draft)) set_draft(*preset);
  summarize();
}
void OutputPanel::choose_output_extension(const QString& extension) {
  auto& s=*state_;
  const auto preset=desktop::preset_for_output_extension(s.draft,extension.toStdString());
  if(!preset) return;
  if(!(*preset==s.draft)) set_draft(*preset);
  apply_settings();
  if(!s.path_invalid) refresh_output_path(true);
}
void OutputPanel::refresh_channels() {
  auto& s=*state_; if(!s.channels) return;
  const auto channels=s.editor.session.document_open()?
      application::artboard_output_channels(s.editor.session.document(),s.target):std::vector<application::OutputChannel>{};
  s.channels->set_channels(channels,s.request.channels);
  s.channels->setVisible(!channels.empty()); s.channels_label->setVisible(!channels.empty());
}
void OutputPanel::request_changed() {
  auto& s=*state_; if(!s.otio_sidecar || !s.collision) return;
  if(s.request.frames==core::RenderFrameMode::custom) {
    s.request.start=static_cast<std::int64_t>(s.range_start->value()); s.request.end=static_cast<std::int64_t>(s.range_end->value());
  }
  s.request.step=static_cast<std::int64_t>(s.range_step->value());
  s.request.collision=static_cast<core::RenderCollision>(s.collision->currentData().toInt());
  s.request.otio_sidecar=s.otio_sidecar->isChecked();
  summarize();
}
std::vector<OutputPanel::Target> OutputPanel::output_targets() const {
  const auto& s=*state_;
  std::vector<Target> result;
  for(const auto& board:s.editor.session.document().artboards()) {
    if(s.artboard_scope==0 && board.id!=s.editor.session.active_artboard_id()) continue;
    if(s.artboard_scope==1 && !board.batch_selected) continue;
    for(const auto& entry:board.render_settings) {
      const bool selected=board.id==s.target && entry.id==s.setting;
      if(s.setting_scope==0 && !(board.id==s.target?selected:!entry.inactive)) continue;
      if(s.setting_scope==1 && !entry.batch_selected) continue;
      Target target{board,entry.id,entry.name,selected?s.request:entry.request};
      core::set_artboard_render_values(target.board,selected?s.render_values():core::render_setting_values(board,entry));
      result.push_back(std::move(target));
    }
  }
  return result;
}
application::OutputFrameRange OutputPanel::output_range(const Target& target) const {
  const auto& s=*state_;
  if(target.request.frames==core::RenderFrameMode::current) {
    const auto frame=static_cast<std::int32_t>(s.editor.timeline.current_frame()); return {frame,frame,1};
  }
  const auto step=static_cast<std::int32_t>(target.request.step);
  if(target.request.frames==core::RenderFrameMode::timeline) {
    const auto& timeline=target.board.timeline; return {timeline.playback_start,timeline.playback_end,step};
  }
  return {static_cast<std::int32_t>(target.request.start),static_cast<std::int32_t>(target.request.end),step};
}
void OutputPanel::refresh_request() {
  auto& s=*state_; if(!s.render || !s.output_path || !s.range_summary) return;
  refresh_output_path(false);
  refresh_channels();
  bool valid{};
  try {
    if(!s.editor.session.document_open()) throw std::runtime_error("Open a document before rendering");
    const auto targets=output_targets();
    if(targets.empty() || targets.size()>32) throw std::runtime_error("Choose 1–32 artboard / render setting targets");
    const bool custom=s.range_mode->currentIndex()==2, sequence=s.range_mode->currentIndex()!=0;
    s.range_start->setEnabled(custom); s.range_end->setEnabled(custom); s.range_step->setEnabled(sequence);
    const auto active=s.editor.session.active_artboard_id();
    if(!custom) {
      Target edited{*s.editor.session.document().find_artboard(active),s.setting,{},s.request}; core::set_artboard_render_values(edited.board,s.render_values());
      const auto range=output_range(edited); const QSignalBlocker a(s.range_start),b(s.range_end);
      s.range_start->setValue(range.start); s.range_end->setValue(range.end);
    }
    s.range_fps->setText(QStringLiteral("%1 fps · setting timeline").arg(s.values.timeline.fps,0,'g',10));
    unsigned count{};
    QStringList warnings;
    for(const auto& target:targets) {
      if(!core::valid_render_values(core::artboard_render_values(target.board)) || !core::valid_render_request(target.request))
        throw std::runtime_error("Enter valid artboard and output settings");
      application::validate_output_preset(target.board.output_preset,core::artboard_background(target.board));
      if(const auto warning=application::output_background_warning(target.board.output_preset,core::artboard_background(target.board),
          s.editor.session.transparency_background());!warning.empty())
        warnings<<QStringLiteral("Warning · %1 / %2: %3").arg(QString::fromStdString(target.board.name),QString::fromStdString(target.name),QString::fromStdString(warning));
      if(const auto error=s.ffmpeg->error(target.board.output_preset);!error.empty()) throw std::runtime_error(error);
      if(target.request.otio_sidecar) application::validate_otio_sidecar(target.board.output_preset,
          target.request.frames!=core::RenderFrameMode::current,output_range(target));
      const auto size=application::resolve_output_size(s.editor.session.document(),target.board,target.board.output_preset);
      if(target.board.output_preset.format==core::OutputFormat::av1)
        application::validate_av1_output(size.width,size.height,target.board.timeline.fps/output_range(target).step,target.board.output_preset.av1);
      // One file per Material channel and frame (procedural-materials.md 11).
      const auto channels=application::output_channels(s.editor.session.document(),target.board.id,target.request);
      count+=application::output_frame_count(output_range(target))*static_cast<unsigned>(std::max<std::size_t>(channels.size(),1));
      (void)request_basename(target.board,target.name,QString::fromStdString(target.request.filename));
    }
    // Export reuses valid FX Baker frames; Compact ones are lossy (docs/features/fx-baker.md).
    if(bool compact{}; (void)application::valid_fx_bakes(s.editor.session.document(),&compact), compact)
      warnings<<QStringLiteral("Uses FX Baker (Compact): baked frames are reused as lossy OpenEXR DWAA frames.");
    const auto first_range=output_range(targets.front());
    const auto last=std::int64_t(first_range.start)+std::int64_t(application::output_frame_count(first_range)-1)*first_range.step;
    s.range_summary->setText(QStringLiteral("%1 frames · %2 setting target(s) · first %3 / last %4\nEach target uses its own artboard dimensions, format, timeline and destination.")
        .arg(count).arg(targets.size()).arg(first_range.start).arg(last)+(warnings.isEmpty()?QString{}:QStringLiteral("\n")+warnings.join(QStringLiteral("\n"))));
    const auto& first=targets.front(); const bool first_sequence=first.request.frames!=core::RenderFrameMode::current && !core::single_file_sequence(first.board.output_preset);
    const auto first_channels=application::output_channels(s.editor.session.document(),first.board.id,first.request);
    const auto prefix=request_basename(first.board,first.name,QString::fromStdString(first.request.filename),
        first_channels.empty()?std::string{}:first_channels.front().name,first_channels.size()>1);
    auto name=first_sequence?application::output_frame_filename(prefix,first_range.start,first.board.output_preset.format):prefix;
    if(!first_sequence) name+=std::string(".")+std::string(core::output_extension(first.board.output_preset));
    s.destination_info->setText(QStringLiteral("Preview · %1\nVideo combines the sampled range into one file; images retain their frame numbers.")
        .arg(QString::fromStdWString(name.wstring())));
    valid=true;
  } catch(const std::exception& error) { s.range_summary->setText(QString::fromUtf8(error.what())); }
  const bool ready=s.editor.session.document_open() && !s.editor.session.transaction_active() && !s.editor.session.text_edit();
  s.render->setEnabled(!s.busy && !s.retained && ready && (valid || !s.waiting.empty()));
  s.batch->setEnabled(ready && valid && !s.submitting && s.waiting.size()<4);
  refresh_preset_selection();
}
void OutputPanel::choose_output_folder() {
  auto& s=*state_;
  const QString folder=run_file_browser(this,{.mode=FileBrowserMode::folder,.title=QStringLiteral("Choose output folder"),
      .current_path=QString::fromStdString(s.request.directory)});
  if(!folder.isEmpty()) {
    // The chosen folder keeps the filename pattern and extension.
    s.request.directory=QDir::fromNativeSeparators(folder).toStdString();
    apply_settings();
    if(!s.path_invalid) refresh_output_path(true);
  }
}
#include "output_panel_submit.inc"
