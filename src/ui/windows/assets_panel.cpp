#include "assets_panel.hpp"
#include "native_asset_controller.hpp"
#include "asset_tag_controller.hpp"
#include "assets_panel_filter.hpp"
#include "assets_panel_facets.hpp"
#include "file_browser_dialog.hpp"
#include "file_thumbnails.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"
#include "vecto/core/editor.hpp"

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QMimeData>
#include <QtCore/QSettings>
#include <QtCore/QSignalBlocker>
#include <QtCore/QSortFilterProxyModel>
#include <QtCore/QStandardPaths>
#include <QtCore/QUrl>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDropEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QShortcut>
#include <QtGui/QStandardItemModel>
#include <QtGui/QWheelEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QFormLayout>
#include "product_dialog.hpp"
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListView>
#include <QtWidgets/QMenu>
#include <QtWidgets/QStyledItemDelegate>
#include <QtWidgets/QSlider>
#include <QtWidgets/QStylePainter>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>

namespace vecto::ui::windows {
namespace {
using namespace asset_panel_detail;
constexpr std::array thumbnail_sizes{32, 48, 64, 96, 128, 172, 256};

class AssetListView final : public QListView {
 public:
  using QListView::QListView;
 protected:
  void mousePressEvent(QMouseEvent* event) override {
    const auto index = indexAt(event->position().toPoint());
    range_click_ = false;
    if (event->button() == Qt::LeftButton && index.isValid()) {
      if (event->modifiers().testFlag(Qt::ShiftModifier)) {
        if (!anchor_.isValid()) anchor_ = currentIndex().isValid() ? currentIndex() : index;
        // Shift selects a logical range, including items between wrapped grid rows.
        const auto first = model()->index(std::min(anchor_.row(), index.row()), 0);
        const auto last = model()->index(std::max(anchor_.row(), index.row()), 0);
        const auto flags = event->modifiers().testFlag(Qt::ControlModifier) ?
            QItemSelectionModel::Select : QItemSelectionModel::ClearAndSelect;
        selectionModel()->select(QItemSelection(first, last), flags);
        selectionModel()->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
        range_click_ = true;
        event->accept();
        return;
      }
      anchor_ = index;
    }
    QListView::mousePressEvent(event);
  }
  void mouseMoveEvent(QMouseEvent* event) override {
    if (range_click_) { event->accept(); return; }
    QListView::mouseMoveEvent(event);
  }
  void mouseReleaseEvent(QMouseEvent* event) override {
    if (range_click_ && event->button() == Qt::LeftButton) { range_click_ = false; event->accept(); return; }
    QListView::mouseReleaseEvent(event);
  }
 private:
  QPersistentModelIndex anchor_;
  bool range_click_{};
};

class AssetSizeSlider final : public QSlider {
 public:
  explicit AssetSizeSlider(QWidget* parent) : QSlider(Qt::Horizontal, parent) { setMinimumHeight(30); }
 protected:
  void mousePressEvent(QMouseEvent* event) override {
    QStyleOptionSlider option;
    initStyleOption(&option);
    const auto handle = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this);
    if (event->button() != Qt::LeftButton || event->buttons() != Qt::LeftButton || handle.contains(event->position().toPoint())) {
      QSlider::mousePressEvent(event);
      return;
    }
    int nearest = minimum();
    QPoint center;
    auto distance = std::numeric_limits<qreal>::max();
    for (int step = minimum(); step <= maximum(); ++step) {
      option.sliderPosition = step;
      const auto candidate = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this).center();
      const auto gap = std::abs(event->position().x() - candidate.x());
      if (gap < distance) { nearest = step; center = candidate; distance = gap; }
    }
    setValue(nearest);
    // Start Qt's normal thumb drag at the chosen tick, not its repeating page-step action.
    QMouseEvent press(event->type(), QPointF(center), QPointF(mapToGlobal(center)), event->button(),
        event->buttons(), event->modifiers(), event->pointingDevice());
    QSlider::mousePressEvent(&press);
    event->accept();
  }
  void paintEvent(QPaintEvent*) override {
    QStyleOptionSlider option;
    initStyleOption(&option);
    option.subControls = QStyle::SC_SliderGroove | QStyle::SC_SliderHandle;
    if (isSliderDown()) { option.activeSubControls = QStyle::SC_SliderHandle; option.state |= QStyle::State_Sunken; }
    QStylePainter painter(this);
    painter.drawComplexControl(QStyle::CC_Slider, option);
    const auto groove = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderGroove, this);
    painter.setPen(theme_color(QColor("#797A75")));
    for (int step = minimum(); step <= maximum(); ++step) {
      option.sliderPosition = step;
      const auto handle = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this);
      const int x = handle.center().x(), y = groove.center().y() + 9;
      painter.drawLine(x, y, x, y + 4);
    }
  }
};

