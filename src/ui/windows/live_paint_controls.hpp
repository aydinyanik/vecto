#pragma once
// Live Fill fills in the Object tab (docs/features/fill.md section 6): one shared
// color control per fill of the selected Live Fill group, Remove, and Expand.
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <vector>

class QPushButton;
class QVBoxLayout;

namespace vecto::ui::windows {
class CompactAppearanceColorControl;

class LivePaintFillControls final : public QWidget {
 public:
  LivePaintFillControls(core::EditorServices& editor, std::function<void()> changed, std::function<void()> previewed,
                        std::function<void(QString)> failed, QWidget* parent = nullptr);
  // Shows the fills of the one selected Live Fill group; 1 when visible.
  std::size_t refresh();

 private:
  void rebuild();
  core::EditorServices& editor_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  EditGesture gesture_;
  InspectorRefresh refresh_;
  QVBoxLayout* rows_{};
  QPushButton* expand_{};
  core::Uuid group_;
  std::vector<QWidget*> fill_rows_;
};

}  // namespace vecto::ui::windows
