#include "workspace_docks.hpp"
#include "workspace_panel_drag.hpp"
#include "../tablet_input.hpp"
#include "workspace_toolbar_dock.hpp"
#include "../system_cursor.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"

#include <QtGui/QMouseEvent>
#include <algorithm>
#include <QtCore/QDataStream>
#include <QtGui/QScreen>
#include <QtGui/QWindow>
#include <QtWidgets/QApplication>
#include <QtWidgets/QRubberBand>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QTabWidget>
#include <algorithm>

namespace vecto::ui::windows {
namespace {

// Every docked panel's own minimum; its content can only raise it.
constexpr QSize kPanelMinimum{300, 120};

// Version 5 places the optional Materials panel beside Assets on the left.
constexpr int kPanelStateVersion = 5;

// Title-bar drags are owned by WorkspacePanelDrag on Wayland and by QDockWidget elsewhere.
// The header and its close button use the shared flat workspace-panel theme.
class DockTitle final : public QTabBar {
 public:
  explicit DockTitle(QDockWidget* dock) : QTabBar(dock) {
    setObjectName(QStringLiteral("workspacePanelHeader"));
    // Pen gestures stay with the header across a native floating move (same
    // recovery as WindowHeader): without capture every second pen drag is lost.
    ui::TabletInput::enable_mouse_capture(*this);
    addTab(dock->windowIcon(), dock->windowTitle());
    setExpanding(false);
    setDrawBase(false);
    setIconSize({18, 18});
    auto* close = new QToolButton(this);
    close->setObjectName(QStringLiteral("workspaceTabClose"));
    close->setIcon(ui_icon(u"x", {12, 12}));
    close->setFixedSize(18, 18);
    close->setToolTip(QStringLiteral("Close %1").arg(dock->windowTitle()));
    close->setAccessibleName(close->toolTip());
    setTabButton(0, QTabBar::RightSide, close);
    connect(close, &QToolButton::clicked, dock, &QDockWidget::close);
  }
  void setGrouped(bool grouped) {
    if (grouped_ == grouped) return;
    grouped_ = grouped;
    updateGeometry();
  }
  // QDockWidget reserves its title height from sizeHint(), independently of
  // fixed/minimum/maximum widget heights. Shared tabs already supply the title.
  QSize sizeHint() const override {
    return grouped_ ? QSize(0, 0) : QTabBar::sizeHint();
  }
  QSize minimumSizeHint() const override {
    return grouped_ ? QSize(0, 0) : QTabBar::minimumSizeHint();
  }
 protected:
  void mousePressEvent(QMouseEvent* event) override { event->ignore(); }
  void mouseMoveEvent(QMouseEvent* event) override { event->ignore(); }
  void mouseReleaseEvent(QMouseEvent* event) override { event->ignore(); }
  void mouseDoubleClickEvent(QMouseEvent* event) override { event->ignore(); }
 private:
  bool grouped_{};
};

}  // namespace

WorkspaceDocks::WorkspaceDocks(QWidget* parent) : QMainWindow(parent) {
  setObjectName(QStringLiteral("workspaceDocks"));
  setWindowFlags(Qt::Widget);
  // A hidden native dock reserves an inner, full-height column. Showing it
  // during a rail drag exposes a canvas-edge target independent of panel rows.
  canvas_right_slot_ = new QDockWidget(this);
  canvas_right_slot_->setObjectName(QStringLiteral("canvasRightRailTarget"));
  canvas_right_slot_->setFeatures(QDockWidget::NoDockWidgetFeatures);
  auto* slot_title = new QWidget(canvas_right_slot_);
  slot_title->setFixedHeight(0);
  canvas_right_slot_->setTitleBarWidget(slot_title);
  auto* slot_content = new QWidget(canvas_right_slot_);
  slot_content->setFixedWidth(48);
  slot_content->setMinimumHeight(1);
  canvas_right_slot_->setWidget(slot_content);
  canvas_right_slot_->hide();
  // A normal tool surface clears the native canvas without becoming a topmost
  // tooltip above the dragged rail. The child keeps Qt's themed rubber-band paint.
  toolbar_preview_window_ = std::make_unique<QWidget>(nullptr, Qt::Tool | Qt::FramelessWindowHint |
      Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
  toolbar_preview_window_->setObjectName(QStringLiteral("workspaceToolbarPreviewWindow"));
  toolbar_preview_window_->setStyleSheet(QStringLiteral(
      "QWidget#workspaceToolbarPreviewWindow{background:transparent;}"));
  toolbar_preview_window_->setAttribute(Qt::WA_TranslucentBackground);
  toolbar_preview_window_->setAttribute(Qt::WA_ShowWithoutActivating);
  toolbar_preview_window_->setAttribute(Qt::WA_TransparentForMouseEvents);
  toolbar_preview_ = new QRubberBand(QRubberBand::Rectangle, toolbar_preview_window_.get());
  toolbar_preview_->setObjectName(QStringLiteral("workspaceToolbarPreview"));
  toolbar_preview_->show();
  // Qt also gates individual tab tear-off on GroupedDragging; tab drags still
  // use widget scope rather than moving every panel in the group.
  setDockOptions(AllowNestedDocks | AllowTabbedDocks | GroupedDragging);
  setTabPosition(Qt::AllDockWidgetAreas, QTabWidget::North);
  // Side columns run full height, so top/bottom docks span only the viewport:
  // above the quick toolbar and above the timeline, not across the panels.
  setCorner(Qt::TopLeftCorner, Qt::LeftDockWidgetArea);
  setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
  setCorner(Qt::TopRightCorner, Qt::RightDockWidgetArea);
  setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);
  setCentralWidget(new QWidget(this));
  centralWidget()->setObjectName(QStringLiteral("workspaceViewport"));
  centralWidget()->setMinimumSize(180, 120);
  centralWidget()->installEventFilter(this);
  // The divider between the viewport and the right panels is only as wide as the
  // 4 px gutter. This transparent grip also covers the panels' first pixels, so
  // the edge is easy to catch without widening the visible gap.
  right_edge_grip_ = new QWidget(this);
  right_edge_grip_->setObjectName(QStringLiteral("rightDockResizeHandle"));
  right_edge_grip_->setCursor(system_cursor(Qt::SplitHCursor));
  right_edge_grip_->installEventFilter(this);
  right_edge_grip_->hide();
  WorkspacePanelDrag::install(*this);
  tabs_timer_.setSingleShot(true);
  connect(&tabs_timer_, &QTimer::timeout, this, &WorkspaceDocks::updateTabs);
  save_timer_.setSingleShot(true);
  save_timer_.setInterval(250);
  connect(&save_timer_, &QTimer::timeout, this, [this] {
    if (layoutEdited) layoutEdited();
  });
}

WorkspaceDocks::~WorkspaceDocks() {
  // QMainWindow hides/destroys docks after our timer members are destroyed.
  // Disconnect those late visibility/tab signals while the members still live.
  for (auto* dock : panels_) disconnect(dock, nullptr, this, nullptr);
  for (auto* bar : dockTabBars())
    disconnect(bar, nullptr, this, nullptr);
}

QDockWidget* WorkspaceDocks::panelDock(const QString& id) {
  for (auto* dock : reserved_) if (dock->objectName() == id) return dock;
  auto* dock = new QDockWidget(this);
  dock->setObjectName(id);
  reserved_.push_back(dock);
  return dock;
}

QDockWidget* WorkspaceDocks::addPanel(QString id, QString title, QIcon icon, QWidget* content) {
  const auto reserved = std::ranges::find(reserved_, id, &QObject::objectName);
  auto* dock = reserved != reserved_.end() ? *reserved : new QDockWidget(this);
  if (reserved != reserved_.end()) reserved_.erase(reserved);
  dock->setWindowTitle(std::move(title));
  dock->setObjectName(std::move(id));
  dock->setWindowIcon(std::move(icon));
  dock->setAllowedAreas(Qt::AllDockWidgetAreas);
  dock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable |
                    QDockWidget::DockWidgetFloatable);
  dock->setMinimumSize(kPanelMinimum);
  content->setProperty("workspacePanelContent", true);
  content->setProperty("workspaceContentMinimum", content->minimumSize());
  content->setAttribute(Qt::WA_StyledBackground);
  dock->setWidget(content);
  dock->setTitleBarWidget(new DockTitle(dock));
  dock->installEventFilter(this);
  panels_.push_back(dock);
  addDockWidget(Qt::RightDockWidgetArea, dock);
  const auto edited = [this] {
    queueTabs();
    if (!updating_) save_timer_.start();
  };
  connect(dock, &QDockWidget::topLevelChanged, this, edited);
  connect(dock, &QDockWidget::dockLocationChanged, this, edited);
  connect(dock, &QDockWidget::visibilityChanged, this, edited);
  queueTabs();
  return dock;
}

