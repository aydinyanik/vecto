#include "command_search_popup.hpp"
#include "command_usage.hpp"
#include "../tablet_input.hpp"
#include "ui_theme_colors.hpp"

#include <cmath>

namespace vecto::ui::windows {

QIcon command_search_star_icon(bool filled) {
  QPixmap pixmap(18, 18);
  pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  painter.setRenderHint(QPainter::Antialiasing);
  QPainterPath star;
  const std::array<QPointF, 10> points{{
      {9.0, 1.5}, {11.3, 6.2}, {16.5, 7.0}, {12.8, 10.5}, {13.7, 15.8},
      {9.0, 13.3}, {4.3, 15.8}, {5.2, 10.5}, {1.5, 7.0}, {6.7, 6.2}}};
  star.moveTo(points.front());
  for (std::size_t index = 1; index < points.size(); ++index)
    star.lineTo(points[index]);
  star.closeSubpath();
  const QColor color = theme_color(QColor(filled ? QStringLiteral("#FFFFFF")
                                                  : QStringLiteral("#AEB0AA")));
  if (filled) {
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
  } else {
    painter.setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
  }
  painter.drawPath(star);
  return QIcon(pixmap);
}

CommandSearchComboBox::CommandSearchComboBox(QWidget* parent)
  : QComboBox(parent) {
  view()->setStyleSheet(QStringLiteral(
      "QAbstractItemView{background:#20211F;color:#D6D7D2;border:1px solid #4A4C47;"
      "outline:0;selection-background-color:#493729;selection-color:#F0EEE9;}"));
}

CommandSearchTree::CommandSearchTree(QWidget* parent)
  : QTreeWidget(parent) {}

void CommandSearchTree::drawRow(QPainter* painter, const QStyleOptionViewItem& option,
             const QModelIndex& index) const {
  const bool selected = selectionModel()->isRowSelected(index.row(), index.parent());
  const auto hover = indexAt(viewport()->mapFromGlobal(vecto::ui::TabletInput::cursor_position()));
  const bool hovered = hover.isValid() && hover.row() == index.row() &&
                       hover.parent() == index.parent();
  if (selected || hovered) {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    painter->setBrush(theme_color(QColor(selected ? QStringLiteral("#493729")
                                                  : QStringLiteral("#292A27")),
                                  this));
    const QRectF row(3.0, option.rect.top() + 1.0,
                     viewport()->width() - 6.0, option.rect.height() - 2.0);
    painter->drawRoundedRect(row, ui_corner_radius(5.0, this), ui_corner_radius(5.0, this));
    painter->restore();
  }
  QStyleOptionViewItem content = option;
  content.state.setFlag(QStyle::State_Selected, false);
  content.state.setFlag(QStyle::State_MouseOver, false);
  QTreeWidget::drawRow(painter, content, index);
}

CommandSearchRowDelegate::CommandSearchRowDelegate(QTreeWidget& tree)
  : QStyledItemDelegate(&tree), tree_(tree) {}

void CommandSearchRowDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
           const QModelIndex& index) const {
  QStyleOptionViewItem content = option;
  content.state.setFlag(QStyle::State_Selected, false);
  content.state.setFlag(QStyle::State_MouseOver, false);
  if (index.column() == 1) {
    painter->save();
    const bool enabled = option.state.testFlag(QStyle::State_Enabled);
    const QIcon icon = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
    const QSize icon_size = tree_.iconSize();
    const int icon_x = option.rect.left() + 3;
    const QRect icon_rect(icon_x, option.rect.center().y() - icon_size.height() / 2,
                          icon_size.width(), icon_size.height());
    if (!icon.isNull())
      icon.paint(painter, icon_rect, Qt::AlignCenter,
                 enabled ? QIcon::Normal : QIcon::Disabled);
    const int text_x = icon_rect.right() + 8;
    const int text_width = std::max(0, option.rect.right() - text_x - 4);
    const QString title = index.data(Qt::DisplayRole).toString();
    const QString type = index.data(Qt::UserRole + 1).toString();
    QFont title_font = option.font;
    title_font.setPointSizeF(std::max(8.0, title_font.pointSizeF()));
    const QFontMetrics title_metrics(title_font);
    constexpr int type_gap = 18;
    const int reserved_type = type.isEmpty() ? 0 : std::min(150, text_width / 3);
    // Fractional display scales give fractional advances. A width rounded down
    // makes elidedText() shorten a title that has room, so round up with a spare pixel.
    const int natural_title_width = static_cast<int>(
        std::ceil(QFontMetricsF(title_font).horizontalAdvance(title))) + 1;
    const int title_width = std::min(
        natural_title_width,
        std::max(0, text_width - reserved_type - (type.isEmpty() ? 0 : type_gap)));
    painter->setFont(title_font);
    painter->setPen(theme_color(enabled ? QColor(QStringLiteral("#E3E4DF"))
                                        : QColor(QStringLiteral("#6D6F69")),
                                &tree_));
    painter->drawText(QRect(text_x, option.rect.top(), title_width,
                            option.rect.height()),
                      Qt::AlignLeft | Qt::AlignVCenter,
                      title_metrics.elidedText(title, Qt::ElideRight, title_width));
    if (!type.isEmpty()) {
      QFont type_font = title_font;
      type_font.setPointSizeF(std::max(7.0, title_font.pointSizeF() - 1.5));
      painter->setFont(type_font);
      painter->setPen(theme_color(enabled ? QColor(QStringLiteral("#A8734D"))
                                          : QColor(QStringLiteral("#72533E")),
                                  &tree_));
      const QFontMetrics type_metrics(type_font);
      const int type_x = text_x + title_width + type_gap;
      const int type_width = std::max(0, option.rect.right() - type_x - 4);
      painter->drawText(QRect(type_x, option.rect.top(), type_width,
                              option.rect.height()),
                        Qt::AlignLeft | Qt::AlignVCenter,
                        type_metrics.elidedText(type, Qt::ElideRight, type_width));
    }
    painter->restore();
    return;
  }
  if (index.column() == 3) {
    const QIcon icon = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
    if (!icon.isNull()) {
      const QSize size = tree_.iconSize();
      const QRect icon_rect(option.rect.right() - size.width() - 10,
                            option.rect.center().y() - size.height() / 2,
                            size.width(), size.height());
      icon.paint(painter, icon_rect, Qt::AlignCenter,
                 option.state.testFlag(QStyle::State_Enabled)
                     ? QIcon::Normal : QIcon::Disabled);
    }
    return;
  }
  QStyledItemDelegate::paint(painter, content, index);
}