std::filesystem::path path_of(const QString& value) {
  const auto bytes = value.toUtf8();
  return std::filesystem::path(std::u8string(bytes.begin(), bytes.end()));
}
QString text_of(const std::filesystem::path& value) {
  const auto bytes = value.u8string();
  return QString::fromUtf8(reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size()));
}
std::filesystem::path default_directory() {
  auto path = qEnvironmentVariable("VECTO_ASSET_LIBRARY_PATH");
  if (path.isEmpty()) path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/asset-library";
  return path_of(path);
}

class AssetModel final : public QStandardItemModel {
 public:
  explicit AssetModel(QObject* parent) : QStandardItemModel(parent) {}
  QStringList mimeTypes() const override { return {kLibraryAssetMime}; }
  Qt::DropActions supportedDragActions() const override { return Qt::CopyAction; }
  QMimeData* mimeData(const QModelIndexList& indexes) const override {
    if (indexes.size() != 1 || !indexes.front().isValid()) return nullptr;
    const auto& index = indexes.front();
    if (index.data(KindRole).toInt() == 2 || !index.data(AvailableRole).toBool()) return nullptr;
    return make_asset_drag_mime({index.data(IdentityRole).toString().toStdString(), index.data().toString().toStdString(),
        path_of(index.data(FileRole).toString()), path_of(index.data(ResourceRole).toString())});
  }
};

class AssetDelegate final : public QStyledItemDelegate {
 public:
  AssetDelegate(FileThumbnails* thumbnails, std::function<void(const QModelIndex&)> inspect, QObject* parent)
      : QStyledItemDelegate(parent), thumbnails_(thumbnails), inspect_(std::move(inspect)) {}
  int side{96};
  QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return {side + 20, side + 46}; }
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    inspect_(index);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    const auto cell = option.rect.adjusted(2, 2, -2, -2);
    painter->setPen(Qt::NoPen);
    painter->setBrush(theme_color(QColor(option.state.testFlag(QStyle::State_Selected) ? "#493729" : "#20211E")));
    const qreal cell_radius = ui_corner_radius(5, option.widget);
    painter->drawRoundedRect(cell, cell_radius, cell_radius);
    const QRect area(cell.x() + 8, cell.y() + 6, cell.width() - 16, side);
    const auto preview = thumbnails_->thumbnail(QFileInfo(index.data(FileRole).toString()),
        static_cast<int>(side * painter->device()->devicePixelRatioF()), index.data(ResourceRole).toString());
    if (!preview.isNull()) {
      const QSize fitted = preview.size().scaled(area.size(), Qt::KeepAspectRatio);
      painter->drawPixmap(QRect(area.center() - QPoint(fitted.width() / 2, fitted.height() / 2), fitted), preview);
    } else {
      const int icon_side = std::clamp(side / 2, 24, 64);
      ui_icon(index.data(KindRole).toInt() == 2 ? u"file" : u"image", {icon_side, icon_side}).paint(painter,
          QRect(area.center() - QPoint(icon_side / 2, icon_side / 2), QSize(icon_side, icon_side)));
    }
    if (index.data(FavoriteRole).toBool()) ui_icon(u"star", {16, 16}).paint(painter, QRect(cell.right() - 20, cell.top() + 4, 16, 16));
    if (!index.data(AvailableRole).toBool())
      ui_icon(u"circle-alert", {18, 18}).paint(painter, QRect(cell.left() + 4, cell.top() + 4, 18, 18));
    const int variants = index.data(VariantCountRole).toInt();
    const auto inspected = index.data(InspectionRole);
    QString state;
    if (inspected.isValid()) {
      switch (inspected.value<FilePreview>().state) {
        case FilePreview::State::ready: break;
        case FilePreview::State::unavailable: state = "Unavailable"; break;
        case FilePreview::State::unsupported: state = "Unsupported"; break;
        case FilePreview::State::failed: state = "Failed"; break;
      }
    } else if (index.data(InspectionPendingRole).toBool()) state = "Indexing…";
    if (!state.isEmpty()) {
      painter->setPen(theme_color("#A0A09A"));
      painter->drawText(area, Qt::AlignHCenter | Qt::AlignBottom, state);
    }
    if (variants > 1) {
      const auto count = QString::number(variants);
      const QRect badge(cell.left() + 4, cell.top() + 4, painter->fontMetrics().horizontalAdvance(count) + 12, 20);
      painter->setBrush(theme_color(QColor("#353631")));
      const qreal badge_radius = ui_corner_radius(4, option.widget);
      painter->drawRoundedRect(badge, badge_radius, badge_radius);
      painter->setPen(theme_color(QColor("#EEEEEE")));
      painter->drawText(badge, Qt::AlignCenter, count);
    }
    painter->setPen(theme_color(QColor(index.data(AvailableRole).toBool() ? "#EEEEEE" : "#A0A09A")));
    const auto label = painter->fontMetrics().elidedText(index.data().toString(), Qt::ElideRight, cell.width() - 12);
    painter->drawText(cell.adjusted(6, side + 10, -6, -4), Qt::AlignHCenter | Qt::AlignTop, label);
    painter->restore();
  }
 private:
  FileThumbnails* thumbnails_;
  std::function<void(const QModelIndex&)> inspect_;
};
}  // namespace
std::filesystem::path asset_library_directory() { return default_directory(); }