QDockWidget* WorkspaceDocks::addToolbar(QString id, QString title, QWidget* content,
                                       Qt::DockWidgetArea home,
                                       std::function<QSize(Qt::Orientation)> floating_size,
                                       std::function<void(Qt::Orientation)> reoriented) {
  auto* dock = new ToolbarDock(std::move(title), this);
  dock->gripEventFilter = [this, dock](QMouseEvent* event) { return toolbarDrag(dock, event); };
  dock->setObjectName(std::move(id));
  dock->setProperty("workspaceToolbar", true);
  dock->setProperty("toolbarHomeArea", static_cast<int>(home));
  dock->setProperty("toolbarReorients", static_cast<bool>(reoriented));
  dock->setProperty("toolbarOrientation", static_cast<int>(reoriented ? Qt::Vertical : Qt::Horizontal));
  dock->setAllowedAreas(Qt::AllDockWidgetAreas);
  dock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);
  dock->setWidget(content);
  dock->installEventFilter(this);
  panels_.push_back(dock);
  toolbars_.push_back(dock);
  toolbar_reoriented_.push_back(std::move(reoriented));
  reorientToolbar(dock, home == Qt::TopDockWidgetArea || home == Qt::BottomDockWidgetArea
                            ? Qt::Horizontal : Qt::Vertical);
  if (toolbar_reoriented_.back()) toolbar_reoriented_.back()(Qt::Vertical);
  addDockWidget(home, dock);
  connect(dock, &QDockWidget::topLevelChanged, this, [this, dock, floating_size](bool floating) {
    queueTabs();
    if (!updating_) save_timer_.start();
    if (!floating || updating_) return;
    // Float at content size instead of the docked column/row extent.
    QTimer::singleShot(0, dock, [dock, floating_size] {
      if (!dock->isFloating()) return;
      const auto orientation =
          static_cast<Qt::Orientation>(dock->property("toolbarOrientation").toInt());
      const QSize content = floating_size(orientation);
      const QSize title = dock->titleBarWidget()->sizeHint();
      const bool side_grip = dock->features() & QDockWidget::DockWidgetVerticalTitleBar;
      dock->resize(side_grip ? QSize(content.width() + title.width(), content.height())
                             : QSize(content.width(), content.height() + title.height()));
    });
  });
  connect(dock, &QDockWidget::dockLocationChanged, this, [this, dock](Qt::DockWidgetArea area) {
    if (area != Qt::NoDockWidgetArea && !updating_ && dragged_toolbar_ != dock)
      reorientToolbar(dock, area == Qt::TopDockWidgetArea || area == Qt::BottomDockWidgetArea
                                ? Qt::Horizontal : Qt::Vertical);
    queueTabs();
    if (!updating_) save_timer_.start();
  });
  queueTabs();
  return dock;
}