CommandSearchPopup::CommandSearchPopup(QLineEdit& query, Provider provider,
                   VisibilityChanged visibility_changed, QWidget* parent)
  : QFrame(parent), query_(query), provider_(std::move(provider)),
      visibility_changed_(std::move(visibility_changed)) {
  setObjectName(QStringLiteral("commandSearchPanel"));
  setAccessibleName(QStringLiteral("Command and scene search panel"));
  setFrameShape(QFrame::NoFrame);
  setFocusPolicy(Qt::StrongFocus);
#if defined(Q_OS_LINUX) || defined(Q_OS_WIN)
  // The canvas is a native window (a Wayland surface, an X11 window or a
  // Windows HWND) and draws over the shell's raster widgets. Give the panel its
  // own native layer so raise() puts it above the canvas.
  // Keep the shell raster-only, as for the appearance settings popover.
  setAttribute(Qt::WA_DontCreateNativeAncestors);
  setAttribute(Qt::WA_NativeWindow);
  // A native child's translucent backing store is not composited like a
  // top-level popup; use the existing rounded mask with an opaque surface.
  setAttribute(Qt::WA_OpaquePaintEvent);
#else
  setAttribute(Qt::WA_TranslucentBackground);
#endif
  setAutoFillBackground(false);
  setStyleSheet(QStringLiteral(
      "QFrame#commandSearchPanel{background:transparent;border:0;}"
      "QFrame#commandSearchPanel QLabel{background:transparent;}"
      "QLabel#commandSearchFilterLabel{color:#858881;font-size:10px;font-weight:700;"
      "letter-spacing:1px;}"
      "QPushButton[commandSearchFilter='true']{background:#191A18;color:#AEB0AA;"
      "border:1px solid #383A36;border-radius:6px;padding:4px 10px;min-height:20px;}"
      "QPushButton[commandSearchFilter='true']:hover{background:#292A27;color:#E3E4DF;}"
      "QPushButton[commandSearchFilter='true']:checked{background:#3B3027;color:#F0A05B;}"
      "QPushButton[commandSearchFilter='true']:focus{background:#343631;}"
      "QPushButton[commandSearchFilter='true']:disabled{color:#5E605B;border-color:#2D2E2B;}"
      "QComboBox[commandSearchControl='true']{background:#191A18;color:#D6D7D2;"
      "border:1px solid #383A36;border-radius:6px;}"
      "QComboBox[commandSearchControl='true']:hover{border-color:#565953;}"
      "QComboBox[commandSearchControl='true'] QAbstractItemView{background:#20211F;"
      "color:#D6D7D2;border:1px solid #4A4C47;selection-background-color:#493729;}"
      "QTreeWidget#commandSearchResults{background:#181917;border:1px solid #333531;"
      "border-radius:7px;padding:3px;outline:0;}"
      "QTreeWidget#commandSearchResults::item{min-height:40px;border:0;"
      "border-radius:0;padding:2px;background:transparent;}"
      "QTreeWidget#commandSearchResults::item:hover{background:transparent;}"
      "QTreeWidget#commandSearchResults::item:selected{background:transparent;color:#F0EEE9;}"
      "QLabel#commandSearchFooter{color:#858881;font-size:10px;}"));

  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(12, 12, 12, 9);
  layout->setSpacing(8);
  layout->addLayout(makeDomainFilters());
  layout->addLayout(makeScopeFilters());
  layout->addLayout(makeTypeAndSortControls());

  results_ = new CommandSearchTree(this);
  results_->setObjectName(QStringLiteral("commandSearchResults"));
  results_->setAccessibleName(QStringLiteral("Command search results"));
  results_->setColumnCount(4);
  results_->setHeaderHidden(true);
  results_->setRootIsDecorated(false);
  results_->setUniformRowHeights(true);
  results_->setSelectionMode(QAbstractItemView::SingleSelection);
  results_->setSelectionBehavior(QAbstractItemView::SelectRows);
  results_->setMouseTracking(true);
  results_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  results_->setItemDelegate(new CommandSearchRowDelegate(*results_));
  results_->setColumnWidth(0, 58);
  results_->setColumnWidth(2, 90);
  results_->setColumnWidth(3, 38);
  results_->setIconSize({18, 18});
  results_->header()->setSectionResizeMode(0, QHeaderView::Fixed);
  results_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
  results_->header()->setSectionResizeMode(2, QHeaderView::Fixed);
  results_->header()->setSectionResizeMode(3, QHeaderView::Fixed);
  layout->addWidget(results_, 1);

  footer_ = new QLabel(this);
  footer_->setObjectName(QStringLiteral("commandSearchFooter"));
  footer_->setAccessibleName(QStringLiteral("Command search result count and keyboard help"));
  layout->addWidget(footer_);

  // Typing coalesces result rebuilds; Enter and arrow navigation flush them first.
  refresh_debounce_.setSingleShot(true);
  refresh_debounce_.setInterval(80);
  connect(&refresh_debounce_, &QTimer::timeout, this, [this] { refreshResults(); });
  connect(&query_, &QLineEdit::textChanged, this, [this] {
    if (dismissing_ || (!search_session_active_ && !query_.hasFocus())) return;
    const bool was_visible = isVisible();
    showAnchored();
    if (was_visible) refresh_debounce_.start();
    else refreshResults();
  });
  connect(&query_, &QLineEdit::returnPressed, this, [this] { flushResults(); activateCurrent(); });
  connect(results_, &QTreeWidget::itemClicked, this,
          [this](QTreeWidgetItem* item, int column) {
    if (column == 3 && item && !item->isDisabled() && currentIsTool()) {
      toggleCurrentStar();
      return;
    }
    activateCurrent();
  });
  connect(results_, &QTreeWidget::itemActivated, this,
          [this](QTreeWidgetItem*, int) { activateCurrent(); });
  connect(results_, &QTreeWidget::itemEntered, this,
          [this](QTreeWidgetItem* item, int) { previewItem(item); });
  connect(results_, &QTreeWidget::currentItemChanged, this,
          [this](QTreeWidgetItem* item) {
    if (results_->hasFocus()) previewItem(item);
  });
  query_.installEventFilter(this);
  results_->installEventFilter(this);
  results_->viewport()->installEventFilter(this);
  qApp->installEventFilter(this);
  const QStringList saved = QSettings{}.value(
      QStringLiteral("commandSearch/starredTools")).toStringList();
  for (const auto& key : saved) starred_tools_.insert(key);
  hide();
}