AssetsPanel::AssetsPanel(Place place, QWidget* parent, std::filesystem::path directory, Capture capture,
    StatusMessage status_message)
    : QWidget(parent), library_(directory.empty() ? default_directory() : std::move(directory)),
      place_(std::move(place)), capture_(std::move(capture)), status_message_(std::move(status_message)) {
  setObjectName("AssetsPanel");
  setAcceptDrops(true);
  setStyleSheet(QStringLiteral("QListView#AssetLibraryItems{background:#161715;border:0;border-radius:6px;outline:0;}") +
                standard_scrollbar_theme());
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(4, 4, 4, 4);
  layout->setSpacing(4);
  auto* bar = new QHBoxLayout;
  bar->setSpacing(4);
  const auto button = [&](QHBoxLayout* row, QStringView icon, const QString& tip, const char* name) {
    auto* result = new QToolButton(this);
    result->setAutoRaise(true);
    result->setObjectName(QString::fromLatin1(name));
    set_icon_button(result, icon, tip, {18, 18});
    row->addWidget(result);
    return result;
  };
  import_ = button(bar, u"plus", "Import SVGs, images or Vecto templates", "AssetLibraryImport");
  save_ = button(bar, u"save", "Save current document as a reusable template", "AssetLibrarySaveTemplate");
  search_ = new QLineEdit(this);
  search_->setObjectName("AssetLibrarySearch");
  search_->setPlaceholderText("Search assets, tags, libraries…");
  search_->setAccessibleName("Search assets");
  search_->setClearButtonEnabled(true);
  search_->setMinimumWidth(60);
  bar->addWidget(search_, 1);
  reload_ = button(bar, u"rotate-cw", "Refresh library", "AssetLibraryRefresh");
  layout->addLayout(bar);
  initialize_folders(layout);
  initialize_filters(layout);
  initialize_results(layout);
  initialize_tagging(bar);
  auto* actions = new QHBoxLayout;
  place_button_ = button(actions, u"download", "Place asset · Shift: child · Alt: parent · Ctrl: sibling", "AssetLibraryPlace");
  place_button_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  organize_ = button(actions, u"folder", "Edit collections, categories and tags", "AssetLibraryOrganize");
  favorite_ = button(actions, u"star", "Add to favorites", "AssetLibraryFavorite");
  favorite_->setCheckable(true);
  rename_ = button(actions, u"pencil", "Rename asset (F2)", "AssetLibraryRename");
  remove_ = button(actions, u"trash-2", "Remove asset from library", "AssetLibraryRemove");
  actions->addStretch();
  layout->addLayout(actions);
  model_ = new AssetModel(this);
  filter_ = new AssetFilter(this);
  filter_->setSourceModel(model_);
  filter_->setSortCaseSensitivity(Qt::CaseInsensitive);
  filter_->sort(0);
  list_ = new AssetListView(this);
  list_->setObjectName("AssetLibraryItems");
  list_->setAccessibleName("Library assets");
  list_->setViewMode(QListView::IconMode);
  list_->setResizeMode(QListView::Adjust);
  list_->setMovement(QListView::Static);
  list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
  list_->setDragDropMode(QAbstractItemView::DragOnly);
  list_->setDefaultDropAction(Qt::CopyAction);
  list_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  list_->setUniformItemSizes(true);
  list_->setModel(filter_);
  thumbnails_ = new FileThumbnails(this, 2, FileThumbnails::Background::automatic_checkerboard);
  thumbnails_->updated = [this] { list_->viewport()->update(); };
  list_->setItemDelegate(new AssetDelegate(thumbnails_, [this](const QModelIndex& index) {
    const QPersistentModelIndex source(filter_->mapToSource(index));
    QTimer::singleShot(0, this, [this, source] { if (source.isValid()) request_artwork(source.row()); });
  }, list_));
  layout->addWidget(list_, 1);
  icon_style_ = new QComboBox(this);
  icon_style_->setObjectName("AssetLibraryIconStyle");
  icon_style_->setAccessibleName("Selected icon style and size");
  icon_style_->setToolTip("Choose the artwork used for this icon's preview, placement and drag");
  icon_style_->hide();
  layout->addWidget(icon_style_);
  connect(icon_style_, &QComboBox::currentIndexChanged, this, [this](int choice) {
    if (choice < 0) return;
    const auto id = icon_style_->itemData(choice).toString().toStdString();
    const auto found = asset_rows_.find(id);
    if (found == asset_rows_.end()) return;
    const auto source = model_->index(found->second, 0);
    static_cast<AssetFilter*>(filter_)->choose(source);
    list_->setCurrentIndex(filter_->mapFromSource(source));
    update_actions();
  });
  auto* size_bar = new QHBoxLayout;
  auto* size_icon = new QLabel(this);
  size_icon->setObjectName("AssetLibrarySizeIcon");
  size_icon->setPixmap(ui_icon(u"search", {14, 14}).pixmap({14, 14}));
  size_icon->setFixedWidth(24);
  size_icon->setAlignment(Qt::AlignCenter);
  size_icon->setToolTip("Thumbnail size");
  size_ = new AssetSizeSlider(this);
  size_->setObjectName("AssetLibraryThumbnailSize");
  size_->setAccessibleName("Asset thumbnail size");
  size_->setRange(0, static_cast<int>(thumbnail_sizes.size()) - 1);
  size_->setSingleStep(1);
  size_->setPageStep(1);
  size_->setTickPosition(QSlider::TicksBelow);
  size_->setTickInterval(1);
  size_icon->setBuddy(size_);
  size_bar->addWidget(size_icon);
  size_bar->addWidget(size_, 1);
  layout->addLayout(size_bar);
  initialize_artwork(layout);
  connect(size_, &QSlider::valueChanged, this, [this](int step) {
    set_thumbnail_side(thumbnail_sizes[static_cast<std::size_t>(step)]);
  });
  set_thumbnail_side(QSettings().value("assets/thumbnailSide", 96).toInt());
  list_->viewport()->installEventFilter(this);
  // Each refilter walks every row, so keystrokes refilter once typing pauses. Typing
  // emits textEdited before textChanged; programmatic text (filter chips, Clear
  // Filters, the clear button) refilters at once.
  search_debounce_.setSingleShot(true);
  search_debounce_.setInterval(60);
  connect(&search_debounce_, &QTimer::timeout, this, [this] { update_filters(); });
  connect(search_, &QLineEdit::textEdited, this, [this](const QString& text) {
    if (!text.isEmpty()) search_debounce_.start();
  });
  connect(search_, &QLineEdit::textChanged, this, [this] {
    if (!search_debounce_.isActive()) update_filters();
  });
  connect(collection_, &QComboBox::currentIndexChanged, this, [this] { update_filters(); });
  connect(favorites_only_, &QToolButton::toggled, this, [this] { update_filters(); });
  connect(list_->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { update_actions(); });
  connect(list_, &QListView::doubleClicked, this, [this] { place_selected(); });
  connect(import_, &QToolButton::clicked, this, [this] {
    import_files(run_file_browser_files(this, {.mode = FileBrowserMode::open_many,
        .title = "Import Assets", .filters = "Assets (*.vecto *.svg *.svgz *.png *.jpg *.jpeg *.exr *.tga *.dds *.tif *.tiff)"}));
  });
  connect(place_button_, &QToolButton::clicked, this, [this] { place_selected(); });
  connect(rename_, &QToolButton::clicked, this, [this] { rename_selected(); });
  connect(remove_, &QToolButton::clicked, this, [this] { remove_selected(); });
  connect(reload_, &QToolButton::clicked, this, [this] {
    const auto values = source_->values();
    scan_folders(values.size() == 1 ? values.front() : QString{}, true);
  });
  connect(save_, &QToolButton::clicked, this, [this] { request_template(); });
  connect(organize_, &QToolButton::clicked, this, [this] { organize_selected(); });
  connect(favorite_, &QToolButton::clicked, this, [this] { favorite_selected(); });
  const auto shortcut = [&](QKeySequence key, auto callback) {
    auto* action = new QShortcut(key, list_);
    action->setContext(Qt::WidgetShortcut);
    connect(action, &QShortcut::activated, this, callback);
  };
  shortcut(QKeySequence(Qt::Key_Space), [this] { open_preview(); });
  shortcut(QKeySequence(Qt::Key_Return), [this] { place_selected(); });
  shortcut(QKeySequence(Qt::Key_F2), [this] { rename_selected(); });
  shortcut(QKeySequence(Qt::Key_Delete), [this] { remove_selected(); });
  list_->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(list_, &QListView::customContextMenuRequested, this, [this](QPoint point) {
    if (work_.valid()) return;
    const auto index = list_->indexAt(point);
    if (!list_->selectionModel()->isSelected(index)) list_->setCurrentIndex(index);
    if (!selected()) return;
    QMenu menu(this);
    const bool pose = pose_asset(*selected());
    const bool character_template = character_template_asset(*selected());
    menu.addAction(pose ? "Apply Pose to Selection" : character_template ? "Add Template to Document"
        : selected()->is_template() && !selected()->is_native_selection() ? "Open Independent Copy" : "Place in Document", this,
        [this] { place_selected(); })->setEnabled(selected()->available && selected_assets().size() == 1);
    if (pose && native_) {
      menu.addAction("Apply Pose Mirrored", this, [this] { if (selected()) native_->apply_pose(*selected(), true); })
          ->setEnabled(selected()->available && selected_assets().size() == 1);
      menu.addAction("Place Posed Character", this, [this] { if (selected()) native_->insert(*selected(), core::CreationMode::normal); })
          ->setEnabled(selected()->available && selected_assets().size() == 1);
    }
    if (selected()->is_native_selection() && !pose && !character_template && native_)
      menu.addAction("Edit Asset", this, [this] { edit_selected_asset(); })->setEnabled(selected()->available && selected_assets().size() == 1);
    menu.addAction("Edit Categories and Tags…", this, [this] { organize_selected(); });
    menu.addAction("Generate AI Tags…", this, [this] { tagging_->tag_selection(); })
        ->setObjectName("AssetLibraryGenerateTags");
    menu.addAction(selected()->organization.favorite ? "Remove from Favorites" : "Add to Favorites", this, [this] { favorite_selected(); });
    menu.addAction("Rename…", this, [this] { rename_selected(); })->setEnabled(selected_assets().size() == 1);
    if (selected_assets().size() == 1 && selected()->folder_id.empty() && selected()->pack_id.empty())
      menu.addAction("Remove from Library…", this, [this] { remove_selected(); });
    menu.exec(list_->viewport()->mapToGlobal(point));
  });
  timer_.setInterval(30);
  connect(&timer_, &QTimer::timeout, this, [this] { poll(); });
  refresh_facets();
  update_filters();
}

