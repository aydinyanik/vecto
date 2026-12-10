#include "brush_shelf.hpp"

#include "brush_panel.hpp"
#include "brush_thumbnail_store.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"
#include "../tablet_input.hpp"

#include <QtCore/QBuffer>
#include <QtCore/QSettings>
#include <QtCore/QTimer>
#include <QtGui/QHelpEvent>
#include <QtGui/QWheelEvent>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QLabel>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QStyledItemDelegate>
#include <QtWidgets/QToolTip>

#include <algorithm>

namespace vecto::ui::windows {
namespace {

constexpr int kTileWidth = 116;
constexpr int kShelfHeight = 48;
constexpr qsizetype kRecentLimit = 16;

// Every tile, including the pinned first item, uses the same single-line label
// and preview bounds. Tool-button padding must not clip the name at this height.
class ShelfDelegate final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override {
    return {kTileWidth, kShelfHeight};
  }

  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    auto tile = option;
    initStyleOption(&tile, index);
    const auto name = tile.text;
    const auto icon = tile.icon;
    tile.text.clear();
    tile.icon = {};
    const auto* style = tile.widget ? tile.widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &tile, painter, tile.widget);

    auto label = tile.rect.adjusted(6, 0, -6, -3);
    label.setTop(label.bottom() - tile.fontMetrics.height() + 1);
    auto preview = tile.rect.adjusted(5, 2, -5, 0);
    preview.setBottom(label.top() - 3);
    icon.paint(painter, preview, Qt::AlignCenter);
    painter->save();
    painter->setFont(tile.font);
    painter->setPen(tile.palette.color(QPalette::Text));
    painter->drawText(label, Qt::AlignCenter | Qt::TextSingleLine,
        tile.fontMetrics.elidedText(name, Qt::ElideRight, label.width()));
    painter->restore();
  }
};

class CurrentBrushTile final : public QAbstractButton {
 public:
  explicit CurrentBrushTile(QListWidget& list) : QAbstractButton(&list), list_(list) {
    setObjectName(QStringLiteral("BrushShelfCurrent"));
    setFixedSize(kTileWidth, kShelfHeight);
    setFocusPolicy(Qt::StrongFocus);
    connect(list.model(), &QAbstractItemModel::dataChanged, this, [this] { update(); });
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    if (!list_.count()) return;
    QStyleOptionViewItem option;
    option.initFrom(&list_);
    option.rect = rect();
    option.font = font();
    option.fontMetrics = fontMetrics();
    option.widget = &list_;
    option.state |= QStyle::State_Selected;
    option.state.setFlag(QStyle::State_MouseOver, underMouse());
    option.state.setFlag(QStyle::State_HasFocus, hasFocus());
    QPainter painter(this);
    list_.itemDelegate()->paint(&painter, option, list_.model()->index(0, 0));
  }

 private:
  QListWidget& list_;
};

class ShelfList final : public QListWidget {
 public:
  explicit ShelfList(QWidget* parent) : QListWidget(parent) {
    // Row zero belongs to this list, but is painted in a fixed leading margin
    // instead of scrolling with the remaining rows.
    setViewportMargins(kTileWidth, 0, 0, 0);
    current = new CurrentBrushTile(*this);
    scroll_timer_.setInterval(35);
    connect(&scroll_timer_, &QTimer::timeout, this, [this] {
      const int direction = drag_at_.x() < 20 ? -1 : drag_at_.x() > viewport()->width() - 20 ? 1 : 0;
      auto* bar = horizontalScrollBar();
      bar->setValue(bar->value() + direction * 12);
      viewport()->update();
    });
  }
  CurrentBrushTile* current{};
  std::function<void()> reordered;
  bool reorder_enabled{};

