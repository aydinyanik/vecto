void OutputPanel::setup_queue(QWidget* parent, QVBoxLayout* rows) {
  auto& s=*state_;
  s.queue_summary=new QLabel(parent); s.queue_summary->setObjectName("OutputQueueSummary");
  s.queue_summary->setWordWrap(true); rows->addWidget(s.queue_summary);
  s.queue_notice=new QLabel(parent); s.queue_notice->setObjectName("OutputQueueNotice");
  s.queue_notice->setWordWrap(true); rows->addWidget(s.queue_notice);
  s.queue_list=new QListWidget(parent); s.queue_list->setObjectName("OutputWaitingJobs");
  s.queue_list->setAccessibleName(QStringLiteral("Waiting output jobs in render order"));
  s.queue_list->setFixedHeight(112);
  rows->addWidget(s.queue_list);
  auto* actions=new QHBoxLayout;
  s.pause_queue=new QPushButton(QStringLiteral("Pause Queue"),parent);
  s.remove_waiting=new QPushButton(QStringLiteral("Remove"),parent);
  s.clear_waiting=new QPushButton(QStringLiteral("Clear"),parent);
  s.remove_waiting->setToolTip(QStringLiteral("Remove the selected waiting job"));
  s.clear_waiting->setToolTip(QStringLiteral("Clear all waiting jobs"));
  s.pause_queue->setObjectName("PauseOutputQueue");
  s.remove_waiting->setObjectName("RemoveWaitingOutput"); s.clear_waiting->setObjectName("ClearWaitingOutputs");
  for(auto* button:{s.pause_queue,s.remove_waiting,s.clear_waiting}) {
    button->setAutoDefault(false); actions->addWidget(button);
  }
  rows->addLayout(actions);
  connect(s.pause_queue,&QPushButton::clicked,this,[this]{
    auto& state=*state_;
    if(state.retained && !state.busy) return;
    state.queue_paused=!state.queue_paused; refresh_queue(); dispatch_queue();
  });
  connect(s.remove_waiting,&QPushButton::clicked,this,[this]{
    auto& state=*state_; const auto row=state.queue_list->currentRow();
    if(row>=0 && static_cast<std::size_t>(row)<state.waiting.size())
      state.waiting.erase(state.waiting.begin()+row);
    state.queue_notice->clear(); refresh_queue();
  });
  connect(s.clear_waiting,&QPushButton::clicked,this,[this]{
    state_->waiting.clear(); state_->queue_notice->clear(); refresh_queue();
  });
  connect(s.queue_list,&QListWidget::currentRowChanged,this,[this](int row){
    state_->remove_waiting->setEnabled(row>=0); refresh_job_details();
  });
  setup_job_details(parent,rows);
}
void OutputPanel::refresh_queue() {
  auto& s=*state_; if(!s.queue_list || !s.batch) return;
  const auto selected=s.queue_list->currentItem()?s.queue_list->currentItem()->data(Qt::UserRole).toString():QString{};
  // No rebuild during progress polling: retain focus, scrolling and keyboard row.
  const QSignalBlocker block(s.queue_list);
  while(s.queue_list->count()>static_cast<int>(s.waiting.size()))
    delete s.queue_list->takeItem(s.queue_list->count()-1);
  for(std::size_t i=0;i<s.waiting.size();++i) {
    const auto& job=*s.waiting[i]; const auto& snapshot=job.files.front().snapshot;
    const auto id=QString::fromStdString(job.id.text());
    auto* item=i<static_cast<std::size_t>(s.queue_list->count())?s.queue_list->item(static_cast<int>(i)):
        new QListWidgetItem(s.queue_list);
    const auto text=QStringLiteral("%1 · %2 %7 · revision %3 · frame %4 · %5\n%6")
        .arg(id.right(8)).arg(job.files.size()).arg(snapshot.source_revision).arg(snapshot.frame)
        .arg(QString::fromUtf8(application::output_collision_name(job.collision).data()))
        .arg(QString::fromStdWString(job.files.front().destination.parent_path().wstring()))
        .arg(job.sequence?QStringLiteral("frames"):QStringLiteral("artboards"));
    if(item->text()!=text) item->setText(text);
    item->setData(Qt::UserRole,id); item->setToolTip(id);
    if(id==selected) s.queue_list->setCurrentItem(item);
  }
  const bool blocked=s.retained && !s.busy;
  const auto phase=blocked?QStringLiteral("Resolve retained retry job"):
      s.queue_paused?QStringLiteral("Paused between batches"):
      s.busy?QStringLiteral("Running"):QStringLiteral("Ready");
  s.queue_summary->setText(QStringLiteral("Queue · %1 · %2 / 4 waiting%3")
      .arg(phase).arg(s.waiting.size())
      .arg(s.active?QStringLiteral(" · active %1").arg(QString::fromStdString(s.active->id.text())):QString{}));
  s.pause_queue->setText(s.queue_paused?QStringLiteral("Resume Queue"):QStringLiteral("Pause Queue"));
  s.pause_queue->setEnabled(!blocked);
  s.pause_queue->setToolTip(blocked?QStringLiteral("Retry or discard the retained job before resuming"):
      QStringLiteral("Pause dispatch after the active batch; Cancel stops the active batch"));
  s.remove_waiting->setEnabled(s.queue_list->currentRow()>=0 && !s.waiting.empty());
  s.clear_waiting->setEnabled(!s.waiting.empty());
  s.batch->setEnabled(s.waiting.size()<4 && !s.submitting && s.editor.session.document_open() &&
      !s.editor.session.transaction_active() && !s.editor.session.text_edit());
  refresh_job_details();
  refresh_request();
}
QWidget* OutputPanel::setup_queue_button() {
  auto& s=*state_;
  auto* control=new QFrame(this); control->setObjectName("OutputQueueControl");
  control->setSizePolicy(QSizePolicy::Minimum,QSizePolicy::Fixed);
  auto* row=new QHBoxLayout(control); row->setContentsMargins(0,0,0,0); row->setSpacing(0);
  s.batch=new QPushButton(control); s.batch->setObjectName("SubmitOutputBatch"); s.batch->setAutoDefault(false);
  s.batch->setSizePolicy(QSizePolicy::Minimum,QSizePolicy::Expanding); row->addWidget(s.batch);
  connect(s.batch,&QPushButton::clicked,this,[this]{submit_output(true);});
  s.queue_mode_button=new QToolButton(control); s.queue_mode_button->setObjectName("OutputQueueMode");
  s.queue_mode_button->setProperty("lucideMenuButton",true);
  s.queue_mode_button->setIcon(ui_icon(u"chevron-down",{14,14},"#D9DBD4",devicePixelRatioF()));
  s.queue_mode_button->setIconSize({14,14}); s.queue_mode_button->setFixedWidth(28);
  s.queue_mode_button->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Expanding);
  s.queue_mode_button->setPopupMode(QToolButton::InstantPopup);
  s.queue_mode_button->setAccessibleName(QStringLiteral("Add to Queue scopes"));
  s.queue_mode_button->setToolTip(QStringLiteral("Choose artboards and render settings to add to the queue"));
  auto* menu=new QMenu(s.queue_mode_button); menu->setObjectName("OutputQueueModes");
  menu->setAccessibleName(QStringLiteral("Queue artboards and render settings"));
  auto* scopes=new QWidget(menu); scopes->setObjectName("OutputQueueScopePanel");
  auto* columns=new QHBoxLayout(scopes); columns->setContentsMargins(10,10,10,10); columns->setSpacing(16);
  const auto add_column=[&](const QString& title,const char* name,const QStringList& labels,
                            const char* const* names,QActionGroup*& group) {
    auto* column=new QWidget(scopes); column->setObjectName(name); column->setAccessibleName(title);
    auto* choices=new QVBoxLayout(column); choices->setContentsMargins(0,0,0,0); choices->setSpacing(3);
    auto* heading=new QLabel(title,column); heading->setProperty("queueScopeHeader",true); choices->addWidget(heading);
    group=new QActionGroup(menu); group->setExclusive(true);
    for(int i=0;i<labels.size();++i) {
      auto* action=new QAction(labels[i],group); action->setObjectName(names[i]); action->setCheckable(true);
      action->setData(i); group->addAction(action);
      auto* choice=new QToolButton(column); choice->setObjectName(action->objectName()+QStringLiteral("Choice"));
      choice->setProperty("queueScopeChoice",true); choice->setDefaultAction(action);
      choice->setToolButtonStyle(Qt::ToolButtonTextOnly); choice->setFocusPolicy(Qt::StrongFocus);
      choice->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed); choices->addWidget(choice);
    }
    columns->addWidget(column);
  };
  const char* artboard_names[]{"QueueCurrentArtboard","QueueCheckedArtboards","QueueAllArtboards"};
  add_column(QStringLiteral("Artboards"),"QueueArtboardScope",
      {QStringLiteral("Current artboard"),QStringLiteral("Checked artboards"),QStringLiteral("All artboards")},artboard_names,s.artboard_modes);
  const char* setting_names[]{"QueueSelectedSettings","QueueCheckedSettings","QueueAllSettings"};
  add_column(QStringLiteral("Render Settings"),"QueueRenderSettingScope",
      {QStringLiteral("Selected / active setting"),QStringLiteral("Checked settings"),QStringLiteral("All settings")},setting_names,s.queue_modes);
  auto* widget_action=new QWidgetAction(menu); widget_action->setDefaultWidget(scopes); menu->addAction(widget_action);
  connect(s.artboard_modes,&QActionGroup::triggered,this,[this](QAction* action){set_queue_scope(action->data().toInt(),state_->setting_scope);});
  connect(s.queue_modes,&QActionGroup::triggered,this,[this](QAction* action){set_queue_scope(state_->artboard_scope,action->data().toInt());});
  s.queue_mode_button->setMenu(menu); row->addWidget(s.queue_mode_button);
  s.batch->setText(QStringLiteral("Add to Queue · Checked / Selected")); s.batch->setMinimumWidth(s.batch->sizeHint().width());
  set_queue_scope(0,0);
  return control;
}
void OutputPanel::set_queue_scope(int artboards,int settings) {
  auto& s=*state_; if(artboards<0 || artboards>2 || settings<0 || settings>2 || !s.artboard_modes || !s.queue_modes) return;
  s.artboard_scope=artboards; s.setting_scope=settings;
  s.artboard_modes->actions()[artboards]->setChecked(true); s.queue_modes->actions()[settings]->setChecked(true);
  const QString board_labels[]{QStringLiteral("Current"),QStringLiteral("Checked"),QStringLiteral("All")};
  const QString setting_labels[]{QStringLiteral("Selected"),QStringLiteral("Checked"),QStringLiteral("All")};
  s.batch->setText(QStringLiteral("Add to Queue · %1 / %2").arg(board_labels[artboards],setting_labels[settings]));
  s.batch->setToolTip(QStringLiteral("Artboards: %1\nRender Settings: %2\nCapture these targets. Render starts waiting jobs.")
      .arg(s.artboard_modes->checkedAction()->text(),s.queue_modes->checkedAction()->text()));
  refresh_request();
}
void OutputPanel::enqueue_output(std::shared_ptr<application::OutputBatch> job) {
  auto& s=*state_;
  if(s.waiting.size()>=4) throw std::runtime_error("Output queue has four waiting jobs");
  application::OutputQueueBudget budget;
  QSet<QString> paths;
  const auto account=[&](const application::OutputBatch& batch,bool admission=false){
    budget.add(batch);
    QSet<QString> own_paths;
    for(const auto& file:batch.files) {
      const auto path=QString::fromStdWString(file.destination.lexically_normal().generic_wstring()).toCaseFolded();
      if(admission && own_paths.contains(path)) throw std::runtime_error("Duplicate output filenames within the submitted batch");
      if(admission && paths.contains(path) && batch.collision==application::OutputCollision::stop)
        throw std::runtime_error("An output destination is already reserved; choose Rename, Skip Existing or a different folder");
      own_paths.insert(path); paths.insert(path);
    }
  };
  if(s.active) account(*s.active);
  if(s.retained && s.retained!=s.active) account(*s.retained);
  for(const auto& queued:s.waiting) account(*queued);
  account(*job,true);
  s.waiting.push_back(std::move(job));
  s.queue_notice->setText(QStringLiteral("Captured batch %1 queued")
      .arg(QString::fromStdString(s.waiting.back()->id.text())));
  s.status->setText(s.queue_notice->text());
  refresh_queue();
  // submit() owns a modal/submission guard; the timer dispatches after it unwinds.
  dispatch_queue();
}
void OutputPanel::enqueue_handoff(std::shared_ptr<application::OutputBatch> job) {
  job->session = state_->editor.session.document_session_generation();
  state_->queue_paused = false;
  enqueue_output(std::move(job));
}
void OutputPanel::dispatch_queue() {
  auto& s=*state_;
  if(s.busy || s.submitting || s.queue_paused || s.retained || s.waiting.empty()) return;
  auto job=s.waiting.front(); s.waiting.pop_front();
  start_output(std::move(job),false);
}