AssetsPanel::~AssetsPanel() {
  delete tagging_;
  tagging_ = nullptr;
  stop_.request_stop();
  if (work_.valid()) work_.wait();
}

void AssetsPanel::set_thumbnail_side(int side) {
  side = std::clamp(side, thumbnail_sizes.front(), thumbnail_sizes.back());
  const auto nearest = std::ranges::min_element(thumbnail_sizes, [side](int first, int second) {
    return std::abs(first - side) < std::abs(second - side);
  });
  thumbnail_side_ = *nearest;
  static_cast<AssetDelegate*>(list_->itemDelegate())->side = thumbnail_side_;
  list_->setGridSize({thumbnail_side_ + 20, thumbnail_side_ + 46});
  list_->doItemsLayout();
  list_->viewport()->update();
  const QSignalBlocker blocked(size_);
  size_->setValue(static_cast<int>(nearest - thumbnail_sizes.begin()));
  size_->setToolTip(QString("%1 px · Ctrl+wheel also resizes thumbnails").arg(thumbnail_side_));
  QSettings().setValue("assets/thumbnailSide", thumbnail_side_);
}

bool AssetsPanel::eventFilter(QObject* watched, QEvent* event) {
  if (watched == list_->viewport() && event->type() == QEvent::Wheel) {
    auto* wheel = static_cast<QWheelEvent*>(event);
    if (wheel->modifiers().testFlag(Qt::ControlModifier)) {
      if (wheel->angleDelta().y()) size_->setValue(size_->value() + (wheel->angleDelta().y() > 0 ? 1 : -1));
      wheel->accept();
      return true;
    }
  }
  return QWidget::eventFilter(watched, event);
}

