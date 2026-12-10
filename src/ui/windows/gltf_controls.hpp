#pragma once
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "inspector_row_factory.hpp"
#include <QtWidgets/QWidget>
#include <functional>
class QFormLayout;
namespace vecto::ui::windows {
class GltfControls final : public QWidget {
 public:
  GltfControls(core::EditorServices&,std::function<void()> changed,std::function<void()> preview,
               std::function<void(QString)> failed,QWidget* parent=nullptr);
  void refresh();
 private:
  core::EditorServices& editor_;
  std::function<void()> changed_,preview_;
  std::function<void(QString)> failed_;
  QFormLayout* form_{};
  InspectorRefresh refresh_;
  EditGesture edit_;
  InspectorRowFactory rows_;
};
}