 protected:
  void wheelEvent(QWheelEvent* event) override {
    const auto pixels = event->pixelDelta();
    const auto angles = event->angleDelta();
    const int delta = !pixels.isNull() ? (pixels.x() ? pixels.x() : pixels.y()) :
        (angles.x() ? angles.x() : angles.y()) * kTileWidth / 120;
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta);
    event->accept();
  }

  void mousePressEvent(QMouseEvent* event) override {
    cancelDrag();
    if (reorder_enabled && event->button() == Qt::LeftButton) {
      if (const auto* item = itemAt(event->position().toPoint())) {
        dragged_ = item->data(Qt::UserRole).toString();
        drag_start_ = drag_at_ = event->position().toPoint();
      }
    }
    QListWidget::mousePressEvent(event);
  }

  void mouseMoveEvent(QMouseEvent* event) override {
    if (dragged_ && event->buttons().testFlag(Qt::LeftButton)) {
      drag_at_ = event->position().toPoint();
      if (dragging_ || (drag_at_ - drag_start_).manhattanLength() >= QApplication::startDragDistance()) {
        dragging_ = true;
        if (!scroll_timer_.isActive()) scroll_timer_.start();
        viewport()->update();
        event->accept();
        return;
      }
    }
    QListWidget::mouseMoveEvent(event);
  }

  void mouseReleaseEvent(QMouseEvent* event) override {
    if (dragging_ && event->button() == Qt::LeftButton) {
      drag_at_ = event->position().toPoint();
      int source = -1, destination = insertionRow();
      for (int i = 1; i < count(); ++i)
        if (item(i)->data(Qt::UserRole).toString() == *dragged_) source = i;
      cancelDrag();
      if (destination > source) --destination;
      if (source >= 1 && destination != source) {
        auto* moved = takeItem(source);
        insertItem(destination, moved);
        setCurrentItem(moved);
        if (reordered) reordered();
      }
      event->accept();
      return;
    }
    cancelDrag();
    QListWidget::mouseReleaseEvent(event);
  }

  void hideEvent(QHideEvent* event) override { cancelDrag(); QListWidget::hideEvent(event); }

  void paintEvent(QPaintEvent* event) override {
    QListWidget::paintEvent(event);
    if (!dragging_) return;
    const int row = insertionRow();
    const int x = row < count() ? visualItemRect(item(row)).left() :
        count() > 1 ? visualItemRect(item(count() - 1)).right() : 0;
    QPainter painter(viewport());
    painter.setPen(QPen(theme_color(QColor(QStringLiteral("#d6924e"))), 2));
    painter.drawLine(x, 3, x, height() - 3);
  }

 private:
  int insertionRow() const {
    const auto* target = itemAt(drag_at_);
    return target ? std::max(1, row(target) + (drag_at_.x() > visualItemRect(target).center().x() ? 1 : 0)) :
        drag_at_.x() < 0 ? 1 : count();
  }
  void cancelDrag() {
    dragged_.reset();
    dragging_ = false;
    scroll_timer_.stop();
    setState(QAbstractItemView::NoState);
    viewport()->update();
  }
  std::optional<QString> dragged_;
  QPoint drag_start_, drag_at_;
  QTimer scroll_timer_;
  bool dragging_{};
};

void show_preview(const QString& name, const QIcon& icon, const QString& hint,
                  const QPoint& global, QWidget* owner) {
  QByteArray bytes;
  QBuffer buffer(&bytes);
  buffer.open(QIODevice::WriteOnly);
  icon.pixmap(QSize(200, 78), owner->devicePixelRatioF()).save(&buffer, "PNG");
  QToolTip::showText(global, QStringLiteral("<b>%1</b><br><img src='data:image/png;base64,%2'><br>%3")
      .arg(name.toHtmlEscaped(), QString::fromLatin1(bytes.toBase64()), hint.toHtmlEscaped()), owner);
}

core::AppearanceEntry default_stroke() {
  core::AppearanceEntry stroke;
  stroke.kind = core::AppearanceEntryKind::stroke;
  // Stable identity avoids scheduling a thumbnail on every panel refresh.
  stroke.id = core::Uuid{};
  return stroke;
}

}  // namespace

struct BrushShelf::State {
  State(BrushPanel& source, std::function<void()> open) : panel(source), open_library(std::move(open)) {}
  BrushPanel& panel;
  std::function<void()> open_library;
  QStringList favorites, recent, shown_ids, shown_names;
  std::vector<core::AppearanceEntry> shown_strokes;
  std::optional<core::Uuid> current_id;
  QString current_name;
  QToolButton *recent_button{}, *favorites_button{}, *add{}, *previous{}, *next{};
  CurrentBrushTile* current{};
  ShelfList* list{};
  QLabel* empty{};
  QWidget* arrows{};
  bool favorites_mode{};
  qreal dpr{};
  std::uint64_t list_generation{};
};