void AssetsPanel::start(std::function<QString(const application::AssetLibrary&, std::stop_token)> operation) {
  if (work_.valid()) return;
  stop_ = std::stop_source{};
  work_ = std::async(std::launch::async, [library = library_, operation = std::move(operation), stop = stop_.get_token()] {
    Result result;
    try { result.message = operation(library, stop); }
    catch (const std::exception& error) { result.message = QString::fromUtf8(error.what()); }
    result.assets = library.assets();
    result.folders = library.folders();
    result.packs = library.packs();
    result.pack_catalog = library.pack_catalog();
    return result;
  });
  timer_.start();
  update_actions();
}

void AssetsPanel::poll() {
  if (pack_active_) update_pack_dialog();
  if (folder_progress_) {
    std::vector<application::LibraryAsset> updates;
    { const std::lock_guard lock(folder_progress_->mutex); updates.swap(folder_progress_->pending); }
    for (const auto& asset : updates) upsert_asset(asset);
    if (!updates.empty()) { refresh_facets(); update_filters(); }
  }
  if (!work_.valid() || work_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
  timer_.stop();
  const auto* current = selected();
  const auto selected_id = current ? current->id : std::string{};
  const auto selection = selected_assets();
  try {
    auto result = work_.get();
    thumbnails_->cancel_pending();
    assets_.clear();
    asset_rows_.clear();
    model_->clear();
    folders_ = std::move(result.folders);
    packs_ = std::move(result.packs);
    pack_catalog_ = std::move(result.pack_catalog);
    if (pack_active_) pack_message_ = result.message;
    refresh_sources();
    for (const auto& asset : result.assets) upsert_asset(asset);
    refresh_collections();
    refresh_facets();
    update_filters();
    if (const auto found = asset_rows_.find(selected_id); found != asset_rows_.end())
      list_->setCurrentIndex(filter_->mapFromSource(model_->index(found->second, 0)));
    for (const auto& asset : selection) {
      if (const auto found = asset_rows_.find(asset.id); found != asset_rows_.end()) {
        const auto index = filter_->mapFromSource(model_->index(found->second, 0));
        if (index.isValid()) list_->selectionModel()->select(index, QItemSelectionModel::Select);
      }
    }
    if (folder_progress_) update_watches(folder_progress_->paths);
    report_status(result.message);
  } catch (const std::exception& error) {
    if (pack_active_) pack_message_ = QString::fromUtf8(error.what());
    report_status(QString::fromUtf8(error.what()));
  }
  folder_progress_.reset();
  pack_progress_.reset();
  pack_active_ = false;
  exchange_active_ = false;
  indexing_ = false;
  update_actions();
  if (scan_queued_) folder_debounce_.start();  // The debounced scan waits for idle work.
  if (tagging_) tagging_->catalog_changed();
  if (queued_operation_) start(std::exchange(queued_operation_, {}));
}

void AssetsPanel::upsert_asset(const application::LibraryAsset& asset) {
  const auto found = asset_rows_.find(asset.id);
  const bool added = found == asset_rows_.end();
  const int row = added ? static_cast<int>(assets_.size()) : found->second;
  if (added) { assets_.push_back(asset); asset_rows_.emplace(asset.id, row); }
  else assets_[static_cast<std::size_t>(row)] = asset;
  auto* item = added ? new QStandardItem : model_->item(row);
  item->setData(QVariant{}, InspectionRole);
  item->setData(false, InspectionPendingRole);
  item->setText(QString::fromStdString(asset.name));
  item->setData(QString::fromStdString(asset.name), NameRole);
  item->setData(text_of(asset.file), FileRole);
  item->setData(text_of(asset.resource_directory), ResourceRole);
  item->setData(QString::fromStdString(asset.id), IdentityRole);
  item->setData(QString::fromStdString(asset.pack_id.empty() ? asset.folder_id : "pack:" + asset.pack_id), FolderRole);
  item->setData(asset.available, AvailableRole);
  const auto collection = QString::fromStdString(asset.organization.collection);
  QStringList tags;
  for (const auto& tag : asset.organization.tags) tags.push_back(QString::fromStdString(tag));
  for (const auto& tag : application::accepted_asset_tags(asset.tagging)) tags.push_back(QString::fromStdString(tag));
  tags.removeDuplicates();
  item->setData(collection, CollectionRole);
  item->setData(tags, TagRole);
  QStringList categories;
  for (const auto& category : asset.categories) categories.push_back(QString::fromStdString(category));
  if (asset.is_provider_icon()) categories.push_back("Icons");
  categories.removeDuplicates();
  item->setData(categories, CategoryRole);
  const auto variant = QString::fromStdString(asset.variant);
  if (!variant.isEmpty()) item->setText(QString::fromStdString(asset.name) + " · " + variant);
  item->setData(variant, VariantRole);
  const auto provider_id = asset.attribution ? asset.attribution->release.id : asset.pack_id;
  item->setData(asset.variant_group.empty() ? QString{} : QString::fromStdString(provider_id + ":" + asset.variant_group), GroupRole);
  item->setData(asset.is_provider_icon(), ProviderRole);
  item->setData(asset.organization.favorite, FavoriteRole);
  const auto suffix = text_of(asset.file.extension()).toLower();
  const bool svg = suffix == ".svg" || suffix == ".svgz";
  QString provider;
  if (asset.attribution) provider = QString::fromStdString(asset.attribution->release.name);
  for (const auto& pack : packs_) if (pack.release.id == asset.pack_id) provider = QString::fromStdString(pack.release.name);
  const auto search_metadata = item->text() + ' ' + QString::fromStdString(asset.variant_group) + ' ' + variant + ' ' +
      QString::fromStdString(provider_id) + ' ' + provider + ' ' + collection + ' ' + tags.join(' ') + ' ' +
      categories.join(' ') + ' ' + (asset.is_template() ? "Native Vecto" : svg ? "Vectors" : "Images");
  auto search_file = text_of(asset.file.filename());
  for (const auto& folder : folders_) if (folder.id == asset.folder_id) {
    search_file = text_of(folder.path.filename() / asset.file.lexically_relative(folder.path));
    break;
  }
  item->setData(search_metadata + ' ' + text_of(asset.file), SearchRole);
  item->setData(search_metadata + ' ' + search_file, WordSearchRole);
  item->setData(asset.is_template() ? 2 : svg ? 0 : 1, KindRole);
  item->setDragEnabled(asset.available && (!asset.is_template() || asset.is_native_selection()));
  item->setData(asset.available ? "Available" : "Unavailable: reconnect the watched folder", Qt::AccessibleDescriptionRole);
  item->setToolTip(QString::fromStdString(asset.name) + "\n" + text_of(asset.file) +
      (variant.isEmpty() ? QString{} : "\nStyle / size: " + variant) +
      (asset.available ? QString{} : "\nUnavailable · Reconnect the source folder and rescan") +
      (asset.folder_id.empty() ? QString{} : "\nWatched in place · Source files are never changed") +
      (asset.pack_id.empty() ? QString{} : "\nInstalled icon pack · Source/license details in Manage Libraries") +
      (collection.isEmpty() ? QString{} : "\nCollection: " + collection) +
      (tags.isEmpty() ? QString{} : "\nTags: " + tags.join(", ")) +
      (categories.isEmpty() ? QString{} : "\nCategories: " + categories.join(", ")) +
      (svg ? "\nExternal SVG resources: " + text_of(asset.resource_directory) : QString{}) +
      (character_template_asset(asset) ? "\nAdds this character template to the document. With a defined character "
                                         "selected, its chains are also suggested for Accept or Discard." :
       asset.is_native_selection() ? "\nInserts independent editable hierarchies, animation and owned resources." :
       asset.is_template() ? "\nOpens an independent, unsaved document with editable content and animation." : ""));
  if (added) model_->appendRow(item);
}

void AssetsPanel::refresh() { scan_folders(); }

void AssetsPanel::report_status(const QString& message) {
  if (status_message_ && !message.isEmpty()) status_message_(message);
}

void AssetsPanel::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  refresh();
}