void WorkspaceDocks::reorientToolbar(QDockWidget* toolbar, Qt::Orientation orientation) {
  if (!toolbar->property("toolbarReorients").toBool()) {
    toolbar->setFeatures(toolbar->features() | QDockWidget::DockWidgetVerticalTitleBar);
    return;
  }
  const bool horizontal = orientation == Qt::Horizontal;
  const bool changed = toolbar->property("toolbarOrientation").toInt() != orientation;
  toolbar->setProperty("toolbarOrientation", static_cast<int>(orientation));
  // Grip leads the strip: left edge (3x2 dots) when horizontal, top (2x3) when vertical.
  toolbar->setFeatures(horizontal ? toolbar->features() | QDockWidget::DockWidgetVerticalTitleBar
                                  : toolbar->features() & ~QDockWidget::DockWidgetVerticalTitleBar);
  static_cast<ToolbarDock*>(toolbar)->setGripAxis(horizontal ? Qt::Vertical : Qt::Horizontal);
  const auto index = std::ranges::find(toolbars_, toolbar) - toolbars_.begin();
  if (changed && index < std::ssize(toolbar_reoriented_) && toolbar_reoriented_[index])
    toolbar_reoriented_[index](orientation);
}

void WorkspaceDocks::normalizeToolbars() {
  const auto strip = [](Qt::DockWidgetArea area) {
    return area == Qt::TopDockWidgetArea || area == Qt::BottomDockWidgetArea ? Qt::Vertical : Qt::Horizontal;
  };
  for (auto* toolbar : toolbars_) {
    if (toolbar == dragged_toolbar_ || toolbar->isFloating() || toolbar->isHidden()) continue;
    // Qt has no per-dock opt-out of tabbing; a toolbar dropped into (or onto) a
    // tab group returns to its area as its own strip.
    const auto mates = tabifiedDockWidgets(toolbar);
    // Split docking is valid, including beside the canvas or above another
    // toolbar. Preserve Qt's placement instead of moving it to the outer edge.
    auto area = dockWidgetArea(toolbar);
    if (mates.isEmpty()) continue;
    if (!mates.front()->isFloating()) area = dockWidgetArea(mates.front());
    if (area == Qt::NoDockWidgetArea || !toolbar->isAreaAllowed(area))
      area = static_cast<Qt::DockWidgetArea>(toolbar->property("toolbarHomeArea").toInt());
    removeDockWidget(toolbar);
    // Appending across the area's stacking direction wraps the existing docks
    // into one group and adds the toolbar as a full-length column/row.
    addDockWidget(area, toolbar, strip(area));
    toolbar->show();
    save_timer_.start();
  }
}

bool WorkspaceDocks::dockedAtTop(QDockWidget* dock) const {
  if (!dock || dock->isFloating() || dock->isHidden()) return false;
  const auto area = dockWidgetArea(dock);
  if (area == Qt::TopDockWidgetArea) return true;
  if (area == Qt::BottomDockWidgetArea) return false;
  const QRect own = dock->geometry();
  for (auto* other : panels_)
    if (other != dock && !other->isHidden() && !other->isFloating() && dockWidgetArea(other) == area &&
        other->geometry().bottom() < own.top() && other->geometry().left() <= own.right() &&
        other->geometry().right() >= own.left()) return false;
  return true;
}

QDockWidget* WorkspaceDocks::panel(const QString& id) const {
  for (auto* dock : panels_) if (dock->objectName() == id) return dock;
  return nullptr;
}

QDockWidget* WorkspaceDocks::panelForTitle(const QString& title) const {
  for (auto* dock : panels_) if (dock->windowTitle() == title) return dock;
  return nullptr;
}

QList<QTabBar*> WorkspaceDocks::dockTabBars() const {
  QList<QTabBar*> result;
  // Qt owns dock tab bars directly, or directly inside a floating dock group.
  // A recursive search walks every inspector control on each resize, only to
  // discard those nested results by parent afterwards.
  for (auto* child : children()) {
    if (auto* bar = qobject_cast<QTabBar*>(child)) result.push_back(bar);
    else if (child->inherits("QDockWidgetGroupWindow"))
      result.append(child->findChildren<QTabBar*>(Qt::FindDirectChildrenOnly));
  }
  return result;
}

QTabBar* WorkspaceDocks::tabBarFor(const QString& id) const {
  auto* dock = panel(id);
  if (!dock) return nullptr;
  for (auto* bar : dockTabBars()) {
    // Qt does not hide a tab group's bar once only one panel remains; it parks
    // the still-visible bar at negative coordinates. That panel is ungrouped.
    const auto geometry = bar->geometry();
    if (!bar->isVisible() || geometry.right() < 0 || geometry.bottom() < 0) continue;
    for (int i = 0; i < bar->count(); ++i)
      if (bar->tabText(i) == dock->windowTitle()) return bar;
  }
  return qobject_cast<QTabBar*>(dock->titleBarWidget());
}