BrushShelf::BrushShelf(BrushPanel& panel, std::function<void()> open_library, QWidget* parent)
    : QWidget(parent), state_(std::make_unique<State>(panel, std::move(open_library))) {
  setObjectName(QStringLiteral("BrushShelf"));
  setAccessibleName(QStringLiteral("Current, recent and favorite brushes"));
  setFixedHeight(kShelfHeight);
  // Authored in Dark; the shared adapter also handles live theme switches.
  set_themed_style_sheet(*this, QStringLiteral(
      "QWidget#BrushShelf{background:transparent;}"
      "QListWidget#BrushShelfList{background:transparent;border:0;outline:0;}"
      "QListWidget#BrushShelfList::item{border:0;border-radius:3px;padding:0;color:#d7dbd3;}"
      "QListWidget#BrushShelfList::item:hover{background:#373b32;}"
      "QListWidget#BrushShelfList::item:selected{background:#403b2e;}"
      "QLabel#BrushShelfEmpty{color:#999c92;background:transparent;}") + standard_scrollbar_theme());
  auto& s = *state_;
  const QSettings settings;
  s.favorites = settings.value(QStringLiteral("brushes/shelf/favorites")).toStringList();
  s.recent = settings.value(QStringLiteral("brushes/shelf/recent")).toStringList();
  s.favorites.removeDuplicates();
  s.recent.removeDuplicates();
  s.recent = s.recent.mid(0, kRecentLimit);
  s.favorites_mode = settings.value(QStringLiteral("brushes/shelf/favoritesMode"), false).toBool();

  auto* row = new QHBoxLayout(this);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(6);
  const auto button = [this](const char* name, QStringView icon, const QString& tooltip) {
    auto* result = new QToolButton(this);
    result->setObjectName(QString::fromLatin1(name));
    set_icon_button(result, icon, tooltip, {14, 14});
    result->setAutoRaise(true);
    result->setFixedSize(24, 24);
    return result;
  };
  const auto stack = [row](QWidget* top, QWidget* bottom) {
    auto* column = new QVBoxLayout;
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    column->addWidget(top);
    column->addWidget(bottom);
    row->addLayout(column);
  };
  s.recent_button = button("BrushShelfRecent", u"history", QStringLiteral("Recent brushes"));
  s.favorites_button = button("BrushShelfFavorites", u"star", QStringLiteral("Favorite brushes"));
  s.recent_button->setCheckable(true);
  s.favorites_button->setCheckable(true);
  stack(s.recent_button, s.favorites_button);
  connect(s.recent_button, &QToolButton::clicked, this, [this] { setFavoritesMode(false); });
  connect(s.favorites_button, &QToolButton::clicked, this, [this] { setFavoritesMode(true); });

  s.list = new ShelfList(this);
  s.current = s.list->current;
  s.current->installEventFilter(this);
  connect(s.current, &QAbstractButton::clicked, this, [this] { if (state_->open_library) state_->open_library(); });
  s.current->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(s.current, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
    const auto& state = *state_;
    const bool favorite = state.current_id && state.favorites.contains(QString::fromStdString(state.current_id->text()));
    QMenu menu(this);
    menu.addAction(favorite ? QStringLiteral("Remove from Favorites") :
        state.current_id ? QStringLiteral("Add to Favorites") : QStringLiteral("Save to Favorites…"), this,
        [this] { toggleCurrentFavorite(); });
    menu.exec(state.current->mapToGlobal(at));
  });
  s.list->setObjectName(QStringLiteral("BrushShelfList"));
  s.list->setAccessibleName(QStringLiteral("Recent brushes"));
  s.list->setItemDelegate(new ShelfDelegate(s.list));
  s.list->setFlow(QListView::LeftToRight);
  s.list->setWrapping(false);
  s.list->setWordWrap(false);
  s.list->setResizeMode(QListView::Adjust);
  s.list->setMovement(QListView::Snap);
  s.list->setIconSize({106, 26});
  s.list->setGridSize({kTileWidth, kShelfHeight});
  s.list->setSpacing(0);
  s.list->setFrameShape(QFrame::NoFrame);
  s.list->setMinimumWidth(0);
  s.list->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
  s.list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  s.list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  s.list->setSelectionMode(QAbstractItemView::SingleSelection);
  row->addWidget(s.list, 1);
  s.empty = new QLabel(s.list->viewport());
  s.empty->setObjectName(QStringLiteral("BrushShelfEmpty"));
  s.empty->setAttribute(Qt::WA_TransparentForMouseEvents);
  s.empty->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  s.list->viewport()->installEventFilter(this);
  ui::TabletInput::enable_mouse_capture(*s.list->viewport());
  connect(s.list, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
    state_->panel.selectBrush(core::Uuid{item->data(Qt::UserRole).toString().toStdString()});
  });
  connect(s.list, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
    state_->panel.selectBrush(core::Uuid{item->data(Qt::UserRole).toString().toStdString()});
  });
  s.list->reordered = [this] {
    auto& state = *state_;
    int row = 1;
    for (auto& id : state.favorites) {
      // The pinned brush keeps its stored position when the other favorites move.
      if (state.current_id && id.toStdString() == state.current_id->text()) continue;
      id = state.list->item(row++)->data(Qt::UserRole).toString();
    }
    persist();
    refresh();
  };
  s.list->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(s.list, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
    auto& state = *state_;
    const auto* item = state.list->itemAt(at);
    if (!item) return;
    const auto id = item->data(Qt::UserRole).toString();
    const bool favorite = state.favorites.contains(id);
    QMenu menu(this);
    menu.addAction(favorite ? QStringLiteral("Remove from Favorites") : QStringLiteral("Add to Favorites"), this,
        [this, id, favorite] {
          if (favorite) state_->favorites.removeAll(id); else state_->favorites.push_back(id);
          persist(); refresh();
        });
    menu.exec(state.list->viewport()->mapToGlobal(at));
  });

  s.add = button("BrushShelfAdd", u"plus", QStringLiteral("Open Brushes; right-click a shelf brush to favorite it"));
  row->addWidget(s.add);
  connect(s.add, &QToolButton::clicked, this, [this] { if (state_->open_library) state_->open_library(); });
  s.arrows = new QWidget(this);
  auto* arrow_layout = new QVBoxLayout(s.arrows);
  arrow_layout->setContentsMargins(0, 0, 0, 0);
  arrow_layout->setSpacing(0);
  s.previous = button("BrushShelfPrevious", u"chevron-left", QStringLiteral("Previous brushes"));
  s.next = button("BrushShelfNext", u"chevron-right", QStringLiteral("More brushes"));
  arrow_layout->addWidget(s.previous);
  arrow_layout->addWidget(s.next);
  row->addWidget(s.arrows);
  const auto scroll = [this](int direction) {
    auto* bar = state_->list->horizontalScrollBar();
    bar->setValue(bar->value() + direction * kTileWidth);
  };
  connect(s.previous, &QToolButton::clicked, this, [scroll] { scroll(-1); });
  connect(s.next, &QToolButton::clicked, this, [scroll] { scroll(1); });
  connect(s.list->horizontalScrollBar(), &QScrollBar::valueChanged, this, [this] { updateScrolling(); });
  connect(s.list->horizontalScrollBar(), &QScrollBar::rangeChanged, this, [this] { updateScrolling(); });
  setFavoritesMode(s.favorites_mode);
  hide();
}