CommandSearchPopup::~CommandSearchPopup() {
  if (qApp) qApp->removeEventFilter(this);
}

void CommandSearchPopup::showAnchored() {
  if (dismissing_) return;
  search_session_active_ = true;
  if (visibility_changed_) visibility_changed_(true);
  reposition();
  show();
  raise();
}

void CommandSearchPopup::reposition() {
  auto* host = parentWidget();
  if (!host) return;
  const QPoint bottom_right = query_.mapTo(host, QPoint(query_.width(), query_.height() + 6));
  const int panel_width = std::min(660, std::max(360, host->width() - 24));
  const int x = std::clamp(bottom_right.x() - panel_width, 12,
                           std::max(12, host->width() - panel_width - 12));
  const int available_height = std::max(220, host->height() - bottom_right.y() - 18);
  setGeometry(x, bottom_right.y(), panel_width, std::min(430, available_height));
}

void CommandSearchPopup::flushResults() {
  if (refresh_debounce_.isActive()) refreshResults();
}

void CommandSearchPopup::refreshResults() {
  refresh_debounce_.stop();
  clearPreview();
  entries_ = provider_ ? provider_() : std::vector<CommandPaletteEntry>{};
  refreshTypeChoices();
  std::vector<application::CommandSearchCandidate> candidates;
  candidates.reserve(entries_.size());
  for (auto& entry : entries_) {
    entry.candidate.starred =
        entry.candidate.kind == application::CommandSearchKind::tool &&
        starred_tools_.contains(QString::fromStdString(entry.candidate.key));
    if (entry.candidate.kind == application::CommandSearchKind::tool) {
      const QString key = QString::fromStdString(entry.candidate.key);
      entry.candidate.usage_count = command_usage_count(key);
      entry.candidate.last_used = command_last_used(key);
    }
    candidates.push_back(entry.candidate);
  }
  const auto matches = application::search_commands(
      candidates, query_.text().toStdString(), domain_, scope_,
      active_artboard_key_, 80, sort_, type_path_);

  results_->clear();
  for (const auto& match : matches) {
    const auto& entry = entries_[match.source_index];
    auto* item = new QTreeWidgetItem(results_);
    item->setText(0, entry.candidate.kind == application::CommandSearchKind::scene
                         ? QStringLiteral("SCENE") : QStringLiteral("TOOL"));
    item->setForeground(0, theme_color(QColor(QStringLiteral("#8F918B")), this));
    item->setText(1, QString::fromStdString(entry.candidate.title));
    item->setToolTip(1, QString::fromStdString(entry.candidate.detail));
    item->setIcon(1, entry.icon);
    item->setData(1, Qt::UserRole + 1,
                  QString::fromStdString(entry.candidate.type_path));
    item->setText(2, entry.shortcut);
    item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
    if (entry.candidate.kind == application::CommandSearchKind::tool) {
      item->setIcon(3, command_search_star_icon(entry.candidate.starred));
      item->setToolTip(3, entry.candidate.starred
          ? QStringLiteral("Remove from starred tools")
          : QStringLiteral("Star tool"));
    }
    item->setData(0, Qt::UserRole, static_cast<qulonglong>(match.source_index));
    if (!entry.candidate.enabled) item->setDisabled(true);
    QString accessible = QString::fromStdString(
        entry.candidate.title + ", " + entry.candidate.type_path + ", " +
        entry.candidate.detail);
    if (entry.candidate.kind == application::CommandSearchKind::tool)
      accessible += entry.candidate.starred ? QStringLiteral(", starred")
                                            : QStringLiteral(", not starred");
    item->setData(0, Qt::AccessibleTextRole, accessible);
  }
  if (results_->topLevelItemCount() == 0) {
    auto* empty = new QTreeWidgetItem(results_);
    empty->setText(1, query_.text().trimmed().isEmpty()
                          ? QStringLiteral("No items in this filter")
                          : QStringLiteral("No matching scene items or tools"));
    empty->setDisabled(true);
  } else {
    results_->setCurrentItem(results_->topLevelItem(0));
  }
  const auto count = matches.size();
  footer_->setText(QStringLiteral("%1 result%2   ·   ↑↓ navigate   Enter open/run   Esc close")
                       .arg(count).arg(count == 1 ? QString{} : QStringLiteral("s")));
  const bool scene_scope_relevant = domain_ != application::CommandSearchDomain::tools;
  all_artboards_->setEnabled(scene_scope_relevant);
  current_artboard_->setEnabled(scene_scope_relevant);
}