void WorkspaceDocks::activatePanel(const QString& id) {
  auto* dock = panel(id);
  if (!dock) return;
  const bool reopen_library_column = (id == QStringLiteral("assets") || id == QStringLiteral("materials") ||
                                      id == QStringLiteral("material_preview")) && dock->isHidden() &&
      dock->window() == window() && dockWidgetArea(dock) == Qt::LeftDockWidgetArea;
  const int column_width = dock->width();
  // A narrow/collapsed workspace can still open a requested panel as a utility.
  if (collapsed_ && dock->window() == window() && dockWidgetArea(dock) == Qt::RightDockWidgetArea) {
    std::erase(collapsed_panels_, dock);
    dock->setFloating(true);
  }
  dock->show();
  if (reopen_library_column) resizeDocks({dock}, {column_width}, Qt::Horizontal);
  dock->raise();
  if (dock->window() != window()) dock->window()->activateWindow();
  queueTabs();
}

void WorkspaceDocks::setPanelToolTip(const QString& id, const QString& text) {
  if (auto* dock = panel(id)) dock->setProperty("workspaceToolTip", text);
  // Attribute feedback changes often; don't relayout tabs on every refresh.
  if (auto* bar = tabBarFor(id))
    for (int i = 0; i < bar->count(); ++i)
      if (bar->tabText(i) == panel(id)->windowTitle()) bar->setTabToolTip(i, text);
}

void WorkspaceDocks::resetPanels() {
  for (auto* dock : findChildren<QDockWidget*>())
    if (dock->property("timelineEditorDock").toBool()) dock->close();
  updating_ = true;
  collapsed_ = false;
  collapsed_panels_.clear();
  collapsed_active_.clear();
  for (auto* dock : panels_) {
    dock->setFloating(false);
    removeDockWidget(dock);
  }
  canvas_right_slot_->hide();
  removeDockWidget(canvas_right_slot_);
  addDockWidget(Qt::RightDockWidgetArea, canvas_right_slot_, Qt::Horizontal);
  auto* objects = panel(QStringLiteral("objects"));
  auto* brushes = panel(QStringLiteral("brushes"));
  auto* explorer = panel(QStringLiteral("explorer"));
  auto* assets = panel(QStringLiteral("assets"));
  auto* references = panel(QStringLiteral("references"));
  auto* swatches = panel(QStringLiteral("swatches"));
  auto* materials = panel(QStringLiteral("materials"));
  auto* material_preview = panel(QStringLiteral("material_preview"));
  auto* attributes = panel(QStringLiteral("attributes"));
  auto* motion = panel(QStringLiteral("motion"));
  auto* color = panel(QStringLiteral("color"));
  auto* size_preview = panel(QStringLiteral("size_preview"));
  auto* separations_preview = panel(QStringLiteral("separations_preview"));
  auto* tools = panel(QStringLiteral("tools"));
  auto* create = panel(QStringLiteral("create"));
  if (assets) addDockWidget(Qt::LeftDockWidgetArea, assets);
  if (materials) {
    addDockWidget(Qt::LeftDockWidgetArea, materials);
    if (assets) tabifyDockWidget(assets, materials);
  }
  if (material_preview) {
    // Below the Materials library, so a Material and its preview show together.
    addDockWidget(Qt::LeftDockWidgetArea, material_preview);
    if (materials) splitDockWidget(materials, material_preview, Qt::Vertical);
  }
  if (tools) {
    // The optional Assets column sits outside the toolrail, beside the canvas.
    addDockWidget(Qt::LeftDockWidgetArea, tools, Qt::Horizontal);
    reorientToolbar(tools, Qt::Vertical);
  }
  if (objects && brushes && attributes && motion) {
    addDockWidget(Qt::RightDockWidgetArea, objects, Qt::Horizontal);
    splitDockWidget(objects, attributes, Qt::Vertical);
    // Split before tabifying: splitting a tabbed dock would add a tab instead.
    if (create) splitDockWidget(objects, create, Qt::Vertical);
    tabifyDockWidget(objects, brushes);
    if (explorer) tabifyDockWidget(brushes, explorer);
    if (swatches) tabifyDockWidget(explorer ? explorer : brushes, swatches);
    if (references) tabifyDockWidget(swatches ? swatches : objects, references);
    tabifyDockWidget(attributes, motion);
    if (color) tabifyDockWidget(motion, color);
    if (size_preview) tabifyDockWidget(color ? color : motion, size_preview);
    if (separations_preview) tabifyDockWidget(size_preview ? size_preview : motion, separations_preview);
    for (auto* dock : panels_) dock->show();
    objects->raise();
    attributes->raise();
    resizeDocks({objects, attributes}, {320, 600}, Qt::Vertical);
    resizeDocks({objects}, {480}, Qt::Horizontal);
  }
  if (assets) {
    assets->hide();
    assets->resize(320, assets->height());
  }
  if (materials) {
    materials->hide();
    materials->resize(320, materials->height());
  }
  if (material_preview) material_preview->hide();
  updating_ = false;
  queueTabs();
  save_timer_.start();
}

