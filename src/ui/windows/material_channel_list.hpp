#pragma once
// The Material's channel list (docs/features/procedural-materials.md, section 8): its channels
// are the Image Outputs of its channel graph. Rename (F2 or double-click), drag to reorder, Add
// Channel (Emissive, Opacity or a custom channel), Remove, and the selected channel's
// Interpretation and, for Normal, its normal-map convention. Above the list, the Material's
// Output Size (MAT-013), for every inspected Material. Every edit is one undoable graph
// edit through the node graph commands; channel structure is not animated.

#include "vecto/core/document_value_types.hpp"
#include "vecto/core/editor_services.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class QComboBox;
class QLabel;
class QPushButton;
class QTreeWidgetItem;

namespace vecto::core { struct NodeGraphTag; }

namespace vecto::ui::windows {

class FieldLayerTree;
class MenuButton;

class MaterialChannelList final : public QWidget {
 public:
  MaterialChannelList(core::EditorServices& editor, std::function<void()> changed,
                      std::function<void(QString)> failed, QWidget* parent = nullptr);
  // Shows the channels of the one Material in the inspected selection; returns 1 when shown.
  int refresh();

 private:
  void rebuild(const core::NodeGraphTag& graph);
  void show_selected(const core::NodeGraphTag* graph);
  void edit(const std::function<bool(core::NodeGraphTag&)>& change);
  // Output Size of every inspected Material (MAT-013); mixed values show "Mixed".
  void show_output_size(const std::vector<core::Uuid>& materials);
  void add_channel(std::string_view name);
  void renamed(const core::Uuid& id, const QString& text);
  void reordered();
  [[nodiscard]] std::optional<core::Uuid> selected_channel() const;

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  core::Uuid material_;
  std::string key_;
  std::optional<core::Uuid> selected_;
  bool refreshing_{};
  FieldLayerTree* tree_{};
  MenuButton* add_{};
  QPushButton* remove_{};
  QComboBox* output_size_{};
  QComboBox* preview_size_{};
  std::vector<core::Uuid> materials_;
  QComboBox* interpretation_{};
  QComboBox* normal_{};
  QLabel* normal_label_{};
  QLabel* status_{};
};

}  // namespace vecto::ui::windows
