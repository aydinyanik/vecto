// Batch membership is saved output intent; the current row remains UI state.
void OutputPanel::setup_artboards(QWidget* parent,QVBoxLayout* rows) {
  auto& s=*state_;
  s.artboards=new QListWidget(parent); s.artboards->setObjectName("OutputArtboards");
  s.artboards->setAccessibleName(QStringLiteral("Output artboards; check to queue, select to edit"));
  s.artboards->setIconSize({36,44}); s.artboards->setUniformItemSizes(true);
  s.artboards->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  s.artboards->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded); s.artboards->setTextElideMode(Qt::ElideRight);
  rows->addWidget(s.artboards,1);
  s.artboard_count=new QLabel(parent); s.artboard_count->setObjectName("OutputArtboardCount"); rows->addWidget(s.artboard_count);
  auto* bulk=new QHBoxLayout;
  for(const bool all:{true,false}) {
    auto* button=new QPushButton(all?QStringLiteral("All"):QStringLiteral("None"),parent);
    button->setObjectName(all?"CheckAllOutputArtboards":"UncheckAllOutputArtboards");
    button->setAutoDefault(false); bulk->addWidget(button);
    connect(button,&QPushButton::clicked,this,[this,all]{
      auto& state=*state_; if(state.busy || !state.editor.session.document_open()) return;
      std::vector<core::ArtboardIntent> drafts;
      for(const auto& board:state.editor.session.document().artboards()) if(board.batch_selected!=all) {
        drafts.push_back(board); drafts.back().batch_selected=all;
      }
      if(drafts.empty()) return;
      const auto result=state.editor.artboards.apply_render_settings(drafts);
      state.status->setText(QString::fromStdString(result.message));
      if(result.ok && state.changed) state.changed();
      summarize();
    });
  }
  rows->addLayout(bulk);
  connect(s.artboards,&QListWidget::itemChanged,this,[this](QListWidgetItem* item){
    auto& state=*state_; if(!item || state.busy || !state.editor.session.document_open()) return;
    const core::Uuid id{item->data(Qt::UserRole).toString().toStdString()};
    const auto* board=state.editor.session.document().find_artboard(id);
    const bool checked=item->checkState()==Qt::Checked;
    if(!board || board->batch_selected==checked) return;
    auto draft=*board; draft.batch_selected=checked;
    const auto result=state.editor.artboards.apply_render_settings(draft);
    state.status->setText(QString::fromStdString(result.message));
    if(result.ok && state.changed) state.changed();
    summarize();
  });
  connect(s.artboards,&QListWidget::currentItemChanged,this,[this](QListWidgetItem* item){
    auto& state=*state_; if(!item || state.busy) return;
    const core::Uuid id{item->data(Qt::UserRole).toString().toStdString()};
    if(id==state.editor.session.active_artboard_id()) return;
    const auto result=state.editor.artboards.activate_artboard(id);
    if(!result.ok) state.status->setText(QString::fromStdString(result.message));
    else if(state.changed) state.changed();
    summarize();
  });
}
std::vector<core::Uuid> OutputPanel::checked_artboards() const {
  std::vector<core::Uuid> result;
  if(state_->editor.session.document_open())
    for(const auto& board:state_->editor.session.document().artboards())
      if(board.batch_selected) result.push_back(board.id);
  return result;
}
void OutputPanel::refresh_artboards() {
  auto& s=*state_; if(!s.artboards || !s.preview_artboard) return;
  s.artboards->setEnabled(!s.busy); s.preview_artboard->setEnabled(!s.busy);
  const QSignalBlocker list_block(s.artboards), preview_block(s.preview_artboard);
  if(!s.editor.session.document_open()) {
    s.artboards->clear(); s.preview_artboard->clear(); s.artboard_count->setText(QStringLiteral("No open document"));
    s.frame_info->clear(); s.color_info->clear(); s.destination_info->clear(); s.artboard_session=0; return;
  }
  const auto& boards=s.editor.session.document().artboards();
  const auto session=s.editor.session.document_session_generation();
  bool rebuild=s.artboard_session!=session || s.artboards->count()!=static_cast<int>(boards.size());
  if(!rebuild) for(std::size_t i=0;i<boards.size();++i)
    if(s.artboards->item(static_cast<int>(i))->data(Qt::UserRole).toString()!=QString::fromStdString(boards[i].id.text())) rebuild=true;
  if(rebuild) {
    s.artboards->clear(); s.preview_artboard->clear();
    for(const auto& board:boards) {
      auto* item=new QListWidgetItem(s.artboards);
      item->setData(Qt::UserRole,QString::fromStdString(board.id.text()));
      item->setFlags(item->flags()|Qt::ItemIsUserCheckable);
      s.preview_artboard->addItem(QString::fromStdString(board.name),QString::fromStdString(board.id.text()));
    }
    s.artboard_session=session;
  }
  for(std::size_t i=0;i<boards.size();++i) {
    const auto& board=boards[i]; auto* item=s.artboards->item(static_cast<int>(i));
    item->setCheckState(board.batch_selected?Qt::Checked:Qt::Unchecked);
    const auto text=QStringLiteral("%1\n%2 × %3 px").arg(QString::fromStdString(board.name)).arg(board.width).arg(board.height);
    if(item->text()!=text) {
      item->setText(text); item->setToolTip(text);
      QPixmap icon(36,44); icon.fill(Qt::transparent); QPainter painter(&icon);
      QSizeF size(board.width,board.height); size.scale(QSizeF(28,36),Qt::KeepAspectRatio);
      painter.setPen(QPen(QColor("#DDDDDD"),2));
      painter.drawRect(QRectF((36-size.width())/2,(44-size.height())/2,size.width(),size.height()));
      item->setIcon(QIcon(icon));
    }
    s.preview_artboard->setItemText(static_cast<int>(i),QString::fromStdString(board.name));
    if(board.id==s.editor.session.active_artboard_id()) {
      s.artboards->setCurrentItem(item); s.preview_artboard->setCurrentIndex(static_cast<int>(i));
    }
  }
  const auto row_height=std::max(1,s.artboards->sizeHintForRow(0));
  s.artboards->setMinimumHeight(row_height+2*s.artboards->frameWidth());
  s.artboard_count->setText(QStringLiteral("%1 of %2 selected").arg(checked_artboards().size()).arg(boards.size()));
}