void CommandSearchPopup::setActiveArtboard(std::string key) {
  active_artboard_key_ = std::move(key);
  if (isVisible()) refreshResults();
}

application::CommandSearchDomain CommandSearchPopup::domain() const noexcept {
return domain_;
}

application::CommandSearchScope CommandSearchPopup::scope() const noexcept {
return scope_;
}

void CommandSearchPopup::resizeEvent(QResizeEvent* event) {
  QFrame::resizeEvent(event);
  updateRoundedMask(ui_corner_radius(10.0, this));
}

void CommandSearchPopup::updateRoundedMask(qreal radius) {
  mask_radius_ = radius;
  // Keep every pixel whose center lies inside the rounded outline. A polygon
  // region rounds its points first and cuts into the antialiased border arcs.
  const int panel_width = width();
  const int panel_height = height();
  const qreal corner = std::min({radius, panel_width / 2.0, panel_height / 2.0});
  const int corner_rows = std::max(0, static_cast<int>(std::ceil(corner)));
  if (corner_rows == 0) {
    setMask(QRegion(rect()));
    return;
  }

  QRegion region(0, corner_rows, panel_width, panel_height - 2 * corner_rows);
  for (int row = 0; row < corner_rows; ++row) {
    const qreal from_arc_center = corner - (row + 0.5);
    const qreal inset = corner - std::sqrt(
        std::max(0.0, corner * corner - from_arc_center * from_arc_center));
    const int left = std::max(0, static_cast<int>(std::ceil(inset - 0.5)));
    const int row_width = panel_width - 2 * left;
    if (row_width <= 0) continue;
    region += QRect(left, row, row_width, 1);
    region += QRect(left, panel_height - 1 - row, row_width, 1);
  }
  setMask(region);
}

