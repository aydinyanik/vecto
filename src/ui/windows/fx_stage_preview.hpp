#pragma once
#include "vecto/core/fx_branch_source.hpp"
#include <QtCore/QObject>
#include <QtCore/QPointF>
#include <QtCore/QPointer>
#include <QtGui/QCursor>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
class QWidget;
class QToolButton;
class QLabel;
class QModelIndex;
class QKeyEvent;
namespace vecto::core { struct EditorServices; struct CanvasCamera; }
namespace vecto::renderer { struct CanvasOverlay; }
namespace vecto::ui::windows {
class HierarchyTree;
class ProductCanvas;
// Owned by the canvas. Endpoints and controls are transient viewer state.
class FxStagePreview final : public QObject {
 public:
  FxStagePreview(ProductCanvas&, HierarchyTree&, core::EditorServices&);
  ~FxStagePreview() override;
  void prepare(std::optional<renderer::CanvasOverlay>&);
  // Flip A/B while a comparison is open; claims the key from tool shortcuts.
  bool flip_key(QKeyEvent& event);
  // Previews one stage, such as an FX Graph node (A); the same stage again ends the preview.
  void preview(core::FxBranchSource source) { activate(std::move(source), false, {}); }
 protected:
  bool eventFilter(QObject*, QEvent*) override;
 private:
  std::optional<core::FxBranchSource> endpoint(const QModelIndex&) const;
  QString badge(const QModelIndex&) const;
  void activate(core::FxBranchSource, bool control, const QModelIndex&);
  void apply();
  void clear();
  void layout_controls();
  // The wipe divider is drawn by the canvas preview; the canvas's own pen and
  // mouse events drag it, so no native child surface sits over the swapchain.
  // Dragging the line moves it across itself; dragging a handle rotates the
  // line around the other handle.
  enum class DividerPart : std::uint8_t { none, line, start, end };
  [[nodiscard]] bool wipe_visible() const;
  [[nodiscard]] QPointF view_point(core::Point normalized) const;
  [[nodiscard]] DividerPart divider_part(QPointF view) const;
  bool divider_event(QEvent& event);
  void drag_divider(QPointF view);
  void set_divider_hover(DividerPart part);
  ProductCanvas& canvas_;
  QPointer<HierarchyTree> tree_;
  core::EditorServices& editor_;
  std::optional<core::FxBranchSource> a_, b_;
  // Whether A or B shows what its stage receives (Compare Input), not its output.
  bool a_input_{}, b_input_{};
  std::uint64_t session_{};
  QWidget* pill_{};
  QLabel* label_{};
  QToolButton *show_a_{}, *show_b_{}, *wipe_{}, *difference_{}, *swap_{}, *compare_input_{};
  int mode_{1}; // 0 A, 1 wipe, 2 B, 3 difference |A - B|, 4 signed difference A - B
  bool signed_difference_{};  // Difference button's last kind; clicking it again switches
  // Handle positions normalized to the canvas extent; start is the upper handle.
  core::Point wipe_start_{.5, .15}, wipe_end_{.5, .85};
  DividerPart drag_part_{}, hover_part_{};
  QPointF drag_origin_;
  core::Point drag_start_, drag_end_;
  bool consumed_{}, updating_{};
  // Set only by application state changes, so a never-activated window still shows the controls.
  bool application_inactive_{};
  bool canvas_had_cursor_{};
  QCursor canvas_cursor_;
};
}
