#include "file_explorer_panel.hpp"

#include "file_address_bar.hpp"
#include "file_places_list.hpp"
#include "font_manager_platform.hpp"
#include "file_thumbnails.hpp"
#include "segmented_checkbox.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QHash>
#include <QtCore/QSettings>
#include <QtCore/QStandardPaths>
#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>
#include <QtGui/QFileSystemModel>
#include <QtGui/QGuiApplication>
#include <QtGui/QKeyEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QWheelEvent>
#include <QtWidgets/QButtonGroup>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListView>
#include <QtWidgets/QMenu>
#include "product_dialog.hpp"
#include <QtWidgets/QSplitter>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QStyledItemDelegate>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QTreeView>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <utility>

namespace vecto::ui::windows {

using namespace file_browser;

namespace {

const QString kFolderKey = QStringLiteral("fileExplorer/folder");
const QString kViewKey = QStringLiteral("fileExplorer/thumbnails");
const QString kSideKey = QStringLiteral("fileExplorer/thumbnailSize");
const QString kSplitterKey = QStringLiteral("fileExplorer/splitter");
constexpr int kMinSide = 48;
constexpr int kMaxSide = 256;

}  // namespace

// Tile painter for the thumbnails view: preview (or a large type icon) above an
// elided two-line name.
class ThumbnailDelegate final : public QStyledItemDelegate {
 public:
  ThumbnailDelegate(QFileSystemModel* model, FileThumbnails* thumbnails, QObject* parent)
      : QStyledItemDelegate(parent), model_(model), thumbnails_(thumbnails) {}

  int side = 96;

  static QSize tile(int side) { return {side + 20, side + 44}; }

  QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return tile(side); }

  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    const QRect cell = option.rect.adjusted(2, 2, -2, -2);
    const bool selected = option.state.testFlag(QStyle::State_Selected);
    if (selected || option.state.testFlag(QStyle::State_MouseOver)) {
      painter->setPen(Qt::NoPen);
      painter->setBrush(theme_color(QColor(selected ? "#493729" : "#262724"), option.widget));
      const qreal radius = ui_corner_radius(5, option.widget);
      painter->drawRoundedRect(cell, radius, radius);
    }
    const QRect area(cell.x() + (cell.width() - side) / 2, cell.y() + 6, side, side);
    const QFileInfo info = model_->fileInfo(index);
    const qreal dpr = painter->device()->devicePixelRatioF();
    const QPixmap preview = thumbnails_->thumbnail(info, static_cast<int>(side * dpr));
    if (!preview.isNull()) {
      const QSizeF fitted = QSizeF(preview.size()).scaled(QSizeF(area.size()), Qt::KeepAspectRatio);
      const QRectF target(area.x() + (area.width() - fitted.width()) / 2,
                          area.y() + (area.height() - fitted.height()) / 2, fitted.width(), fitted.height());
      painter->setPen(Qt::NoPen);
      painter->setBrush(theme_color(QColor("#20211E"), option.widget));
      const qreal radius = ui_corner_radius(3, option.widget);
      painter->drawRoundedRect(target.adjusted(-1, -1, 1, 1), radius, radius);
      painter->drawPixmap(target, preview, QRectF(preview.rect()));
    } else {
      const int icon_side = std::max(24, side / 2);
      painter->drawPixmap(QRect(area.center() - QPoint(icon_side / 2, icon_side / 2), QSize(icon_side, icon_side)),
                          type_icon(info, icon_side, dpr, option.widget));
    }
    const QRect text(cell.x() + 4, area.bottom() + 5, cell.width() - 8, cell.bottom() - area.bottom() - 6);
    const QFontMetrics metrics(option.font);
    const QString name = metrics.elidedText(info.fileName(), Qt::ElideMiddle, text.width() * 2 - metrics.averageCharWidth() * 3);
    painter->setPen(theme_color(QColor(selected ? "#EEEEEE" : "#C8CAC4"), option.widget));
    painter->setFont(option.font);
    painter->drawText(text, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWrapAnywhere, name);
    painter->restore();
  }

 private:
  QPixmap type_icon(const QFileInfo& info, int size, qreal dpr, const QWidget* widget) const {
    QStringView name = u"file";
    QByteArray color = QByteArrayLiteral("#8A8C86");
    const QString suffix = info.suffix().toLower();
    if (info.isDir()) {
      name = u"folder";
      color = QByteArrayLiteral("#C9955E");
    } else if (suffix == QStringLiteral("vecto")) {
      name = u"file-text";
      color = QByteArrayLiteral("#E48A3A");
    } else if (FileThumbnails::supported(info)) {
      name = u"image";
    }
    if (!info.isDir()) color = theme_ink_color(QColor(QString::fromLatin1(color)), widget).name().toLatin1();
    const QString key = QStringLiteral("%1|%2|%3|%4").arg(name).arg(size).arg(dpr).arg(QString::fromLatin1(color));
    auto found = icons_.find(key);
    if (found == icons_.end()) {
      if (icons_.size() >= 128) icons_.clear();
      found = icons_.insert(key, ui_icon_pixmap(name, {size, size}, color, dpr));
    }
    return *found;
  }

  QFileSystemModel* model_;
  FileThumbnails* thumbnails_;
  mutable QHash<QString, QPixmap> icons_;
};