void WorkspaceDocks::setRightCollapsed(bool collapsed) {
  if (collapsed_ == collapsed) return;
  updating_ = true;
  collapsed_ = collapsed;
  if (collapsed) {
    for (auto* dock : panels_)
      if (dock->window() == window() && !dock->isHidden() && dock->geometry().right() >= 0 &&
          dockWidgetArea(dock) == Qt::RightDockWidgetArea) collapsed_active_.push_back(dock);
    for (auto* dock : panels_)
      if (dock->window() == window() && !dock->isHidden() &&
          !dock->property("toolbarReorients").toBool() &&
          dockWidgetArea(dock) == Qt::RightDockWidgetArea) {
        collapsed_panels_.push_back(dock);
        dock->hide();
      }
  } else {
    for (auto* dock : collapsed_panels_) dock->show();
    for (auto* dock : collapsed_active_) if (!dock->isHidden()) dock->raise();
    collapsed_panels_.clear();
    collapsed_active_.clear();
  }
  updating_ = false;
  queueTabs();
}

QRect WorkspaceDocks::rightPanelBounds(bool full_height_only) const {
  QRect result;
  for (auto* dock : panels_) {
    if (dock->window() != window() || dock->isHidden() ||
        dockWidgetArea(dock) != Qt::RightDockWidgetArea || dock->geometry().right() < 0) continue;
    // A docked tool rail stays visible beside a collapsed dock; it is not a panel.
    if (dock->property("toolbarReorients").toBool()) continue;
    // Tabbed into a group, the panel shares the group's column and height.
    if (full_height_only && dock->property("workspaceAboveBottomPanel").toBool() &&
        tabifiedDockWidgets(dock).isEmpty()) continue;
    result |= dock->geometry();
    auto* bar = tabBarFor(dock->objectName());
    if (bar && bar->isVisible()) result |= QRect(bar->mapTo(this, QPoint{}), bar->size());
  }
  return result;
}

void WorkspaceDocks::setCoveredBottom(const QRect& covered) {
  covered_bottom_ = covered;
  if (covered.isEmpty()) {
    clearMask();
  } else {
    setMask(QRegion(rect()).subtracted(QRegion(covered)));
  }
  // The mask hides the covered part of a panel, but a native view inside one (the 3D
  // Preview) draws on its own surface, which no mask clips: such a view reads the strip
  // here and ends above it. The panels' own geometry and layout stay as Qt made them.
  setProperty("workspaceCoveredBottom", covered);
}

bool WorkspaceDocks::rightHeaderHasSpace(int reserved_width) const {
  const QRect reserved(width() - reserved_width, 0, reserved_width, 38);
  for (auto* dock : panels_) {
    if (dock->window() != window() || dock->isHidden() || dock->geometry().right() < 0) continue;
    auto* bar = tabBarFor(dock->objectName());
    if (bar && bar->isVisible() &&
        QRect(bar->mapTo(this, QPoint{}), bar->sizeHint()).intersects(reserved)) return false;
  }
  return true;
}

QByteArray WorkspaceDocks::savePanels() const {
  QStringList temporarily_hidden;
  QStringList active;
  QStringList horizontal_toolbars;
  for (auto* toolbar : toolbars_)
    if (toolbar->property("toolbarOrientation").toInt() == Qt::Horizontal)
      horizontal_toolbars.push_back(toolbar->objectName());
  for (auto* dock : collapsed_panels_)
    if (dock->isHidden() && dock->window() == window()) temporarily_hidden.push_back(dock->objectName());
  for (auto* dock : collapsed_active_) active.push_back(dock->objectName());
  QByteArray data;
  QDataStream stream(&data, QIODevice::WriteOnly);
  const auto* assets = panel(QStringLiteral("assets"));
  // Qt retains the hidden item's size but restores the enclosing area's collapsed
  // width, so reopening otherwise squeezes this column back to its minimum.
  stream << saveState(kPanelStateVersion) << temporarily_hidden << active
         << qint32(assets ? assets->width() : 320) << horizontal_toolbars;
  return data;
}

bool WorkspaceDocks::restorePanels(const QByteArray& state) {
  if (state.isEmpty()) return false;
  setRightCollapsed(false);
  QByteArray native_state;
  QStringList temporarily_hidden;
  QStringList active;
  QStringList horizontal_toolbars;
  qint32 assets_width{};
  QDataStream stream(state);
  stream >> native_state >> temporarily_hidden >> active >> assets_width >> horizontal_toolbars;
  if (stream.status() != QDataStream::Ok || assets_width <= 0) return false;
  updating_ = true;
  for (auto* toolbar : toolbars_)
    reorientToolbar(toolbar, horizontal_toolbars.contains(toolbar->objectName()) ? Qt::Horizontal : Qt::Vertical);
  const bool restored = restoreState(native_state, kPanelStateVersion);
  if (restored) {
    if (auto* assets = panel(QStringLiteral("assets")); assets && assets->isHidden())
      assets->resize(assets_width, assets->height());
    for (const auto& id : temporarily_hidden) if (auto* dock = panel(id)) dock->show();
    for (const auto& id : active) if (auto* dock = panel(id)) dock->raise();
  }

  for (auto* dock : findChildren<QDockWidget*>(QString{}, Qt::FindDirectChildrenOnly)) {
    auto* floating = dock->window();
    if (floating == window()) continue;
    const QRect title(floating->frameGeometry().topLeft(), QSize(floating->width(), 32));
    const auto screens = QGuiApplication::screens();
    if (std::ranges::none_of(screens, [&](QScreen* screen) {
          return screen->availableGeometry().intersects(title);
        }) && !screens.empty())
      floating->move(screens.front()->availableGeometry().topLeft() + QPoint(40, 40));
  }
  updating_ = false;
  queueTabs();
  return restored;
}

void WorkspaceDocks::queueTabs() {
  if (!updating_ && !tabs_timer_.isActive()) tabs_timer_.start(0);
}