void CommandSearchPopup::paintEvent(QPaintEvent* event) {
  // A rounding change in the theme repaints without a resize: keep the mask in step.
  const qreal radius = ui_corner_radius(10.0, this);
  if (radius != mask_radius_)
    updateRoundedMask(radius);
  QPainter painter(this);
#if defined(Q_OS_LINUX) || defined(Q_OS_WIN)
  painter.fillRect(rect(), theme_color(QColor(QStringLiteral("#20211F")), this));
#endif
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(theme_color(QColor(QStringLiteral("#4A4C47")), this), 1.0));
  painter.setBrush(theme_color(QColor(QStringLiteral("#20211F")), this));
  painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5),
                          radius, radius);
  painter.end();
  QFrame::paintEvent(event);
}

bool CommandSearchPopup::eventFilter(QObject* watched, QEvent* event) {
  if (watched == &query_) {
    if (event->type() == QEvent::MouseButtonPress) {
      const auto* mouse = static_cast<QMouseEvent*>(event);
      if (mouse->button() == Qt::LeftButton) {
        showAnchored();
        refreshResults();
      }
    } else if (event->type() == QEvent::KeyPress) {
      const auto* key = static_cast<QKeyEvent*>(event);
      if (key->key() == Qt::Key_Escape && isVisible()) {
        dismiss(true);
        return true;
      }
      if (key->key() == Qt::Key_Down || key->key() == Qt::Key_Up) {
        if (!isVisible()) {
          showAnchored();
          refreshResults();
        }
        moveCurrent(key->key() == Qt::Key_Down ? 1 : -1);
        return true;
      }
      if (key->key() == Qt::Key_Tab && isVisible()) {
        all_domain_->setFocus(Qt::TabFocusReason);
        return true;
      }
    }
  }
  if (watched == results_->viewport() && event->type() == QEvent::Leave)
    clearPreview();
  if (watched == results_ && event->type() == QEvent::KeyPress) {
    const auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_Escape) {
      dismiss(true);
      query_.setFocus(Qt::ShortcutFocusReason);
      return true;
    }
    if (key->key() == Qt::Key_Space && currentIsTool()) {
      toggleCurrentStar();
      return true;
    }
  }
  if (isVisible() && event->type() == QEvent::MouseButtonPress) {
    auto* target = qobject_cast<QWidget*>(watched);
    if (target && target != &query_ && !query_.isAncestorOf(target) && !isAncestorOf(target) &&
        !isComboPopupTarget(target)) dismiss(true);
  }
  return QFrame::eventFilter(watched, event);
}

