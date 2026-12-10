#pragma once
#include "vecto/core/semantic_selection.hpp"
#include <QtWidgets/QWidget>
#include <unordered_set>

namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows { class ProductCanvas; class HierarchyTree; }
namespace vecto_desktop {
[[nodiscard]] std::vector<vecto::core::SemanticObjectBounds> semantic_selection_bounds(
    vecto::core::EditorServices&, const vecto::core::Document&,
    std::vector<vecto::core::SemanticAppearanceSource>&);

// Transient decoration only: neither the canvas selection nor QItemSelectionModel
// is touched until the preview is accepted.
class SemanticSelectionPreview final : public QWidget {
 public:
  SemanticSelectionPreview(vecto::ui::windows::ProductCanvas&, vecto::ui::windows::HierarchyTree* tree = nullptr);
  void set_result(const std::vector<vecto::core::SemanticObjectBounds>&, const std::vector<vecto::core::Uuid>&);
 protected:
  void paintEvent(QPaintEvent*) override;
 private:
  vecto::ui::windows::ProductCanvas& canvas_;
  vecto::ui::windows::HierarchyTree* tree_{};
  std::vector<vecto::core::SemanticObjectBounds> bounds_;
  std::unordered_set<vecto::core::Uuid> ids_;
};
} // namespace vecto_desktop
