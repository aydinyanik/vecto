#include "font_family_popup.hpp"
#include "../tablet_input.hpp"
#include "ui_theme_colors.hpp"

namespace vecto::ui::windows {

FontFamilyDelegate::FontFamilyDelegate(QObject* parent)
  : QStyledItemDelegate(parent) {}

QSize FontFamilyDelegate::sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const {
  return {240, pixels + 20};
}

void FontFamilyDelegate::paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const {
  p->save();
  p->setRenderHint(QPainter::Antialiasing);
  const bool active = o.state & QStyle::State_Selected;
  if (active || (o.state & QStyle::State_MouseOver)) {
    p->setPen(Qt::NoPen); p->setBrush(QColor("#2D2E29"));
    p->drawRoundedRect(o.rect.adjusted(2, 1, -3, -1), ui_corner_radius(6, o.widget), ui_corner_radius(6, o.widget));
    if (active) {
      p->setBrush(QColor("#F3A65A"));
      p->drawRoundedRect(QRect(o.rect.left()+2, o.rect.top()+3, 3, o.rect.height()-6),
                         ui_corner_radius(1.5, o.widget), ui_corner_radius(1.5, o.widget));
    }
  }
  const QString family = i.data(Qt::UserRole).toString();
  QFont font(family); font.setPixelSize(pixels); p->setFont(font);
  p->setPen(QColor(active ? "#F0F0E9" : "#C5C7C0"));
  const QRect text = o.rect.adjusted(12, 0, -40, 0);
  p->drawText(text, Qt::AlignVCenter, QFontMetrics(font).elidedText(family, Qt::ElideRight, text.width()));
  stars_[i.data(Qt::UserRole+1).toBool() ? 1 : 0].paint(
      p, QRect(o.rect.right()-30, o.rect.center().y()-9, 18, 18));
  p->restore();
}

FontFamilyPopup::FontFamilyPopup(QWidget* parent)
  : QFrame(parent, Qt::Popup) {
  setObjectName(QStringLiteral("FontFamilyPopup"));
  setAttribute(Qt::WA_StyledBackground);
  setStyleSheet(QStringLiteral(
    "QFrame#FontFamilyPopup{background:#22231F;color:#C5C7C0;border:1px solid #484A43;border-radius:11px;}"
    "QLineEdit{background:#181916;color:#E3E3DD;border:0;border-radius:7px;padding:10px;}"
    "QLineEdit:focus{background:#30312B;}"
    "QPushButton,QToolButton{background:#1B1C18;color:#B9BBB3;border:0;border-radius:5px;padding:6px;}"
    "QPushButton:focus,QToolButton:focus{background:#494236;}"
    "QPushButton:checked,QPushButton:checked:focus,QPushButton:checked:hover,"
    "QPushButton:checked:pressed{background:#F3A65A;color:#171813;}"
    "QListWidget{background:transparent;color:#C5C7C0;border:0;outline:0;}"
    "QLabel{color:#AEB0AA;background:transparent;border:0;}") + standard_scrollbar_theme());
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(9,9,9,9); layout->setSpacing(7);
  search = new QLineEdit(this); search->setObjectName(QStringLiteral("fontSearch"));
  search->setPlaceholderText(QStringLiteral("Search installed fonts"));
  search->setAccessibleName(QStringLiteral("Search installed fonts"));
  search->addAction(QIcon(ui_icon_pixmap(u"search",{18,18},"#AEB0AA",devicePixelRatioF())),QLineEdit::TrailingPosition);
  search->setMinimumHeight(42); layout->addWidget(search);
  auto* tools = new QHBoxLayout; layout->addLayout(tools);
  filters_ = new QButtonGroup(this); filters_->setExclusive(true);
  const QStringList filters{QStringLiteral("All"), QStringLiteral("Used"), QStringLiteral("Favorites")};
  for (int i=0; i<3; ++i) {
    auto* b = new QPushButton(filters[i], this); b->setCheckable(true);
    filters_->addButton(b,i); tools->addWidget(b);
  }
  tools->addStretch(); sizes_ = new QButtonGroup(this); sizes_->setExclusive(true);
  const QStringList sizes{QStringLiteral("S"),QStringLiteral("M"),QStringLiteral("L")};
  const QStringList names{QStringLiteral("Small font previews"),QStringLiteral("Medium font previews"),QStringLiteral("Large font previews")};
  for (int i=0; i<3; ++i) {
    auto* b = new QPushButton(sizes[i],this); b->setCheckable(true); b->setFixedWidth(30);
    b->setAccessibleName(names[i]); b->setToolTip(names[i]); sizes_->addButton(b,i); tools->addWidget(b);
  }
  auto* weights = new QHBoxLayout; layout->addLayout(weights);
  weights->addWidget(new QLabel(QStringLiteral("Weights"),this));
  weight_filters_ = new QButtonGroup(this); weight_filters_->setExclusive(true);
  const QStringList weight_names{QStringLiteral("All"),QStringLiteral("Variable"),QStringLiteral("Discrete")};
  const QStringList weight_tips{QStringLiteral("Show all font weight types"),
    QStringLiteral("Fonts with a continuous weight axis for smooth animation"),
    QStringLiteral("Fonts whose weights switch between discrete faces")};
  for (int i=0; i<3; ++i) {
    auto* b = new QPushButton(weight_names[i],this); b->setCheckable(true);
    b->setObjectName(QStringLiteral("fontWeightFilter%1").arg(weight_names[i]));
    b->setAccessibleName(weight_names[i] + QStringLiteral(" font weights")); b->setToolTip(weight_tips[i]);
    weight_filters_->addButton(b,i); weights->addWidget(b);
  }
  recent_ = new QToolButton(this); recent_->setCheckable(true); recent_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  recent_->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
  auto* recent_row = new QHBoxLayout; recent_row->addWidget(recent_,1);
  recent_count_ = new QLabel(this); recent_row->addWidget(recent_count_); layout->addLayout(recent_row);
  recent_empty_ = new QLabel(QStringLiteral("No recent fonts match this view"),this);
  layout->addWidget(recent_empty_);
  recent_list_ = new QListWidget(this);
  recent_list_->setObjectName(QStringLiteral("recentFontResults"));
  recent_list_->setAccessibleName(QStringLiteral("Recently used font families"));
  recent_delegate_ = new FontFamilyDelegate(recent_list_);
  recent_list_->setItemDelegate(recent_delegate_);
  layout->addWidget(recent_list_);
  list = new QListWidget(this); list->setObjectName(QStringLiteral("fontResults"));
  list->setAccessibleName(QStringLiteral("Font families"));
  delegate_ = new FontFamilyDelegate(list); list->setItemDelegate(delegate_); layout->addWidget(list,1);
  active_list_=list;
  for (auto* view:{recent_list_,list}) {
    view->setUniformItemSizes(true);
    view->setMouseTracking(true); view->viewport()->setMouseTracking(true);
    view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->installEventFilter(this); view->viewport()->installEventFilter(this);
    connect(view,&QListWidget::itemEntered,this,[this,view](QListWidgetItem* item) {
      if (view->viewport()->mapFromGlobal(vecto::ui::TabletInput::cursor_position()).x() >= view->viewport()->width()-38) return;
      active_list_=view; view->setCurrentItem(item); queue(item);
    });
    connect(view,&QListWidget::itemClicked,this,[this,view](QListWidgetItem* item) {
      active_list_=view;
      if (view->viewport()->mapFromGlobal(vecto::ui::TabletInput::cursor_position()).x() >= view->viewport()->width()-38) toggle(item);
      else accept(item->data(Qt::UserRole).toString());
    });
  }
  empty_ = new QPushButton(this); layout->addWidget(empty_);
  footer_ = new QLabel(this); footer_->setWordWrap(true); layout->addWidget(footer_);
  preview_timer_.setSingleShot(true); preview_timer_.setInterval(60);
  connect(&preview_timer_, &QTimer::timeout, this, [this] {
    if (!pending_.isEmpty() && pending_ != previewed_) {
      previewed_=pending_; if (preview) preview(pending_);
    }
  });
  connect(search,&QLineEdit::textChanged,this,[this] { restore(); rebuild(); });
  connect(filters_,&QButtonGroup::idClicked,this,[this] { restore(); rebuild(); });
  connect(weight_filters_,&QButtonGroup::idClicked,this,[this] { restore(); rebuild(); });
  connect(sizes_,&QButtonGroup::idClicked,this,[this](int id) {
    QSettings{}.setValue(QStringLiteral("fontPicker/previewSize"),id);
    delegate_->pixels=recent_delegate_->pixels=std::array{14,20,28}[id];
    for (auto* view:{recent_list_,list}) { view->doItemsLayout(); view->viewport()->update(); }
    update_recent_panel();
  });
  connect(recent_,&QToolButton::toggled,this,[this] {
    if (!recent_->isChecked() && active_list_==recent_list_) { restore(); active_list_=list; }
    update_recent_panel();
  });
  connect(empty_,&QPushButton::clicked,this,[this] { accept(search->text().trimmed()); });
  search->installEventFilter(this);
}

void FontFamilyPopup::open(QWidget& trigger, QStringList families, QSet<QString> used, const QString& current) {
  weight_descriptions_.clear();
  variable_weights_.clear();
  families_=std::move(families); families_.removeDuplicates(); families_.sort(Qt::CaseInsensitive);
  used_=std::move(used); current_=current; previewed_.clear();
  QSettings settings; favorites_=settings.value(QStringLiteral("fontPicker/favorites")).toStringList();
  recents_=settings.value(QStringLiteral("fontPicker/recent")).toStringList();
  recents_=recents_.mid(0,12);
  const int size=std::clamp(settings.value(QStringLiteral("fontPicker/previewSize"),1).toInt(),0,2);
  sizes_->button(size)->setChecked(true);
  delegate_->pixels=recent_delegate_->pixels=std::array{14,20,28}[size];
  active_list_=list;
  filters_->button(0)->setChecked(true);
  weight_filters_->button(0)->setChecked(true);
  for (auto* button : weight_filters_->buttons()) button->setEnabled(bool(has_variable_weights));
  { const QSignalBlocker a(search), b(recent_); search->clear(); recent_->setChecked(false); }
  rebuild();
  const auto available=trigger.screen()->availableGeometry().adjusted(8,8,-8,-8);
  const QSize extent(std::min(420,available.width()),std::min(520,available.height()));
  QPoint origin=trigger.mapToGlobal(QPoint(0,trigger.height()+4));
  origin.setX(std::clamp(origin.x(),available.left(),available.right()-extent.width()+1));
  origin.setY(std::clamp(origin.y(),available.top(),available.bottom()-extent.height()+1));
  setGeometry(QRect(origin,extent)); show(); raise(); search->setFocus();
}

void FontFamilyPopup::hideEvent(QHideEvent* e) { restore(); QFrame::hideEvent(e); }

void FontFamilyPopup::keyPressEvent(QKeyEvent* e) {
  if (e->key()==Qt::Key_Escape) { hide(); e->accept(); return; }
  QFrame::keyPressEvent(e);
}

bool FontFamilyPopup::eventFilter(QObject* object,QEvent* e) {
  if ((object==list->viewport() || object==recent_list_->viewport()) && e->type()==QEvent::ToolTip && describe_weights) {
    auto* view=object==list->viewport() ? list : recent_list_;
    if (auto* item=view->itemAt(static_cast<QHelpEvent*>(e)->pos())) {
      const auto family=item->data(Qt::UserRole).toString();
      // Resolve only the hovered family; filtering a large catalog stays cheap.
      if (!weight_descriptions_.contains(family)) weight_descriptions_.insert(family,describe_weights(family));
      item->setToolTip(family+QStringLiteral("\n")+weight_descriptions_.value(family)+QStringLiteral("\nAlt+F toggles favorite"));
    }
  }
  if ((object==list->viewport() || object==recent_list_->viewport()) && e->type()==QEvent::Leave) restore();
  if (e->type()==QEvent::FocusIn && (object==list || object==recent_list_))
    active_list_=object==recent_list_ ? recent_list_ : list;
  if (e->type()==QEvent::KeyPress) {
    auto* k=static_cast<QKeyEvent*>(e);
    if (k->key()==Qt::Key_Escape) { hide(); return true; }
    if (k->key()==Qt::Key_F && k->modifiers().testFlag(Qt::AltModifier)) { toggle(active_list_->currentItem()); return true; }
    if (k->key()==Qt::Key_Down || k->key()==Qt::Key_Up) {
      if (active_list_->count()) {
        const int row=(active_list_->currentRow()+(k->key()==Qt::Key_Down ? 1 : -1)+active_list_->count())%active_list_->count();
        active_list_->setCurrentRow(row); active_list_->scrollToItem(active_list_->currentItem()); queue(active_list_->currentItem());
      }
      return true;
    }
    if (k->key()==Qt::Key_Return || k->key()==Qt::Key_Enter) {
      if (auto* item=active_list_->currentItem()) accept(item->data(Qt::UserRole).toString());
      else if (empty_->isVisible() && empty_->isEnabled()) accept(search->text().trimmed());
      return true;
    }
  }
  return QFrame::eventFilter(object,e);
}

void FontFamilyPopup::queue(QListWidgetItem* item) { if (!item) return; pending_=item->data(Qt::UserRole).toString(); preview_timer_.start(); }

void FontFamilyPopup::restore() { preview_timer_.stop(); pending_.clear(); previewed_.clear(); if (cancel) cancel(); }

void FontFamilyPopup::accept(const QString& family) {
  if (family.isEmpty()) return;
  preview_timer_.stop();
  if (!commit || !commit(family)) return;
  recents_.removeAll(family); recents_.prepend(family); recents_=recents_.mid(0,12);
  QSettings{}.setValue(QStringLiteral("fontPicker/recent"),recents_); hide();
}

void FontFamilyPopup::toggle(QListWidgetItem* item) {
  if (!item) return;
  const auto family=item->data(Qt::UserRole).toString();
  if (favorites_.contains(family)) favorites_.removeAll(family); else favorites_.append(family);
  QSettings{}.setValue(QStringLiteral("fontPicker/favorites"),favorites_);
  rebuild(family);
}

bool FontFamilyPopup::matches_weight_filter(const QString& family) {
  const auto filter = weight_filters_->checkedId();
  if (filter == 0 || !has_variable_weights) return true;
  // Read only the weight-axis metadata once per family in this picker session.
  if (!variable_weights_.contains(family)) variable_weights_.insert(family,has_variable_weights(family));
  return variable_weights_.value(family) == (filter == 1);
}

void FontFamilyPopup::rebuild(const QString& preserve) {
  const QString active=preserve.isEmpty() ? (active_list_->currentItem() ? active_list_->currentItem()->data(Qt::UserRole).toString() : current_) : preserve;
  const int main_scroll=list->verticalScrollBar()->value();
  const int recent_scroll=recent_list_->verticalScrollBar()->value();
  const QSignalBlocker blocker(list), recent_blocker(recent_list_);
  list->clear(); recent_list_->clear();
  QStringList matches;
  for (const auto& family:families_) {
    if (!family.contains(search->text().trimmed(),Qt::CaseInsensitive)) continue;
    if (filters_->checkedId()==1 && !used_.contains(family)) continue;
    if (filters_->checkedId()==2 && !favorites_.contains(family)) continue;
    if (!matches_weight_filter(family)) continue;
    matches.append(family);
  }
  const auto add=[&](QListWidget* view,const QString& family) {
    auto* item=new QListWidgetItem(family,view); item->setData(Qt::UserRole,family);
    item->setData(Qt::UserRole+1,favorites_.contains(family));
    item->setToolTip(family+QStringLiteral(" · Alt+F toggles favorite"));
    if (family==active) view->setCurrentItem(item);
  };
  for (const auto& family:recents_) if (matches.contains(family)) add(recent_list_,family);
  for (const auto& family:matches) add(list,family);
  for (auto* view:{recent_list_,list}) {
    if (!view->currentItem() && view->count()) view->setCurrentRow(0);
    if (preserve.isEmpty() && view->currentItem()) view->scrollToItem(view->currentItem());
  }
  if (!preserve.isEmpty()) {
    list->verticalScrollBar()->setValue(main_scroll);
    recent_list_->verticalScrollBar()->setValue(recent_scroll);
  }
  if (!recent_list_->count()) active_list_=list;
  update_recent_panel();
  empty_->setVisible(matches.isEmpty());
  const bool use_family = weight_filters_->checkedId()==0 && !search->text().trimmed().isEmpty();
  empty_->setEnabled(use_family);
  empty_->setText(use_family ? QStringLiteral("No matches — use family “%1”").arg(search->text().trimmed()) : QStringLiteral("No fonts match this view"));
  footer_->setText(QStringLiteral("%1 families                 Arrow keys preview · Alt+F stars").arg(matches.size()));
}

void FontFamilyPopup::update_recent_panel() {
  const int count=recent_list_->count();
  recent_list_->setVisible(recent_->isChecked() && count>0);
  recent_empty_->setVisible(recent_->isChecked() && count==0);
  // Keep the main library usable: up to three recent rows, with their own
  // shared-theme scrollbar for the rest of the bounded twelve-family MRU.
  recent_list_->setFixedHeight(std::min(3,count)*(recent_delegate_->pixels+20));
  recent_->setText(QStringLiteral("RECENTLY USED"));
  recent_count_->setText(QString::number(count));
  recent_->setIcon(QIcon(ui_icon_pixmap(recent_->isChecked() ? u"chevron-down" : u"chevron-right",{14,14},"#AEB0AA",devicePixelRatioF())));
}

}  // namespace vecto::ui::windows