FileExplorerPanel::FileExplorerPanel(Callbacks callbacks, QWidget* parent)
    : QWidget(parent), callbacks_(std::move(callbacks)) {
  setObjectName(QStringLiteral("FileExplorerPanel"));
  build();
  const QSettings settings;
  set_thumbnail_side(settings.value(kSideKey, 96).toInt());
  set_thumbnail_mode(settings.value(kViewKey, false).toBool());
  splitter_->restoreState(settings.value(kSplitterKey).toByteArray());
  QString folder = settings.value(kFolderKey).toString();
  if (folder.isEmpty() || !QFileInfo(folder).isDir()) {
    folder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (!QFileInfo(folder).isDir()) folder = QDir::homePath();
  }
  document_changed();
  places_->rebuild();
  pending_folder_ = folder;
}

FileExplorerPanel::~FileExplorerPanel() {
  QSettings settings;
  settings.setValue(kSplitterKey, splitter_->saveState());
}

QToolButton* FileExplorerPanel::tool_button(QStringView icon, const QString& tip) {
  auto* button = new QToolButton(this);
  button->setAutoRaise(true);
  set_icon_button(button, icon, tip, {18, 18});
  return button;
}

void FileExplorerPanel::build() {
  setStyleSheet(QStringLiteral(
      "QTreeView#FileExplorerFiles,QListView#FileExplorerThumbnails{background:#161715;border:0;"
      "border-radius:6px;outline:0;}"
      "QTreeView#FileExplorerFiles::item{padding:3px 2px;}"
      "QTreeView#FileExplorerFiles::item:selected{background:#493729;color:#EEEEEE;}"
      "QListView#FileExplorerThumbnails::item,QListView#FileExplorerThumbnails::item:selected,"
      "QListView#FileExplorerThumbnails::item:hover{background:transparent;border:0;}") +
      standard_scrollbar_theme());
  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(4, 4, 4, 4);
  root->setSpacing(4);

  auto* bar = new QHBoxLayout;
  bar->setSpacing(4);
  back_ = tool_button(u"arrow-left", QStringLiteral("Back (Alt+Left)"));
  forward_ = tool_button(u"arrow-right", QStringLiteral("Forward (Alt+Right)"));
  up_ = tool_button(u"arrow-up", QStringLiteral("Parent folder (Alt+Up / Backspace)"));
  auto* reload = tool_button(u"rotate-cw", QStringLiteral("Refresh (F5)"));
  search_ = new QLineEdit(this);
  search_->setObjectName(QStringLiteral("FileExplorerFilter"));
  search_->setPlaceholderText(QStringLiteral("Filter"));
  search_->setAccessibleName(QStringLiteral("Filter files"));
  search_->setClearButtonEnabled(true);
  search_->setMinimumWidth(60);
  bookmark_ = tool_button(u"bookmark-plus", QStringLiteral("Bookmark this folder"));
  bookmark_->setCheckable(true);
  // Joined Details | Thumbnails pair; only the group's outer corners round.
  auto* details = new SegmentedCheckBox(QString{}, SegmentedCheckBox::Edge::left, this);
  details->setIconName(QStringLiteral("list"));
  details_mode_ = details;
  details_mode_->setToolTip(QStringLiteral("Details view"));
  auto* thumbnails = new SegmentedCheckBox(QString{}, SegmentedCheckBox::Edge::right, this);
  thumbnails->setIconName(QStringLiteral("layout-grid"));
  thumbnail_mode_ = thumbnails;
  thumbnail_mode_->setToolTip(QStringLiteral("Thumbnails view (Ctrl+wheel resizes)"));
  auto* modes = new QButtonGroup(this);
  modes->setExclusive(true);
  for (auto* button : {details_mode_, thumbnail_mode_}) modes->addButton(button);
  auto* view_modes = new QHBoxLayout;
  view_modes->setSpacing(0);
  view_modes->addWidget(details_mode_);
  view_modes->addWidget(thumbnail_mode_);
  for (auto* button : {back_, forward_, up_, reload}) bar->addWidget(button);
  bar->addWidget(search_, 1);
  bar->addWidget(bookmark_);
  bar->addLayout(view_modes);
  root->addLayout(bar);

  address_ = new FileAddressBar(this);
  root->addWidget(address_);

  splitter_ = new QSplitter(Qt::Horizontal, this);
  splitter_->setChildrenCollapsible(true);
  places_ = new FilePlacesList(splitter_);
  places_->setMinimumWidth(100);

  model_ = new QFileSystemModel(this);
  model_->setIconProvider(&icons_);
  model_->setReadOnly(true);
  model_->setFilter(QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Drives);
  model_->setNameFilterDisables(false);
  thumbnails_ = new FileThumbnails(this);
  delegate_ = new ThumbnailDelegate(model_, thumbnails_, this);

  views_ = new QStackedWidget(splitter_);
  details_ = new QTreeView(views_);
  details_->setObjectName(QStringLiteral("FileExplorerFiles"));
  details_->setAccessibleName(QStringLiteral("Files"));
  details_->setModel(model_);
  details_->setRootIsDecorated(false);
  details_->setItemsExpandable(false);
  details_->setUniformRowHeights(true);
  details_->setSortingEnabled(true);
  details_->sortByColumn(0, Qt::AscendingOrder);
  details_->setIconSize({16, 16});
  details_->hideColumn(2);
  details_->header()->setStretchLastSection(false);
  details_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  details_->header()->resizeSection(1, 72);
  details_->header()->resizeSection(3, 130);
  grid_ = new QListView(views_);
  grid_->setObjectName(QStringLiteral("FileExplorerThumbnails"));
  grid_->setAccessibleName(QStringLiteral("File thumbnails"));
  grid_->setModel(model_);
  grid_->setSelectionModel(details_->selectionModel());
  grid_->setViewMode(QListView::IconMode);
  grid_->setMovement(QListView::Static);
  grid_->setResizeMode(QListView::Adjust);
  grid_->setWrapping(true);
  grid_->setUniformItemSizes(true);
  grid_->setMouseTracking(true);
  grid_->setItemDelegate(delegate_);
  grid_->viewport()->installEventFilter(this);
  for (QAbstractItemView* view : {static_cast<QAbstractItemView*>(details_), static_cast<QAbstractItemView*>(grid_)}) {
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    view->setDragEnabled(true);
    view->setDragDropMode(QAbstractItemView::DragOnly);
    view->setDefaultDropAction(Qt::CopyAction);
    view->installEventFilter(this);
    connect(view, &QAbstractItemView::activated, this, [this](const QModelIndex& index) { activate(index); });
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(view, &QWidget::customContextMenuRequested, this, [this, view](QPoint at) { show_item_menu(view, at); });
  }
  views_->addWidget(details_);
  views_->addWidget(grid_);
  splitter_->addWidget(places_);
  splitter_->addWidget(views_);
  splitter_->setStretchFactor(1, 1);
  splitter_->setSizes({140, 320});
  root->addWidget(splitter_, 1);

  thumbnails_->updated = [this] { if (grid_->isVisible()) grid_->viewport()->update(); };
  address_->path_submitted = [this](const QString& path) {
    const QFileInfo info(path);
    if (info.isDir()) {
      navigate(path);
    } else if (info.isFile()) {
      navigate(info.absolutePath());
      const QModelIndex index = model_->index(info.absoluteFilePath());
      details_->setCurrentIndex(index);
      if (callbacks_.open_file) callbacks_.open_file(clean_path(info.absoluteFilePath()));
    } else {
      return false;
    }
    return true;
  };
  places_->navigate_requested = [this](const QString& folder) { navigate(folder); };
  places_->bookmarks_changed = [this] { update_bookmark_button(); };
  connect(back_, &QToolButton::clicked, this, [this] { step_history(-1); });
  connect(forward_, &QToolButton::clicked, this, [this] { step_history(1); });
  connect(up_, &QToolButton::clicked, this, [this] { go_up(); });
  connect(reload, &QToolButton::clicked, this, [this] { refresh(); });
  connect(bookmark_, &QToolButton::clicked, this, [this] { places_->toggle_bookmark(current_); });
  connect(details_mode_, &QAbstractButton::clicked, this, [this] { set_thumbnail_mode(false); });
  connect(thumbnail_mode_, &QAbstractButton::clicked, this, [this] { set_thumbnail_mode(true); });
  connect(search_, &QLineEdit::textChanged, this, [this] { apply_filter(); });
  // Directory listings load asynchronously; repaint tiles once they arrive.
  connect(model_, &QFileSystemModel::directoryLoaded, this, [this] { grid_->viewport()->update(); });
}