bool CommandSearchPopup::isComboPopupTarget(QWidget* target) const {
for (auto* combo : {type_filter_, sort_filter_}) {
if (!combo || !combo->view() || !combo->view()->isVisible()) continue;
auto* popup = combo->view()->window();
if (target == popup || (popup && popup->isAncestorOf(target))) return true;
}
return false;
}

QHBoxLayout* CommandSearchPopup::makeDomainFilters() {
  auto* row = new QHBoxLayout;
  row->setContentsMargins(0, 0, 0, 0);
  auto* label = filterLabel(QStringLiteral("SEARCH IN"));
  row->addWidget(label);
  all_domain_ = filterButton(QStringLiteral("All"), QStringLiteral("Search scene and tools"));
  scene_domain_ = filterButton(QStringLiteral("Scene"), QStringLiteral("Search scene objects only"));
  tools_domain_ = filterButton(QStringLiteral("Tools"), QStringLiteral("Search tools and commands only"));
  auto* group = new QButtonGroup(this);
  group->setExclusive(true);
  group->addButton(all_domain_, static_cast<int>(application::CommandSearchDomain::all));
  group->addButton(scene_domain_, static_cast<int>(application::CommandSearchDomain::scene));
  group->addButton(tools_domain_, static_cast<int>(application::CommandSearchDomain::tools));
  all_domain_->setChecked(true);
  connect(group, &QButtonGroup::idClicked, this, [this](int id) {
    domain_ = static_cast<application::CommandSearchDomain>(id);
    refreshResults();
  });
  row->addWidget(all_domain_);
  row->addWidget(scene_domain_);
  row->addWidget(tools_domain_);
  row->addStretch(1);
  return row;
}