BrushShelf::~BrushShelf() = default;

void BrushShelf::persist() {
  QSettings settings;
  settings.setValue(QStringLiteral("brushes/shelf/favorites"), state_->favorites);
  settings.setValue(QStringLiteral("brushes/shelf/recent"), state_->recent);
  settings.setValue(QStringLiteral("brushes/shelf/favoritesMode"), state_->favorites_mode);
}

void BrushShelf::recordBrushUse(std::optional<core::Uuid> preset) {
  if (preset) {
    const auto id = QString::fromStdString(preset->text());
    state_->recent.removeAll(id);
    state_->recent.prepend(id);
    state_->recent = state_->recent.mid(0, kRecentLimit);
    persist();
  }
  refresh();
}

void BrushShelf::setFavoritesMode(bool favorites) {
  auto& s = *state_;
  s.favorites_mode = favorites;
  s.recent_button->setChecked(!favorites);
  s.favorites_button->setChecked(favorites);
  s.add->setVisible(favorites);
  s.list->setAccessibleName(favorites ? QStringLiteral("Current and favorite brushes; drag favorites to reorder") :
      QStringLiteral("Current and recent brushes"));
  s.list->reorder_enabled = favorites;
  s.empty->setText(favorites ? QStringLiteral("Right-click a brush to keep a favorite") :
      QStringLiteral("Choose brushes in the library to build your recents"));
  persist();
  refresh();
  s.list->horizontalScrollBar()->setValue(0);
}

void BrushShelf::toggleCurrentFavorite() {
  const auto preset = state_->panel.saveDrawingPreset();
  if (preset) {
    const auto id = QString::fromStdString(preset->text());
    if (state_->favorites.contains(id)) state_->favorites.removeAll(id);
    else state_->favorites.push_back(id);
    persist();
  }
  refresh();
}