void WorkspaceDocks::updateTabs() {
  updating_ = true;
  normalizeToolbars();
  for (auto* dock : panels_) {
    auto* title = dynamic_cast<DockTitle*>(dock->titleBarWidget());
    if (!title) continue;
    auto* tabs = tabBarFor(dock->objectName());
    title->setGrouped(tabs != title && tabs->isVisible());
  }
  // Qt sizes a tab group by the largest minimum of all its tabs, including the
  // ones behind the current tab. A tab that is not showing gives up its minimum,
  // so the group can shrink to the shown panel; it applies again when raised.
  std::vector<QDockWidget*> behind;
  for (auto* bar : dockTabBars()) {
    // Qt re-enables its native base border when it recycles a dock tab bar.
    // Reapply this after layout changes, including restored/reused tab groups.
    bar->setDrawBase(false);
    // Tabs are not spring-loaded: drags crossing a tab (e.g. a swatch toward
    // Object Manager rows) never switch the raised panel.
    bar->setChangeCurrentOnDrag(false);
    if (!bar->property("workspaceTabs").toBool()) {
      bar->setProperty("workspaceTabs", true);
      bar->setObjectName(QStringLiteral("workspacePanelHeader"));
      bar->style()->unpolish(bar);
      bar->style()->polish(bar);
      bar->setIconSize({18, 18});
      connect(bar, &QTabBar::currentChanged, this, [this] { queueTabs(); });
      connect(bar, &QTabBar::tabMoved, this, [this] { queueTabs(); save_timer_.start(); });
    }
    for (int i = 0; i < bar->count(); ++i) {
      auto* dock = panelForTitle(bar->tabText(i));
      if (!dock) continue;
      bar->setTabIcon(i, dock->windowIcon());
      bar->setTabToolTip(i, dock->property("workspaceToolTip").toString());
      auto* close = qobject_cast<QToolButton*>(bar->tabButton(i, QTabBar::RightSide));
      if (!close) {
        close = new QToolButton(bar);
        close->setObjectName(QStringLiteral("workspaceTabClose"));
        close->setIcon(ui_icon(u"x", {12, 12}));
        close->setFixedSize(18, 18);
        bar->setTabButton(i, QTabBar::RightSide, close);
        connect(close, &QToolButton::clicked, this, [this, close] {
          if (auto* target = panel(close->property("panelId").toString())) target->close();
        });
      }
      close->setProperty("panelId", dock->objectName());
      close->setToolTip(QStringLiteral("Close %1").arg(dock->windowTitle()));
      close->setAccessibleName(close->toolTip());
      close->setVisible(i == bar->currentIndex());
      if (i != bar->currentIndex()) behind.push_back(dock);
    }
  }
  for (auto* dock : panels_) {
    auto* content = dock->widget();
    if (!content || !content->property("workspacePanelContent").toBool()) continue;
    // A floating dock is a window, and Qt raises its minimum to the whole
    // content's. Docked again, the panel takes the workspace minimum back.
    if (!dock->isFloating()) dock->setMinimumSize(kPanelMinimum);
    const bool hidden_tab = std::ranges::find(behind, dock) != behind.end();
    const QSize own = content->property("workspaceContentMinimum").toSize();
    content->setMinimumSize(hidden_tab ? QSize(1, 1) : own.isValid() ? own : QSize(0, 0));
  }
  updating_ = false;
  placeRightEdgeGrip();
  if (viewportChanged) viewportChanged();
}

QDockWidget* WorkspaceDocks::rightDividerPanel() const {
  const auto bounds = rightPanelBounds();
  if (bounds.isEmpty()) return nullptr;
  for (auto* dock : panels_) {
    if (dock->window() != window() || dock->isHidden() ||
        dockWidgetArea(dock) != Qt::RightDockWidgetArea || dock->x() != bounds.left()) continue;
    return dock;
  }
  return nullptr;
}

void WorkspaceDocks::placeRightEdgeGrip() {
  constexpr int kPanelOverlap = 4;
  const auto bounds = rightPanelBounds();
  const int left = centralWidget()->geometry().right() + 1;
  const int separator = style()->pixelMetric(QStyle::PM_DockWidgetSeparatorExtent, nullptr, this);
  // Only a panel column directly beside the viewport gets the wider grip; a rail
  // docked between them keeps Qt's own separators.
  if (bounds.left() - left != separator || !rightDividerPanel()) {
    right_edge_grip_->hide();
    return;
  }
  right_edge_grip_->setGeometry(left, bounds.top(), bounds.left() - left + kPanelOverlap, bounds.height());
  right_edge_grip_->show();
  right_edge_grip_->raise();
}