QHBoxLayout* CommandSearchPopup::makeScopeFilters() {
  auto* row = new QHBoxLayout;
  row->setContentsMargins(0, 0, 0, 0);
  row->addWidget(filterLabel(QStringLiteral("SCENE SCOPE")));
  all_artboards_ = filterButton(QStringLiteral("All artboards"),
                                QStringLiteral("Include every artboard"));
  current_artboard_ = filterButton(QStringLiteral("Current artboard"),
                                   QStringLiteral("Limit scene results to the active artboard"));
  auto* group = new QButtonGroup(this);
  group->setExclusive(true);
  group->addButton(all_artboards_,
                   static_cast<int>(application::CommandSearchScope::all_artboards));
  group->addButton(current_artboard_,
                   static_cast<int>(application::CommandSearchScope::current_artboard));
  current_artboard_->setChecked(true);
  connect(group, &QButtonGroup::idClicked, this, [this](int id) {
    scope_ = static_cast<application::CommandSearchScope>(id);
    refreshResults();
  });
  row->addWidget(all_artboards_);
  row->addWidget(current_artboard_);
  row->addStretch(1);
  return row;
}

QHBoxLayout* CommandSearchPopup::makeTypeAndSortControls() {
  auto* row = new QHBoxLayout;
  row->setContentsMargins(0, 0, 0, 0);
  row->addWidget(filterLabel(QStringLiteral("TYPE")));
  type_filter_ = new CommandSearchComboBox(this);
  type_filter_->setProperty("commandSearchControl", true);
  type_filter_->setAccessibleName(QStringLiteral("Filter command search by type"));
  type_filter_->setMinimumWidth(190);
  type_filter_->addItem(QStringLiteral("All types"), QString{});
  connect(type_filter_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (index < 0) return;
    type_path_ = type_filter_->itemData(index).toString().toStdString();
    refreshResults();
  });
  row->addWidget(type_filter_, 1);
  row->addSpacing(8);
  row->addWidget(filterLabel(QStringLiteral("SORT BY")));
  sort_filter_ = new CommandSearchComboBox(this);
  sort_filter_->setProperty("commandSearchControl", true);
  sort_filter_->setAccessibleName(QStringLiteral("Sort command search results"));
  sort_filter_->addItem(QStringLiteral("Most used"),
                        static_cast<int>(application::CommandSearchSort::most_used));
  sort_filter_->addItem(QStringLiteral("Last used"),
                        static_cast<int>(application::CommandSearchSort::last_used));
  sort_filter_->addItem(QStringLiteral("Name"),
                        static_cast<int>(application::CommandSearchSort::name));
  connect(sort_filter_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (index < 0) return;
    sort_ = static_cast<application::CommandSearchSort>(
        sort_filter_->itemData(index).toInt());
    refreshResults();
  });
  row->addWidget(sort_filter_);
  return row;
}

QLabel* CommandSearchPopup::filterLabel(const QString& text) {
  auto* label = new QLabel(text, this);
  label->setObjectName(QStringLiteral("commandSearchFilterLabel"));
  label->setMinimumWidth(82);
  return label;
}

QPushButton* CommandSearchPopup::filterButton(const QString& text, const QString& accessible_name) {
  auto* button = new QPushButton(text, this);
  button->setCheckable(true);
  button->setProperty("commandSearchFilter", true);
  button->setAccessibleName(accessible_name);
  return button;
}

void CommandSearchPopup::refreshTypeChoices() {
  if (!type_filter_) return;
  QSet<QString> available;
  for (const auto& entry : entries_) {
    const auto& candidate = entry.candidate;
    if (domain_ == application::CommandSearchDomain::scene &&
        candidate.kind != application::CommandSearchKind::scene) continue;
    if (domain_ == application::CommandSearchDomain::tools &&
        candidate.kind != application::CommandSearchKind::tool) continue;
    if (candidate.kind == application::CommandSearchKind::scene &&
        scope_ == application::CommandSearchScope::current_artboard &&
        candidate.artboard_key != active_artboard_key_) continue;
    if (!candidate.type_path.empty())
      available.insert(QString::fromStdString(candidate.type_path));
  }
  QStringList ordered(available.begin(), available.end());
  ordered.sort(Qt::CaseInsensitive);
  const QString current = QString::fromStdString(type_path_);
  const QSignalBlocker blocked(type_filter_);
  type_filter_->clear();
  type_filter_->addItem(QStringLiteral("All types"), QString{});
  for (const auto& type : ordered) type_filter_->addItem(type, type);
  const int selected = current.isEmpty() ? 0 : type_filter_->findData(current);
  if (selected >= 0) type_filter_->setCurrentIndex(selected);
  else {
    type_path_.clear();
    type_filter_->setCurrentIndex(0);
  }
}

