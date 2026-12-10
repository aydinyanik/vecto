void OutputPanel::setup_job_details(QWidget* parent,QVBoxLayout* rows) {
  auto& s=*state_;
  auto* inspect=new QHBoxLayout;
  s.waiting_details=new QPushButton(QStringLiteral("Waiting Details…"),parent);
  s.current_details=new QPushButton(QStringLiteral("Current Details…"),parent);
  s.waiting_details->setObjectName("WaitingOutputDetails"); s.current_details->setObjectName("CurrentOutputDetails");
  for(auto* button:{s.waiting_details,s.current_details}) { button->setAutoDefault(false); inspect->addWidget(button); }
  rows->addLayout(inspect);
  auto* history=new QHBoxLayout;
  s.recent_results=new QComboBox(parent); s.recent_results->setObjectName("RecentOutputJobs");
  s.recent_results->setAccessibleName(QStringLiteral("Recent output job attempts"));
  s.recent_results->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  s.recent_results->setMinimumContentsLength(8); history->addWidget(s.recent_results,1);
  s.open_output_folder=new QPushButton(parent); s.open_output_folder->setObjectName("OpenOutputFolder");
  set_icon_button(s.open_output_folder,u"folder-open",QStringLiteral("Open Output Folder"));
  s.open_output_folder->setAutoDefault(false); s.open_output_folder->hide(); history->addWidget(s.open_output_folder);
  s.open_output_pdf=new QPushButton(QStringLiteral("Open PDF"),parent); s.open_output_pdf->setObjectName("OpenOutputPdf");
  s.open_output_pdf->setToolTip(QStringLiteral("Open the exported PDF in your PDF reader to inspect the actual file"));
  s.open_output_pdf->setAutoDefault(false); s.open_output_pdf->hide(); history->addWidget(s.open_output_pdf);
  s.result_details=new QPushButton(QStringLiteral("Result Details…"),parent);
  s.clear_results=new QPushButton(QStringLiteral("Clear Results"),parent);
  s.result_details->setObjectName("RecentOutputDetails"); s.clear_results->setObjectName("ClearOutputResults");
  for(auto* button:{s.result_details,s.clear_results}) { button->setAutoDefault(false); history->addWidget(button); }
  rows->addLayout(history);
  s.clear_results->setToolTip(QStringLiteral("Clear the last eight metadata-only results; output files and active/retry jobs are untouched"));
  connect(s.waiting_details,&QPushButton::clicked,this,[this]{
    const auto row=state_->queue_list->currentRow();
    if(row>=0 && static_cast<std::size_t>(row)<state_->waiting.size())
      view_job(state_->waiting[static_cast<std::size_t>(row)]->summary("Waiting"));
  });
  connect(s.current_details,&QPushButton::clicked,this,[this]{
    if(state_->current_progress) view_job(*state_->current_progress);
    else if(state_->retained && !state_->busy) view_job(state_->retained->summary("Awaiting retry"));
  });
  connect(s.result_details,&QPushButton::clicked,this,[this]{
    const auto index=state_->recent_results->currentIndex();
    if(index>=0 && static_cast<std::size_t>(index)<state_->recent_jobs.size())
      view_job(state_->recent_jobs[static_cast<std::size_t>(index)]);
  });
  connect(s.recent_results,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{refresh_job_details();});
  connect(s.open_output_folder,&QPushButton::clicked,this,[this]{
    const auto folders=state_->recent_results->currentData().toStringList();
    for(const auto& folder:folders) if(!QDesktopServices::openUrl(QUrl::fromLocalFile(folder)))
      state_->queue_notice->setText(QStringLiteral("Could not open output folder: %1").arg(folder));
  });
  connect(s.open_output_pdf,&QPushButton::clicked,this,[this]{
    const auto files=state_->recent_results->currentData(Qt::UserRole+1).toStringList();
    for(const auto& file:files) if(!QDesktopServices::openUrl(QUrl::fromLocalFile(file)))
      state_->queue_notice->setText(QStringLiteral("Could not open the PDF: %1").arg(file));
  });
  connect(s.clear_results,&QPushButton::clicked,this,[this]{
    auto& state=*state_; state.recent_jobs.clear(); state.recent_results->clear();
    if(!state.busy) {
      state.current_progress.reset();
      if(state.details) state.details->reject();
    }
    refresh_job_details();
  });
}
void OutputPanel::refresh_job_details() {
  auto& s=*state_; if(!s.recent_results) return;
  s.waiting_details->setEnabled(s.queue_list->currentRow()>=0 && !s.waiting.empty());
  s.current_details->setEnabled(s.current_progress.has_value() || (s.retained && !s.busy));
  s.current_details->setText(s.busy?QStringLiteral("Current Details…"):QStringLiteral("Last Details…"));
  const bool available=!s.recent_jobs.empty();
  s.recent_results->setEnabled(available); s.result_details->setEnabled(available); s.clear_results->setEnabled(available);
  const auto folders=s.recent_results->currentData().toStringList();
  s.open_output_folder->setVisible(!folders.isEmpty());
  s.open_output_pdf->setVisible(!s.recent_results->currentData(Qt::UserRole+1).toStringList().isEmpty());
  s.open_output_folder->setToolTip(QStringLiteral("Open Output Folder\n")+folders.join(u'\n'));
}
void OutputPanel::view_job(const application::OutputJobSummary& summary) {
  auto& s=*state_;
  if(!s.details) s.details=new OutputJobDetails(this);
  s.details->set_summary(summary); s.details->show(); s.details->raise(); s.details->activateWindow();
}
void OutputPanel::remember_job(application::OutputJobSummary summary) {
  auto& s=*state_; s.recent_jobs.push_front(std::move(summary));
  while(s.recent_jobs.size()>8) s.recent_jobs.pop_back();
  const QSignalBlocker block(s.recent_results); s.recent_results->clear();
  for(const auto& job:s.recent_jobs) {
    QStringList folders,pdfs;
    for(const auto& file:job.files) if(file.state=="Completed" && !file.destination.empty()) {
      const auto path=QString::fromStdWString(file.destination.wstring());
      const auto folder=QFileInfo(path).absolutePath();
      if(!folders.contains(folder)) folders.push_back(folder);
      if(path.endsWith(QStringLiteral(".pdf"),Qt::CaseInsensitive) && !pdfs.contains(path)) pdfs.push_back(path);
    }
    s.recent_results->addItem(QStringLiteral("%1 · %2 · %3 files")
        .arg(QString::fromStdString(job.job.text()).right(8),QString::fromStdString(job.state)).arg(job.files.size()),folders);
    s.recent_results->setItemData(s.recent_results->count()-1,pdfs,Qt::UserRole+1);
  }
  s.recent_results->setCurrentIndex(0); refresh_job_details();
}
