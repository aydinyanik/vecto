#pragma once
// Indexed Color in the Paint Layer page (docs/features/fill.md, FILL-004): Convert
// to Indexed Color, Flatten, and one row per color entry with the shared color
// control (keys, swatch Link/Make Unique/Relink), its pixel count and Select.
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <vector>

class QLabel;
class QPushButton;
class QVBoxLayout;

namespace vecto::ui::windows {

class PaintIndexControls final : public QWidget {
 public:
  PaintIndexControls(core::EditorServices& editor, std::function<void()> changed, std::function<void(QString)> failed,
                     QWidget* parent = nullptr);
  // Shows the one selected Paint Layer's Indexed Color state.
  void refresh(const std::vector<core::Uuid>& layers);

 private:
  void rebuild();
  void convert();
  void report(const core::ActionResult& result);
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  EditGesture gesture_;
  InspectorRefresh refresh_;
  QPushButton* convert_{};
  QPushButton* flatten_{};
  QLabel* summary_{};
  QVBoxLayout* rows_{};
  core::Uuid layer_;
  std::vector<QWidget*> entry_rows_;
  std::vector<QLabel*> counts_;
  std::vector<std::size_t> rows_entries_;  // entry index of each row
  std::vector<const void*> counted_tiles_;
};

}  // namespace vecto::ui::windows