bool WorkspaceDocks::resizePanelDivider(QEvent* event) {
  if (event->type() == QEvent::UngrabMouse) resize_panel_.clear();
  if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseMove &&
      event->type() != QEvent::MouseButtonRelease) return false;
  auto* mouse = static_cast<QMouseEvent*>(event);
  if (event->type() == QEvent::MouseButtonPress && mouse->button() == Qt::LeftButton) {
    const auto point = mouse->position().toPoint();
    const auto bounds = rightPanelBounds();
    const int left = centralWidget()->geometry().right() + 1;
    const QRect divider(left, bounds.top(), bounds.left() - left, bounds.height());
    const bool on_grip = event->type() == QEvent::MouseButtonPress && right_edge_grip_->isVisible() &&
        right_edge_grip_->geometry().contains(point);
    if (!bounds.isEmpty() && (on_grip || (divider.contains(point) && isSeparator(point)))) {
      // Qt 6.8.4's QDockAreaLayout::separatorMove selects the vertical axis for
      // the outer right divider. Use its public resizing API with the correct
      // axis; the other boundaries and internal splitters retain native input.
      if (auto* dock = rightDividerPanel()) {
        resize_panel_ = dock;
        resize_direction_ = -1;
      }
    }
    auto* assets = panel(QStringLiteral("assets"));
    auto* tools = panel(QStringLiteral("tools"));
    if (!resize_panel_ && assets && tools && !assets->isHidden() && !tools->isHidden() &&
        assets->window() == window() && tools->window() == window() && assets->x() >= 0 &&
        dockWidgetArea(assets) == Qt::LeftDockWidgetArea &&
        dockWidgetArea(tools) == Qt::LeftDockWidgetArea) {
      const QRect assets_divider(assets->geometry().right() + 1, assets->y(),
          tools->x() - assets->geometry().right() - 1, assets->height());
      if (assets_divider.width() == style()->pixelMetric(QStyle::PM_DockWidgetSeparatorExtent, nullptr, this) &&
          assets_divider.contains(point) && isSeparator(point)) {
        // Qt's internal separator keeps the area's total width fixed. The rail
        // cannot shrink, so resize the browser and the enclosing left area.
        resize_panel_ = assets;
        resize_direction_ = 1;
      }
    }
    if (resize_panel_) {
      resize_origin_ = mouse->globalPosition().toPoint();
      resize_width_ = resize_panel_->width();
      grabMouse(system_cursor(Qt::SplitHCursor));
      mouse->accept();
      return true;
    }
  }
  if (!resize_panel_) return false;
  const bool release = event->type() == QEvent::MouseButtonRelease &&
      mouse->button() == Qt::LeftButton;
  if (event->type() == QEvent::MouseMove || release) {
    const int delta = mouse->globalPosition().toPoint().x() - resize_origin_.x();
    resizeDocks({resize_panel_.data()}, {std::max(1, resize_width_ + resize_direction_ * delta)}, Qt::Horizontal);
    if (release) {
      resize_panel_.clear();
      releaseMouse();
      save_timer_.start();
    }
  }
  mouse->accept();
  return true;
}

bool WorkspaceDocks::event(QEvent* event) {
  if (resizePanelDivider(event)) return true;
  const bool result = QMainWindow::event(event);
  if (event->type() == QEvent::LayoutRequest) queueTabs();
  if (event->type() == QEvent::Show) {
    // QMainWindow reads its separator extent while it is constructed, before this
    // object's name and theme property select the 4 px separator rule, and keeps
    // Qt's 6 px default otherwise. The theme is applied by now: re-read it.
    QEvent style_change(QEvent::StyleChange);
    QMainWindow::event(&style_change);
  }
  return result;
}