void FileExplorerPanel::set_thumbnail_mode(bool thumbnails) {
  views_->setCurrentWidget(thumbnails ? static_cast<QWidget*>(grid_) : details_);
  details_mode_->setChecked(!thumbnails);
  thumbnail_mode_->setChecked(thumbnails);
  QSettings().setValue(kViewKey, thumbnails);
}

void FileExplorerPanel::set_thumbnail_side(int side) {
  thumbnail_side_ = std::clamp(side, kMinSide, kMaxSide);
  delegate_->side = thumbnail_side_;
  grid_->setGridSize(ThumbnailDelegate::tile(thumbnail_side_));
  grid_->doItemsLayout();
  QSettings().setValue(kSideKey, thumbnail_side_);
}

void FileExplorerPanel::navigate(const QString& folder, bool record) {
  pending_folder_.clear();
  const QString target = clean_path(folder);
  if (!QFileInfo(target).isDir()) return;
  if (record && !same_path(target, current_)) {
    history_.erase(history_.begin() + (history_index_ + 1), history_.end());
    history_.push_back(target);
    history_index_ = static_cast<int>(history_.size()) - 1;
  }
  if (!same_path(target, current_)) thumbnails_->cancel_pending();
  current_ = target;
  const QModelIndex root = model_->setRootPath(target);
  details_->setRootIndex(root);
  grid_->setRootIndex(root);
  details_->clearSelection();
  address_->set_folder(target);
  places_->set_current_folder(target);
  back_->setEnabled(history_index_ > 0);
  forward_->setEnabled(history_index_ + 1 < static_cast<int>(history_.size()));
  up_->setEnabled(!QDir(target).isRoot());
  update_bookmark_button();
  QSettings().setValue(kFolderKey, target);
}