void AssetsPanel::import_files(const QStringList& files) {
  if (files.empty()) return;
  const auto collection = collection_->currentIndex() > 1 ? collection_->currentText().toStdString() : std::string{};
  start([files, collection](const auto& library, std::stop_token stop) {
    int imported = 0, failed = 0;
    QStringList errors;
    for (const auto& file : files) {
      if (stop.stop_requested()) break;
      try {
        const auto asset = library.import_file(path_of(file), stop);
        if (!collection.empty()) library.organize(asset.id, {collection, {}, false});
        ++imported;
      }
      catch (const std::exception& error) {
        if (++failed <= 3) errors.push_back(QFileInfo(file).fileName() + ": " + QString::fromUtf8(error.what()));
      }
    }
    return QString("Imported %1 assets%2").arg(imported).arg(failed ? QString(" · %1 failed\n").arg(failed) + errors.join('\n') : QString{});
  });
}

const application::LibraryAsset* AssetsPanel::selected() const {
  const auto index = filter_->mapToSource(list_->currentIndex());
  if (!index.isValid() || static_cast<std::size_t>(index.row()) >= assets_.size()) return nullptr;
  return &assets_[static_cast<std::size_t>(index.row())];
}

void AssetsPanel::update_actions() {
  const bool idle = !work_.valid();
  const auto* asset = selected();
  const auto selection = selected_assets();
  const bool single = selection.size() == 1;
  import_->setEnabled(idle);
  reload_->setEnabled(idle);
  save_->setEnabled(idle && static_cast<bool>(capture_));
  add_folder_->setEnabled(idle);
  list_->setDragEnabled((idle || indexing_) && single && asset && asset->available && (!asset->is_template() || asset->is_native_selection()));
  for (auto* button : {place_button_, rename_, remove_, organize_, favorite_}) button->setEnabled(idle && asset);
  organize_->setEnabled(idle && !selection.empty());
  favorite_->setEnabled(idle && !selection.empty());
  place_button_->setEnabled((idle || indexing_) && single && asset && asset->available);
  rename_->setEnabled(idle && single);
  remove_->setEnabled(idle && single && asset && asset->folder_id.empty() && asset->pack_id.empty());
  folder_options_->setEnabled(!pack_active_);
  const bool character_template = asset && character_template_asset(*asset);
  place_button_->setText(character_template ? "Add"
      : asset && asset->is_template() && !asset->is_native_selection() ? "Open Copy" : "Place");
  place_button_->setToolTip(character_template
      ? "Add the character template to this document; with a defined character selected, also suggest its chains"
      : asset && asset->is_template() && !asset->is_native_selection() ? "Open an independent, unsaved document" :
      "Place asset · Shift: child · Alt: parent · Ctrl: sibling");
  const bool all_favorite = !selection.empty() && std::ranges::all_of(selection, [](const auto& value) { return value.organization.favorite; });
  favorite_->setChecked(all_favorite);
  favorite_->setToolTip(all_favorite ? "Remove selected assets from favorites" : "Add selected assets to favorites");
  const QSignalBlocker blocked(icon_style_);
  const auto variants = static_cast<AssetFilter*>(filter_)->variants(list_->currentIndex());
  icon_style_->clear();
  for (const auto& index : variants) icon_style_->addItem("Style: " + index.data(VariantRole).toString(), index.data(IdentityRole));
  if (asset) icon_style_->setCurrentIndex(icon_style_->findData(QString::fromStdString(asset->id)));
  icon_style_->setVisible(single && list_->currentIndex().data(VariantCountRole).toInt() > 1);
  icon_style_->setEnabled((idle || indexing_) && variants.size() > 1);
  update_artwork();
  update_pack_dialog();
}