bool WorkspaceDocks::toolbarDrag(QDockWidget* toolbar, QEvent* event) {
  if (!toolbar->property("toolbarReorients").toBool()) return false;
  if (event->type() == QEvent::MouseButtonPress) {
    if (static_cast<QMouseEvent*>(event)->button() != Qt::LeftButton) return false;
    dragged_toolbar_ = toolbar;
    toolbar_press_ = static_cast<QMouseEvent*>(event)->globalPosition().toPoint();
    toolbar_drag_active_ = false;
    toolbar_drop_preview_ = {};
  } else if (event->type() == QEvent::MouseMove && dragged_toolbar_ == toolbar) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (!(mouse->buttons() & Qt::LeftButton)) return false;
    if (!toolbar_drag_active_) {
      if ((mouse->globalPosition().toPoint() - toolbar_press_).manhattanLength() <=
          QApplication::startDragDistance()) return false;
      toolbar_drag_active_ = true;
      toolbar_drag_options_ = dockOptions();
      toolbar_drag_areas_ = toolbar->allowedAreas();
      // Native movement still owns capture and multi-screen coordinates. Defer
      // native layout fitting until release so hover cannot rotate/refit the rail.
      toolbar->setAllowedAreas(Qt::NoDockWidgetArea);
      setDockOptions(toolbar_drag_options_ & ~(AllowTabbedDocks | ForceTabbedDocks | GroupedDragging));
      canvas_right_slot_->show();
    }
    auto* native = static_cast<ToolbarDock*>(toolbar);
    native->sendNativeGripEvent(mouse);
    if (!toolbar->isFloating()) return true;
    const QPoint pos = mapFromGlobal(mouse->globalPosition().toPoint());
    const int extent = std::max(1, std::min(toolbar->widget()->width(), toolbar->widget()->height()));
    toolbar_drop_target_ = pos;
    toolbar_drop_preview_ = {};
    if (canvas_right_slot_->geometry().contains(pos)) {
      const auto rect = canvas_right_slot_->geometry();
      toolbar_drop_orientation_ = Qt::Vertical;
      toolbar_drop_target_ = QPoint(rect.left() + 1, rect.center().y());
      toolbar_drop_preview_ = rect;
    } else {
      const int edge = style()->pixelMetric(QStyle::PM_DockWidgetSeparatorExtent, nullptr, this) / 2;
      for (auto* other : panels_) {
        if (other == toolbar || other->isHidden() || other->isFloating() || other->visibleRegion().isEmpty()) continue;
        QRect rect = other->geometry();
        if (auto* header = tabBarFor(other->objectName()); header && header->isVisible())
          rect = rect.united(QRect(mapFromGlobal(header->mapToGlobal(QPoint())), header->size()));
        if (!rect.adjusted(-edge, -edge, edge, edge).contains(pos)) continue;
        const QPoint local = pos - rect.topLeft();
        const auto area = dockWidgetArea(other);
        const bool side_area = area == Qt::LeftDockWidgetArea || area == Qt::RightDockWidgetArea;
        const bool horizontal = side_area
            ? local.y() < rect.height() / 3 || local.y() > 2 * rect.height() / 3
            : local.x() >= rect.width() / 3 && local.x() <= 2 * rect.width() / 3;
        toolbar_drop_orientation_ = horizontal ? Qt::Horizontal : Qt::Vertical;
        toolbar_drop_target_ = horizontal
            ? QPoint(rect.center().x(), local.y() < rect.height() / 2 ? rect.top() + 1 : rect.bottom() - 1)
            : QPoint(local.x() < rect.width() / 2 ? rect.left() + 1 : rect.right() - 1, rect.center().y());
        toolbar_drop_preview_ = horizontal
            ? QRect(rect.left(), local.y() < rect.height() / 2 ? rect.top() : rect.bottom() - extent + 1,
                    rect.width(), extent)
            : QRect(local.x() < rect.width() / 2 ? rect.left() : rect.right() - extent + 1,
                    rect.top(), extent, rect.height());
        break;
      }
    }
    if (toolbar_drop_preview_.isEmpty() && rect().contains(pos)) {
      // Match Qt 6.8.4's empty-area hit zones, including their corner priority.
      const QSize edge = (size() / 2).boundedTo(QSize(80, 80));
      if (pos.x() < edge.width() || pos.x() >= rect().right() - edge.width()) {
        toolbar_drop_orientation_ = Qt::Vertical;
        toolbar_drop_preview_ = QRect(pos.x() < edge.width() ? 0 : width() - extent, 0, extent, height());
      } else if (pos.y() < edge.height() || pos.y() >= rect().bottom() - edge.height()) {
        toolbar_drop_orientation_ = Qt::Horizontal;
        const auto canvas = centralWidget()->geometry();
        toolbar_drop_preview_ = QRect(canvas.left(), pos.y() < edge.height() ? 0 : height() - extent,
                                      canvas.width(), extent);
      }
    }
    if (mouse->modifiers() & Qt::ControlModifier) toolbar_drop_preview_ = {};
    if (toolbar_drop_preview_.isEmpty()) {
      toolbar_preview_window_->hide();
    } else {
      toolbar_preview_->setGeometry(QRect(QPoint(), toolbar_drop_preview_.size()));
      toolbar_preview_window_->setGeometry(QRect(mapToGlobal(toolbar_drop_preview_.topLeft()), toolbar_drop_preview_.size()));
      if (!toolbar_preview_window_->isVisible()) {
        if (!toolbar_preview_window_->windowHandle()) toolbar_preview_window_->winId();
        toolbar_preview_window_->windowHandle()->setTransientParent(window()->windowHandle());
        toolbar_preview_window_->show();
        toolbar_preview_window_->raise();
        toolbar->raise();
      }
    }
    return true;
  } else if (event->type() == QEvent::MouseButtonRelease && dragged_toolbar_ == toolbar) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() != Qt::LeftButton) return false;
    if (!toolbar_drag_active_) {
      dragged_toolbar_.clear();
      return false;
    }
    toolbar_preview_window_->hide();
    toolbar->setAllowedAreas(toolbar_drag_areas_);
    const auto orientation = static_cast<Qt::Orientation>(toolbar->property("toolbarOrientation").toInt());
    const QRect floating_geometry = toolbar->geometry();
    auto* native = static_cast<ToolbarDock*>(toolbar);
    if (!toolbar_drop_preview_.isEmpty() && !(mouse->modifiers() & Qt::ControlModifier)) {
      reorientToolbar(toolbar, toolbar_drop_orientation_);
      // Normalize the target once, on release. Qt still performs the actual split.
      const QPoint global = mapToGlobal(toolbar_drop_target_);
      QMouseEvent hover(QEvent::MouseMove, toolbar->mapFromGlobal(global), global,
                        Qt::NoButton, Qt::LeftButton, mouse->modifiers(), mouse->pointingDevice());
      native->sendNativeGripEvent(&hover);
    }
    native->sendNativeGripEvent(mouse);
    if (toolbar->isFloating()) {
      reorientToolbar(toolbar, orientation);
      toolbar->setGeometry(floating_geometry);
    }
    canvas_right_slot_->hide();
    setDockOptions(toolbar_drag_options_);
    dragged_toolbar_.clear();
    toolbar_drag_active_ = false;
    return true;
  }
  return false;
}

bool WorkspaceDocks::eventFilter(QObject* watched, QEvent* event) {
  if (watched == right_edge_grip_ && event->type() == QEvent::MouseButtonPress) {
    // Resize from the docks' own handler, which grabs the mouse for the drag.
    auto* mouse = static_cast<QMouseEvent*>(event);
    QMouseEvent press(mouse->type(), mapFromGlobal(mouse->globalPosition()), mouse->globalPosition(),
                      mouse->button(), mouse->buttons(), mouse->modifiers(), mouse->pointingDevice());
    return resizePanelDivider(&press);
  }
  if (event->type() == QEvent::Resize || event->type() == QEvent::Move) {
    queueTabs();
    if (watched != centralWidget() && !updating_) save_timer_.start();
  }
  return QMainWindow::eventFilter(watched, event);
}

}  // namespace vecto::ui::windows