void CommandSearchPopup::clearPreview() {
  if (!preview_source_ || *preview_source_ >= entries_.size()) {
    preview_source_.reset();
    return;
  }
  auto callback = entries_[*preview_source_].preview;
  preview_source_.reset();
  if (callback) callback(false);
}

void CommandSearchPopup::previewItem(QTreeWidgetItem* item) {
  if (!item || item->isDisabled() || !item->data(0, Qt::UserRole).isValid()) {
    clearPreview();
    return;
  }
  const auto source = static_cast<std::size_t>(
      item->data(0, Qt::UserRole).toULongLong());
  if (source >= entries_.size() ||
      entries_[source].candidate.kind != application::CommandSearchKind::scene ||
      !entries_[source].preview) {
    clearPreview();
    return;
  }
  if (preview_source_ && *preview_source_ == source) return;
  clearPreview();
  preview_source_ = source;
  entries_[source].preview(true);
}

void CommandSearchPopup::moveCurrent(int delta) {
  flushResults();
  if (!isVisible()) {
    showAnchored();
    refreshResults();
  }
  const int count = results_->topLevelItemCount();
  if (count <= 0) return;
  int row = results_->indexOfTopLevelItem(results_->currentItem());
  row = std::clamp(row + delta, 0, count - 1);
  auto* item = results_->topLevelItem(row);
  while (item && item->isDisabled() && row + delta >= 0 && row + delta < count) {
    row += delta;
    item = results_->topLevelItem(row);
  }
  if (item && !item->isDisabled()) {
    results_->setCurrentItem(item);
    results_->scrollToItem(item);
    previewItem(item);
  }
}

std::optional<std::size_t> CommandSearchPopup::currentSource() const {
auto* item = results_->currentItem();
if (!item || item->isDisabled()) return std::nullopt;
const auto source = static_cast<std::size_t>(
item->data(0, Qt::UserRole).toULongLong());
if (source >= entries_.size()) return std::nullopt;
return source;
}

bool CommandSearchPopup::currentIsTool() const {
const auto source = currentSource();
return source && entries_[*source].candidate.kind ==
application::CommandSearchKind::tool;
}

void CommandSearchPopup::toggleCurrentStar() {
  const auto source = currentSource();
  if (!source || entries_[*source].candidate.kind !=
                     application::CommandSearchKind::tool)
    return;
  const QString key = QString::fromStdString(entries_[*source].candidate.key);
  if (starred_tools_.contains(key)) starred_tools_.remove(key);
  else starred_tools_.insert(key);
  QStringList saved;
  saved.reserve(starred_tools_.size());
  for (const auto& starred : starred_tools_) saved.push_back(starred);
  saved.sort(Qt::CaseSensitive);
  QSettings{}.setValue(QStringLiteral("commandSearch/starredTools"), saved);
  refreshResults();
}

void CommandSearchPopup::activateCurrent() {
  const auto source = currentSource();
  if (!source || !entries_[*source].candidate.enabled) return;
  auto activation = entries_[*source].activate;
  dismiss(true);
  if (activation) activation();
}

void CommandSearchPopup::dismiss(bool clear_query) {
  refresh_debounce_.stop();
  dismissing_ = true;
  search_session_active_ = false;
  clearPreview();
  hide();
  if (visibility_changed_) visibility_changed_(false);
  if (clear_query) query_.clear();
  dismissing_ = false;
}

}  // namespace vecto::ui::windows