void BrushShelf::refresh() {
  if (isHidden()) return;
  auto& s = *state_;
  const auto& library = s.panel.library();
  const auto missing = [&library](const QString& id) {
    return !id.isEmpty() && !library.find(core::Uuid{id.toStdString()});
  };
  const auto removed_favorites = s.favorites.removeIf(missing);
  const auto removed_recent = s.recent.removeIf(missing);
  if (removed_favorites || removed_recent) persist();
  const auto dpr = devicePixelRatioF();
  const bool ratio_changed = s.dpr != dpr;
  s.dpr = dpr;
  s.current_id = s.panel.drawingPreset();
  const auto* preset = s.current_id ? library.find(*s.current_id) : nullptr;
  const auto stroke = preset ? preset->stroke : s.panel.drawingBrush().value_or(default_stroke());
  s.current_name = preset ? QString::fromStdString(preset->name) : s.current_id ?
      QStringLiteral("Default Brush") : QStringLiteral("Custom Brush");
  s.current->setAccessibleName(QStringLiteral("Current brush: %1. Open Brushes").arg(s.current_name));
  QStringList ids{s.current_id ? QString::fromStdString(s.current_id->text()) : QString{}};
  QStringList names{s.current_name};
  std::vector<core::AppearanceEntry> strokes{stroke};
  for (const auto& id : s.favorites_mode ? s.favorites : s.recent) {
    if (s.current_id && id.toStdString() == s.current_id->text()) continue;
    const auto* entry = id.isEmpty() ? nullptr : library.find(core::Uuid{id.toStdString()});
    ids.push_back(id);
    names.push_back(entry ? QString::fromStdString(entry->name) : QStringLiteral("Default Brush"));
    strokes.push_back(entry ? entry->stroke : default_stroke());
  }
  if (ratio_changed || ids != s.shown_ids || names != s.shown_names || strokes != s.shown_strokes) {
    const int scroll = s.list->horizontalScrollBar()->value();
    s.shown_ids = ids;
    s.shown_names = names;
    s.shown_strokes = strokes;
    s.list->clear();
    for (qsizetype i = 0; i < ids.size(); ++i) {
      auto* item = new QListWidgetItem(names[i], s.list);
      item->setData(Qt::UserRole, ids[i]);
      item->setSizeHint({kTileWidth, kShelfHeight});
    }
    s.list->setRowHidden(0, true);
    s.current->update();
    s.list->horizontalScrollBar()->setValue(scroll);
    BrushThumbnailStore::shared().request(std::move(strokes), BrushThumbnailSize::panel, dpr, this,
        [this, generation = ++s.list_generation](std::size_t index, const QPixmap& image) {
          if (generation == state_->list_generation && int(index) < state_->list->count())
            state_->list->item(int(index))->setIcon(ui_preview_icon(image));
        });
  }
  s.list->clearSelection();
  s.empty->setVisible(ids.size() == 1);
  s.empty->setGeometry(s.list->viewport()->rect().adjusted(6, 0, -4, 0));
  updateScrolling();
}

void BrushShelf::updateScrolling() {
  auto& s = *state_;
  const auto* bar = s.list->horizontalScrollBar();
  // Keep a stable footprint: hiding arrows when one tile just fits can make the
  // scroll range oscillate as the window is resized.
  s.previous->setEnabled(bar->value() > bar->minimum());
  s.next->setEnabled(bar->value() < bar->maximum());
}

void BrushShelf::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  refresh();
}

bool BrushShelf::event(QEvent* event) {
  const bool result = QWidget::event(event);
  if (state_ && event->type() == QEvent::DevicePixelRatioChange) refresh();
  return result;
}

bool BrushShelf::eventFilter(QObject* watched, QEvent* event) {
  auto& s = *state_;
  if (watched == s.list->viewport() && event->type() == QEvent::Resize)
    s.empty->setGeometry(s.list->viewport()->rect().adjusted(6, 0, -4, 0));
  if (event->type() == QEvent::ToolTip) {
    const auto* help = static_cast<QHelpEvent*>(event);
    if (watched == s.current) {
      show_preview(QStringLiteral("Current · %1").arg(s.current_name), s.list->item(0)->icon(),
          QStringLiteral("Click to open Brushes · Right-click to add/remove a favorite"), help->globalPos(), s.current);
      return true;
    }
    if (watched == s.list->viewport()) {
      if (const auto* item = s.list->itemAt(help->pos()))
        show_preview(item->text(), item->icon(), s.favorites_mode ?
            QStringLiteral("Click to use · Drag to reorder · Right-click to remove") :
            QStringLiteral("Click to use · Right-click to favorite"), help->globalPos(), s.list);
      else QToolTip::hideText();
      return true;
    }
  }
  return QWidget::eventFilter(watched, event);
}

}  // namespace vecto::ui::windows