void FileExplorerPanel::document_changed() {
  const QString document = callbacks_.document_path ? callbacks_.document_path() : QString{};
  places_->set_document_folder(document.isEmpty() ? QString{} : clean_path(QFileInfo(document).absolutePath()));
}

void FileExplorerPanel::step_history(int delta) {
  const int next = history_index_ + delta;
  if (next < 0 || next >= static_cast<int>(history_.size())) return;
  history_index_ = next;
  navigate(history_[next], false);
}

void FileExplorerPanel::go_up() {
  QDir folder(current_);
  if (folder.cdUp()) navigate(folder.absolutePath());
}

void FileExplorerPanel::refresh() {
  places_->rebuild();
  navigate(current_, false);
}

void FileExplorerPanel::apply_filter() {
  const QString needle = search_->text().trimmed();
  model_->setNameFilters(needle.isEmpty() ? QStringList{} : QStringList{QStringLiteral("*%1*").arg(needle)});
}

void FileExplorerPanel::update_bookmark_button() {
  const bool marked = places_->bookmarked(current_);
  bookmark_->setChecked(marked);
  set_icon_button(bookmark_, marked ? u"bookmark" : u"bookmark-plus",
                  marked ? QStringLiteral("Remove bookmark") : QStringLiteral("Bookmark this folder"), {18, 18});
}

