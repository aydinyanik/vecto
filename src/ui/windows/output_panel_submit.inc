void OutputPanel::submit_output(bool queue_only) {
  auto& s=*state_; if(s.submitting || (s.busy && !queue_only)) return;
  if(!queue_only && !s.waiting.empty()) {
    if(s.retained) { s.status->setText(QStringLiteral("Retry or discard the retained job first")); return; }
    s.queue_paused=false; dispatch_queue(); return;
  }
  const QScopedValueRollback submitting(s.submitting,true);
  try {
    if(s.waiting.size()>=4) throw std::runtime_error("Output queue has four waiting jobs");
    const auto session=s.editor.session.document_session_generation();
    if(s.path_invalid) throw std::runtime_error("Fix the output path before rendering");
    if(QString::fromStdString(s.request.directory).trimmed().isEmpty()) choose_output_folder();
    if(QString::fromStdString(s.request.directory).trimmed().isEmpty()) return;
    if(session!=s.editor.session.document_session_generation()) throw std::runtime_error("Document changed — review settings before rendering");
    const auto targets=output_targets();
    if(targets.empty() || targets.size()>32) throw std::runtime_error("Choose 1–32 artboard / render setting targets");
    auto job=std::make_shared<application::OutputBatch>();
    job->tracked=true; job->session=session;
    for(const auto& target:targets) (void)application::output_frame_count(output_range(target));
    application::OutputQueueBudget budget;
    if(s.active) budget.add(*s.active);
    if(s.retained && s.retained!=s.active) budget.add(*s.retained);
    for(const auto& queued:s.waiting) budget.add(*queued);
    for(const auto& target:targets) {
      const auto folder=std::filesystem::path(QString::fromStdString(target.request.directory).toStdWString());
      if(!std::filesystem::is_directory(folder)) throw std::runtime_error("Choose and save an existing output folder for "+target.board.name+" / "+target.name);
      // Simulations replay on the output worker instead of refusing the capture.
      auto capture=application::capture_replay_output(s.editor,target.board.id,target.setting,core::artboard_render_values(target.board)); budget.add(capture);
      attach_playback_output_frames(s.editor,capture);
      // One render per Material channel (procedural-materials.md 11); an ordinary artboard renders once.
      auto channels=application::output_channels(s.editor.session.document(),target.board.id,target.request);
      const bool several=channels.size()>1;
      if(channels.empty()) channels.emplace_back();
      for(const auto& channel:channels) {
        auto captured=capture;
        if(!channel.name.empty()) application::set_output_channel(captured,channel);
        const auto prefix=folder/request_basename(target.board,target.name,QString::fromStdString(target.request.filename),
            channel.name,several);
        const auto collision=static_cast<application::OutputCollision>(target.request.collision);
        const auto first_file=job->files.size();
        if(target.request.otio_sidecar) application::validate_otio_sidecar(captured.preset,
            target.request.frames!=core::RenderFrameMode::current,output_range(target));
        if(target.request.frames!=core::RenderFrameMode::current || core::video_output_format(captured.preset.format)) {
          job->sequence=true;
          auto sequence=application::make_output_sequence(std::move(captured),output_range(target),prefix);
          for(auto& file:sequence.files) { file.collision=collision; job->files.push_back(std::move(file)); }
        } else {
          auto filename=prefix; filename+=std::string(".")+std::string(core::output_extension(captured.preset));
          job->files.push_back({std::move(captured),std::move(filename),false});
          job->files.back().collision=collision;
        }
        if(target.request.otio_sidecar) application::add_output_sidecar(*job,first_file,prefix);
      }
    }
    std::vector<std::filesystem::path> destinations;
    for(const auto& file:job->files) destinations.push_back(file.destination);
    application::validate_output_destinations(destinations);
    if(!confirm_sequence_overwrite(*job)) return;
    // Add captures without starting an idle queue. Render consumes waiting jobs
    // rather than capturing the same request a second time.
    enqueue_output(std::move(job));
    if(queue_only && !s.busy) s.queue_paused=true;
    if(!queue_only) s.queue_paused=false;
    refresh_queue();
  } catch(const std::exception& error) {
    s.status->setText(QString::fromUtf8(error.what())); s.queue_notice->setText(QString::fromUtf8(error.what()));
  }
}
bool OutputPanel::confirm_sequence_overwrite(const application::OutputBatch& job) {
  auto& s=*state_;
  if(s.editor.session.document().overwrite_sequences_without_asking()) return true;
  // Single images and single-file sequences (video, sprite sheets) overwrite without asking.
  std::size_t existing{};
  for(const auto& file:job.files)
    if(file.collision==application::OutputCollision::overwrite && file.sequence_source &&
        !core::single_file_sequence(file.snapshot.preset) && std::filesystem::exists(file.destination)) ++existing;
  if(!existing) return true;
  ProductDialog dialog(this,QStringLiteral("Overwrite image sequence?"),
      QStringLiteral("%1 frame file(s) of this image sequence already exist and will be replaced.").arg(existing),
      DialogTone::warning);
  dialog.setObjectName(QStringLiteral("OutputOverwriteConfirmation"));
  auto* again=new QCheckBox(QStringLiteral("Don't ask again for this project"),&dialog);
  again->setObjectName(QStringLiteral("OutputOverwriteDontAsk"));
  bind_attribute_help(again,QStringLiteral("OutputOverwriteDontAsk"));
  dialog.add_body(again);
  auto* overwrite=dialog.add_button(QStringLiteral("Overwrite"),QDialog::Accepted,ProductDialog::ButtonRole::destructive);
  overwrite->setObjectName(QStringLiteral("OutputOverwriteConfirm"));
  dialog.set_default_button(dialog.add_cancel_button());
  if(dialog.exec()!=QDialog::Accepted) {
    s.status->setText(QStringLiteral("Render cancelled — existing frames kept"));
    return false;
  }
  if(again->isChecked()) {
    const auto result=s.editor.artboards.set_overwrite_sequences_without_asking(true);
    if(!result.ok) s.status->setText(QString::fromStdString(result.message));
    else if(s.changed) s.changed();
  }
  return true;
}
void OutputPanel::submit_preview() {
  auto& s = *state_; if (s.busy || s.submitting) return;
  const QScopedValueRollback submitting(s.submitting,true);
  summarize();
  try {
    if(!s.waiting.empty()) throw std::runtime_error("Render or clear waiting jobs before a draft preview");
    if(!s.editor.session.document_open()) throw std::runtime_error("Open a document before rendering");
    if(s.retained) {
      if(!confirm_action(this,QStringLiteral("Replace captured batch?"),
          QStringLiteral("Starting new output releases the previous retry snapshot. Completed files stay on disk."),
          QStringLiteral("Replace"))) return;
      s.retained.reset(); s.retry->hide(); s.discard->hide();
    }
    auto snapshot = application::capture_replay_output(s.editor,s.target,s.setting,s.render_values());
      const auto& board=*snapshot.document.find_artboard(snapshot.artboard);
      const double scale=std::min({snapshot.size.scale,512./board.width,320./board.height});
      const auto width=static_cast<std::uint32_t>(std::ceil(board.width*scale));
      const auto height=static_cast<std::uint32_t>(std::ceil(board.height*scale));
      snapshot.size={width,height,static_cast<std::size_t>(width)*height*16,scale};
    auto job=std::make_shared<application::OutputBatch>();
    job->session=s.editor.session.document_session_generation();
    job->files.push_back({std::move(snapshot),{},false});
    start_output(std::move(job),true);
  } catch (const std::exception& e) {
    s.status->setText(QString::fromUtf8(e.what()));
  }
}
