namespace {
constexpr int kRenderSettingActiveRole = Qt::UserRole + 1;
QIcon render_setting_marker(bool active);

class RenderSettingsTree final : public QTreeWidget {
 public:
  using QTreeWidget::QTreeWidget;
  void scrollTo(const QModelIndex& index,ScrollHint hint=EnsureVisible) override {
    // Row navigation stays vertical when a long setting name is elided.
    QTreeWidget::scrollTo(index.siblingAtColumn(0),hint);
  }
 protected:
  void changeEvent(QEvent* event) override {
    QTreeWidget::changeEvent(event);
    if(event->type()!=QEvent::PaletteChange) return;
    const QSignalBlocker block(this);
    for(int i=0;i<topLevelItemCount();++i) {
      auto* item=topLevelItem(i);
      item->setIcon(0,render_setting_marker(item->data(0,kRenderSettingActiveRole).toBool()));
    }
  }
  void drawRow(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index) const override {
    if(const auto* item=itemFromIndex(index); item && item->isSelected()) {
      painter->save(); painter->setRenderHint(QPainter::Antialiasing);
      painter->setPen(QPen(theme_color(QColor("#E48A3A")),1)); painter->setBrush(theme_color(QColor("#493729")));
      const qreal radius = ui_corner_radius(4, this);
      painter->drawRoundedRect(QRectF(1,option.rect.top()+1,viewport()->width()-2,option.rect.height()-2),radius,radius);
      painter->restore();
    }
    QTreeWidget::drawRow(painter,option,index);
  }
};
QIcon render_setting_marker(bool active) {
  QPixmap pixels(16,16); pixels.fill(Qt::transparent);
  QPainter painter(&pixels); painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(theme_color(QColor(active?"#E48A3A":"#62655F")),1.2));
  painter.setBrush(theme_color(QColor(active?"#E48A3A":"#121310")));
  const qreal radius = ui_corner_radius(2.5);
  painter.drawRoundedRect(QRectF(2,2,12,12),radius,radius); painter.end();
  QIcon icon(pixels); icon.addPixmap(pixels,QIcon::Selected); return icon;
}
}
void OutputPanel::setup_render_settings(QVBoxLayout* rows,QVBoxLayout* footer) {
  auto& s=*state_; auto* parent=rows->parentWidget();
  s.render_settings=new RenderSettingsTree(parent); s.render_settings->setObjectName("OutputRenderSettings");
  s.render_settings->setStyleSheet(QStringLiteral(
      "QTreeWidget{background:transparent;border:0;padding:0;outline:0;}"
      "QTreeWidget::item,QTreeWidget::item:hover,QTreeWidget::item:selected{background:transparent;border:0;border-radius:0;}"
      "QHeaderView,QHeaderView::section{background:transparent;border:0;}"));
  s.render_settings->setAccessibleName(QStringLiteral("Render settings: active marker, batch inclusion, name"));
  s.render_settings->setColumnCount(3); s.render_settings->setHeaderLabels({QStringLiteral("Active"),QStringLiteral("Batch"),QStringLiteral("Setting")});
  s.render_settings->setRootIsDecorated(false);
  s.render_settings->setUniformRowHeights(true); s.render_settings->setTextElideMode(Qt::ElideRight);
  s.render_settings->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  s.render_settings->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  s.render_settings->header()->setMinimumSectionSize(0);
  s.render_settings->header()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
  s.render_settings->header()->setSectionResizeMode(1,QHeaderView::ResizeToContents);
  s.render_settings->header()->setStretchLastSection(false);
  s.render_settings->header()->setSectionResizeMode(2,QHeaderView::Stretch); rows->addWidget(s.render_settings,1);
  auto* buttons=new QGridLayout;
  const QString labels[]{QStringLiteral("New…"),QStringLiteral("Duplicate"),QStringLiteral("Rename…"),QStringLiteral("Delete"),QStringLiteral("Set Active")};
  const char* names[]{"NewRenderSetting","DuplicateRenderSetting","RenameRenderSetting","DeleteRenderSetting","ActivateRenderSetting"};
  for(int i=0;i<5;++i) {
    auto* button=new QPushButton(labels[i],footer->parentWidget()); button->setObjectName(names[i]); button->setAutoDefault(false);
    buttons->addWidget(button,i/2,i%2); s.setting_actions.push_back(button);
    connect(button,&QPushButton::clicked,this,[this,i]{edit_render_setting(i);});
  }
  footer->addLayout(buttons);
  connect(s.render_settings,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem* item) {
    if(!item || state_->busy) return;
    const core::Uuid id{item->data(0,Qt::UserRole).toString().toStdString()};
    if(id==state_->setting) return;
    if(const auto* board=state_->editor.session.document().find_artboard(state_->target)) {
      load_render_setting(*board,id);
      summarize();
    }
  });
  connect(s.render_settings,&QTreeWidget::itemClicked,this,[this](QTreeWidgetItem*,int column) {
    if(column==0) edit_render_setting(4);
  });
  connect(s.render_settings,&QTreeWidget::itemChanged,this,[this](QTreeWidgetItem* item,int column) {
    auto& state=*state_; if(!item || column!=1 || state.busy || !state.editor.session.document_open()) return;
    const auto* board=state.editor.session.document().find_artboard(state.target); if(!board) return;
    auto draft=*board;
    auto* entry=core::find_render_setting(draft,core::Uuid{item->data(0,Qt::UserRole).toString().toStdString()});
    const bool checked=item->checkState(1)==Qt::Checked;
    if(!entry || entry->batch_selected==checked) return;
    entry->batch_selected=checked;
    const auto result=state.editor.artboards.apply_render_settings(draft);
    state.status->setText(QString::fromStdString(result.message));
    if(result.ok) {
      if(state.changed) state.changed();
      set_queue_scope(state.artboard_scope,1);
    }
    summarize();
  });
}
void OutputPanel::load_render_setting(const core::ArtboardIntent& board,const core::Uuid& id) {
  auto& s=*state_; const auto* entry=core::find_render_setting(board,id);
  if(!entry) entry=core::active_render_setting(board);
  if(!entry) return;
  s.background_color->cancelEditing();
  s.target=board.id; s.setting=entry->id; s.session=s.editor.session.document_session_generation();
  s.values_baseline=s.values=core::render_setting_values(board,*entry);
  s.request_baseline=entry->request; set_request(entry->request);
  set_draft(s.values.output_preset); refresh_artboard_settings();
}
void OutputPanel::refresh_render_settings() {
  auto& s=*state_; const QSignalBlocker block(s.render_settings);
  const auto* board=s.editor.session.document_open()?s.editor.session.document().find_artboard(s.target):nullptr;
  if(!board) { s.render_settings->clear(); for(auto* action:s.setting_actions) action->setEnabled(false); return; }
  bool rebuild=s.render_settings->topLevelItemCount()!=static_cast<int>(board->render_settings.size());
  for(int i=0;!rebuild && i<s.render_settings->topLevelItemCount();++i)
    rebuild=s.render_settings->topLevelItem(i)->data(0,Qt::UserRole).toString()!=QString::fromStdString(board->render_settings[i].id.text());
  if(rebuild) s.render_settings->clear();
  const auto active_icon=render_setting_marker(true),inactive_icon=render_setting_marker(false);
  for(std::size_t i=0;i<board->render_settings.size();++i) {
    const auto& entry=board->render_settings[i]; const auto values=core::render_setting_values(*board,entry);
    auto* item=rebuild?new QTreeWidgetItem(s.render_settings):s.render_settings->topLevelItem(static_cast<int>(i));
    item->setData(0,Qt::UserRole,QString::fromStdString(entry.id.text()));
    item->setData(0,kRenderSettingActiveRole,!entry.inactive);
    item->setIcon(0,entry.inactive?inactive_icon:active_icon);
    item->setData(0,Qt::AccessibleTextRole,entry.inactive?QStringLiteral("Inactive"):QStringLiteral("Active"));
    item->setToolTip(0,entry.inactive?QStringLiteral("Make active — update working artboard"):QStringLiteral("Active on the working artboard"));
    item->setCheckState(1,entry.batch_selected?Qt::Checked:Qt::Unchecked);
    item->setToolTip(1,QStringLiteral("Include in Checked settings output; independent of active and selected"));
    item->setText(2,QString::fromStdString(entry.name));
    item->setToolTip(2,QStringLiteral("%1 × %2 · %3 fps").arg(values.width).arg(values.height).arg(values.timeline.fps));
    if(entry.id==s.setting && s.render_settings->currentItem()!=item) s.render_settings->setCurrentItem(item,2);
  }
  const auto row_height=std::max(1,s.render_settings->sizeHintForRow(0));
  const auto chrome=s.render_settings->header()->sizeHint().height()+2*s.render_settings->frameWidth();
  s.render_settings->setMinimumHeight(chrome+row_height);
  s.render_settings->setMaximumHeight(chrome+std::min(4,s.render_settings->topLevelItemCount())*row_height);
  const auto* entry=core::find_render_setting(*board,s.setting);
  const bool ready=!s.busy && !s.editor.session.transaction_active() && !s.editor.session.text_edit() &&
      !board->locks.contains(core::LockScope::full_branch) && entry &&
      core::render_setting_values(*board,*entry)==s.values_baseline && entry->request==s.request_baseline;
  s.render_settings->setEnabled(!s.busy);
  for(auto* action:s.setting_actions) action->setEnabled(ready);
  s.setting_actions[0]->setEnabled(ready && board->render_settings.size()<64);
  s.setting_actions[1]->setEnabled(ready && board->render_settings.size()<64);
  s.setting_actions[3]->setEnabled(ready && board->render_settings.size()>1);
  s.setting_actions[4]->setEnabled(ready && entry->inactive.has_value());
}
void OutputPanel::edit_render_setting(int action) {
  auto& s=*state_; if(s.busy || action<0 || action>4 || !s.setting_actions[action]->isEnabled()) return;
  const auto* source=s.editor.session.document().find_artboard(s.target); if(!source) return;
  auto board=*source; const auto original=board; const auto session=s.session;
  auto selected=std::ranges::find(board.render_settings,s.setting,&core::RenderSetting::id);
  if(selected==board.render_settings.end()) return;
  QString name;
  if(action==0 || action==2) {
    const auto entered=prompt_text(this,action==0?QStringLiteral("New Render Setting"):QStringLiteral("Rename Render Setting"),
        QStringLiteral("Name"),action==0?QStringLiteral("Render Setting"):QString::fromStdString(selected->name),
        action==0?QStringLiteral("Create"):QStringLiteral("Rename"));
    if(!entered) return;
    name=entered->trimmed();
    if(name.isEmpty() || name.toUtf8().size()>128) { s.status->setText(QStringLiteral("Use a name of 1–128 bytes")); return; }
  }
  source=s.editor.session.document().find_artboard(original.id);
  if(!source || session!=s.editor.session.document_session_generation() || *source!=original) {
    s.status->setText(QStringLiteral("Artboard changed — review render settings again")); summarize(); return;
  }
  // Keep any pending field completion in this window's management history entry.
  if(selected->inactive) selected->inactive=s.render_values(); else core::set_artboard_render_values(board,s.render_values());
  selected->request=s.request;
  auto next=selected->id;
  if(action==0 || action==1) {
    core::RenderSetting entry; entry.inactive=s.render_values();
    entry.name=action==0?name.toStdString():selected->name+" Copy";
    if(entry.name.size()>128) entry.name=selected->name;
    entry.request=action==1?s.request:core::RenderRequestSettings{};
    if(action==0) { entry.inactive->output_preset={}; entry.request.directory=s.request.directory; }
    next=entry.id; board.render_settings.push_back(std::move(entry));
  } else if(action==2) selected->name=name.toStdString();
  else if(action==3) {
    if(!selected->inactive) {
      next=board.render_settings.front().id==selected->id?board.render_settings[1].id:board.render_settings.front().id;
      (void)core::activate_render_setting(board,next);
    }
    std::erase_if(board.render_settings,[&](const auto& entry){return entry.id==s.setting;});
    if(!core::find_render_setting(board,next)) next=core::active_render_setting(board)->id;
  } else (void)core::activate_render_setting(board,selected->id);
  const auto result=s.editor.artboards.apply_render_settings(board); s.status->setText(QString::fromStdString(result.message));
  if(result.ok) {
    load_render_setting(*s.editor.session.document().find_artboard(board.id),next);
    if(s.changed) s.changed();
  }
  summarize();
}