// Empty space targets the folder being shown.
void FileExplorerPanel::show_item_menu(QAbstractItemView* view, QPoint at) {
  const QModelIndex index = view->indexAt(at);
  if (index.isValid() && !view->selectionModel()->isSelected(index)) view->setCurrentIndex(index);
  const QString path = index.isValid() ? model_->filePath(index) : current_;
  if (path.isEmpty()) return;
#if defined(Q_OS_WIN)
  const QString label = QStringLiteral("Show in Explorer");
#elif defined(Q_OS_MACOS)
  const QString label = QStringLiteral("Reveal in Finder");
#else
  const QString label = QStringLiteral("Show in File Manager");
#endif
  QMenu menu(this);
  // Folders open themselves; files open their folder with the file selected.
  menu.addAction(ui_icon(u"folder-open", {16, 16}), label, this, [this, path] {
    QString error;
    if (QFileInfo(path).isDir()) {
      if (!QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
        show_message(this, DialogTone::warning, QStringLiteral("Show in file manager"),
                             QStringLiteral("The file manager could not open this folder."));
    } else if (!font_manager_internal::reveal_font_file(clean_path(path), &error)) {
      show_message(this, DialogTone::warning, QStringLiteral("Show in file manager"), error);
    }
  });
  menu.exec(view->viewport()->mapToGlobal(at));
}

void FileExplorerPanel::activate(const QModelIndex& index) {
  if (!index.isValid()) return;
  const QString path = model_->filePath(index);
  if (model_->isDir(index)) {
    navigate(path);
    return;
  }
  remember_folder(current_);
  if (callbacks_.open_file) callbacks_.open_file(clean_path(path));
}

void FileExplorerPanel::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  if (!pending_folder_.isEmpty()) navigate(std::exchange(pending_folder_, {}));
  document_changed();
}

bool FileExplorerPanel::eventFilter(QObject* watched, QEvent* event) {
  if (watched == grid_->viewport() && event->type() == QEvent::Wheel) {
    auto* wheel = static_cast<QWheelEvent*>(event);
    if (wheel->modifiers().testFlag(Qt::ControlModifier)) {
      const int steps = wheel->angleDelta().y() / 120;
      if (steps != 0) set_thumbnail_side(thumbnail_side_ + steps * 16);
      return true;
    }
  }
  // Navigation keys win over window shortcuts while a file view has focus.
  if ((watched == details_ || watched == grid_) &&
      (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
    auto* key = static_cast<QKeyEvent*>(event);
    const auto modifiers = key->modifiers() & ~Qt::KeypadModifier;
    const bool alt = modifiers == Qt::AltModifier;
    std::function<void()> action;
    if ((key->key() == Qt::Key_Backspace && modifiers == Qt::NoModifier) || (alt && key->key() == Qt::Key_Up))
      action = [this] { go_up(); };
    else if (alt && key->key() == Qt::Key_Left) action = [this] { step_history(-1); };
    else if (alt && key->key() == Qt::Key_Right) action = [this] { step_history(1); };
    else if (key->key() == Qt::Key_F5 && modifiers == Qt::NoModifier) action = [this] { refresh(); };
    if (action) {
      event->accept();
      if (event->type() == QEvent::KeyPress) action();
      return true;
    }
  }
  return QWidget::eventFilter(watched, event);
}

}  // namespace vecto::ui::windows
