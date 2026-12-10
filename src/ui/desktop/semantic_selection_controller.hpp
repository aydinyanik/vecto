#pragma once
#include "vecto/core/semantic_selection.hpp"
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtCore/QPointF>

namespace vecto::ui::windows { class HierarchyTree; class SwatchesPanel; }
namespace vecto_desktop {
class DesktopShell;
class SemanticSelectionBar;
class SemanticSelectionPreview;
class SemanticSelectionController final : public QObject {
 public:
  SemanticSelectionController(DesktopShell&, vecto::ui::windows::HierarchyTree&, vecto::ui::windows::SwatchesPanel&,
                              QObject* parent);
  ~SemanticSelectionController() override;
  void start(vecto::core::SemanticCondition);
 protected:
  bool eventFilter(QObject*, QEvent*) override;
 private:
  void refresh();
  void finish(bool accept);
  void layout();
  void check_snapshot();
  bool snapshot_valid() const;
  DesktopShell& shell_;
  vecto::ui::windows::HierarchyTree& tree_;
  vecto::ui::windows::SwatchesPanel& swatches_;
  std::unique_ptr<vecto::core::SemanticSelectionIndex> index_;
  QPointer<SemanticSelectionBar> bar_;
  QPointer<SemanticSelectionPreview> canvas_preview_, tree_preview_;
  QTimer refresh_timer_, snapshot_timer_;
  std::vector<vecto::core::Uuid> result_;
  std::uint64_t document_session_{}, revision_{}, selection_generation_{};
  double frame_{};
  QPointF origin_, unit_;
  bool picking_{}, navigating_{};
};
} // namespace vecto_desktop
