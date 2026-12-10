#pragma once

#include <QtWidgets/QMainWindow>
#include <QtWidgets/QDockWidget>
#include <QtWidgets/QTabBar>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <functional>
#include <memory>
#include <vector>

class QRubberBand;

namespace vecto::ui::windows {

// Presentation-only workspace. Qt owns dock geometry; panel contents keep their
// existing application-owned editing state when hidden, moved, or floated.
class WorkspaceDocks final : public QMainWindow {
 public:
  explicit WorkspaceDocks(QWidget* parent = nullptr);
  ~WorkspaceDocks() override;
  QDockWidget* addPanel(QString id, QString title, QIcon icon, QWidget* content);
  // The dock addPanel(id, ...) will use, created ahead so a panel can be built
  // inside it: moving a finished panel into a dock restyles its whole tree.
  QDockWidget* panelDock(const QString& id);
  // Tab-less toolbar dock with a dot grip instead of a tab header. Toolbars
  // never join tab groups; floating ones resize to `floating_size(orientation)`.
  // A fixed toolbar is a horizontal strip with its grip on the left edge. A
  // reorienting toolbar follows the drop edge, including horizontal splits in
  // side panels; `reoriented` relays out its content when the drop is committed.
  QDockWidget* addToolbar(QString id, QString title, QWidget* content, Qt::DockWidgetArea home,
                          std::function<QSize(Qt::Orientation)> floating_size,
                          std::function<void(Qt::Orientation)> reoriented = {});
  // True when the dock is in the top area, or nothing docked sits above it.
  bool dockedAtTop(QDockWidget* dock) const;
  QDockWidget* panel(const QString& id) const;
  QTabBar* tabBarFor(const QString& id) const;
  void activatePanel(const QString& id);
  void setPanelToolTip(const QString& id, const QString& text);
  void resetPanels();
  void setRightCollapsed(bool collapsed);
  // With `full_height_only`, panels that end above the bottom panel are left out:
  // the rest form the right column that runs the full window height.
  QRect rightPanelBounds(bool full_height_only = false) const;
  // The strip of this host behind the bottom panel (empty when none): it is masked
  // out. Native child surfaces ignore the mask, so the strip is also published as this
  // widget's "workspaceCoveredBottom" property (a QRect in its coordinates) for a panel
  // with a native view (the 3D Preview) to end its view above it.
  void setCoveredBottom(const QRect& covered);
  bool rightHeaderHasSpace(int reserved_width) const;
  QByteArray savePanels() const;
  bool restorePanels(const QByteArray& state);
  std::function<void()> viewportChanged;
  std::function<void()> layoutEdited;

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
  bool event(QEvent* event) override;

 private:
  friend class WorkspacePanelDrag;
  void queueTabs();
  void updateTabs();
  bool resizePanelDivider(QEvent* event);
  QDockWidget* rightDividerPanel() const;
  void placeRightEdgeGrip();
  QDockWidget* panelForTitle(const QString& title) const;
  QList<QTabBar*> dockTabBars() const;
  void normalizeToolbars();
  void reorientToolbar(QDockWidget* toolbar, Qt::Orientation orientation);
  bool toolbarDrag(QDockWidget* toolbar, QEvent* event);
  std::vector<QDockWidget*> panels_;
  std::vector<QDockWidget*> reserved_;
  std::vector<QDockWidget*> toolbars_;
  std::vector<std::function<void(Qt::Orientation)>> toolbar_reoriented_;
  std::vector<QDockWidget*> collapsed_panels_;
  std::vector<QDockWidget*> collapsed_active_;
  QTimer tabs_timer_;
  QTimer save_timer_;
  QPointer<QDockWidget> resize_panel_;
  QPointer<QDockWidget> dragged_toolbar_;
  QDockWidget* canvas_right_slot_{};
  QWidget* right_edge_grip_{};
  std::unique_ptr<QWidget> toolbar_preview_window_;
  QRubberBand* toolbar_preview_{};
  DockOptions toolbar_drag_options_{};
  Qt::DockWidgetAreas toolbar_drag_areas_{};
  QPoint toolbar_press_;
  QPoint toolbar_drop_target_;
  QRect toolbar_drop_preview_;
  Qt::Orientation toolbar_drop_orientation_{Qt::Vertical};
  bool toolbar_drag_active_{};
  QPoint resize_origin_;
  int resize_width_{};
  int resize_direction_{-1};
  QRect covered_bottom_;
  bool collapsed_{};
  bool updating_{};
};

}  // namespace vecto::ui::windows