void AssetsPanel::refresh_collections() {
  const auto previous = collection_->currentText();
  const auto previous_index = collection_->currentIndex();
  QStringList names;
  for (const auto& asset : assets_) if (!asset.organization.collection.empty()) names.push_back(QString::fromStdString(asset.organization.collection));
  names.removeDuplicates(); names.sort(Qt::CaseInsensitive);
  const QSignalBlocker blocked(collection_);
  collection_->clear(); collection_->addItems({"All collections", "Unfiled"});
  collection_->addItems(names);
  const auto named_index = names.indexOf(previous);
  collection_->setCurrentIndex(previous_index < 2 ? std::max(0, previous_index) : named_index < 0 ? 0 : static_cast<int>(named_index) + 2);
}

void AssetsPanel::request_template() {
  if (work_.valid() || !capture_) return;
  if (const auto name = prompt_text(this, "Save Document Template",
          "Template name · Saves the entire editable document and animation", "Document template", "Save"))
    save_template(name->trimmed());
}

void AssetsPanel::save_template(const QString& name) {
  if (!capture_) return;
  try {
    // The document is captured when the user names it, even if a refresh started while
    // the naming dialog was open; the save then runs as soon as that refresh finishes.
    auto document = capture_();
    const auto collection = collection_->currentIndex() > 1 ? collection_->currentText().toStdString() : std::string{};
    auto operation = [document = std::move(document), name = name.toStdString(), collection](
        const application::AssetLibrary& library, std::stop_token stop) {
      const auto asset = library.save_template(document, name, stop);
      if (!collection.empty()) library.organize(asset.id, {collection, {}, false});
      return QString("Saved template · Open Copy starts an independent document");
    };
    if (work_.valid()) queued_operation_ = std::move(operation);
    else start(std::move(operation));
  } catch (const std::exception& error) { report_status(QString::fromUtf8(error.what())); }
}

