#pragma once
// The structural settings of a Data Table node (docs/features/data-sources.md 8.4): its Source,
// Column and Key Column dropdowns. Used on the node card, in Attributes and in the Node FX
// flyout of a data link. Not animated: each pick is one undo step through `changed`.
#include "vecto/core/editor_services.hpp"
#include "vecto/core/graph_data_cell.hpp"

#include <QtWidgets/QWidget>

#include <functional>

namespace vecto::ui::windows {
class MenuButton;

class DataCellFields final : public QWidget {
 public:
  DataCellFields(core::EditorServices& editor, QWidget* parent = nullptr);
  void refresh(const core::GraphDataCell& cell);
  std::function<void(core::GraphDataCell)> changed;
  // The rows' total height: three dropdown rows.
  static constexpr int kHeight = 3 * 30 + 2 * 6;

 private:
  core::EditorServices& editor_;
  core::GraphDataCell cell_;
  MenuButton* source_{};
  MenuButton* column_{};
  MenuButton* key_column_{};
};

}  // namespace vecto::ui::windows