void AssetsPanel::place_selected() {
  const auto* asset = selected();
  if (!asset || selected_assets().size() != 1 || !asset->available || (work_.valid() && !indexing_) || !place_) return;
  const auto copy = *asset;  // Placement may enter a modal event loop.
  place_(copy, asset_creation_mode(QApplication::keyboardModifiers()));
}

void AssetsPanel::rename_selected() {
  const auto* asset = selected();
  if (!asset || selected_assets().size() != 1 || work_.valid()) return;
  const auto id = asset->id;
  const auto entered = prompt_text(this, "Rename Asset", "Asset name", QString::fromStdString(asset->name), "Rename");
  if (!entered) return;
  const auto name = entered->trimmed().toUtf8().toStdString();
  start([id, name](const auto& library, std::stop_token) { library.rename(id, name); return QString{}; });
}

void AssetsPanel::remove_selected() {
  const auto* asset = selected();
  if (!asset || selected_assets().size() != 1 || work_.valid() || !asset->folder_id.empty() || !asset->pack_id.empty()) return;
  const auto id = asset->id;
  const auto detail = asset->is_native_selection() ? "\nPlaced documents keep independent resources." : asset->is_template() ?
      "\nIts bundled image files will also be removed. Saved documents linked to those files will need relinking." :
      "\nPlaced artwork and the original source file are kept.";
  if (!confirm_action(this, "Remove Asset", "Remove “" + QString::fromStdString(asset->name) +
      "” from the library?" + detail, "Remove", ProductDialog::ButtonRole::destructive)) return;
  start([id](const auto& library, std::stop_token) { library.remove(id); return QString{}; });
}

void AssetsPanel::dragEnterEvent(QDragEnterEvent* event) {
  if (work_.valid() || !event->mimeData()->hasUrls()) return;
  for (const auto& url : event->mimeData()->urls())
    if (!url.isLocalFile() || !application::AssetLibrary::supports(path_of(url.toLocalFile()))) return;
  event->acceptProposedAction();
}

void AssetsPanel::dropEvent(QDropEvent* event) {
  if (work_.valid()) return;
  QStringList paths;
  for (const auto& url : event->mimeData()->urls()) {
    if (!url.isLocalFile() || !application::AssetLibrary::supports(path_of(url.toLocalFile()))) return;
    paths.push_back(url.toLocalFile());
  }
  import_files(paths);
  event->acceptProposedAction();
}
}  // namespace vecto::ui::windows
